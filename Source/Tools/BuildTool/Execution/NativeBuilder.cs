using System.Runtime.InteropServices;
using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal sealed record BuildResult(int Compiled, int Archived, int Linked);

internal static class NativeBuilder
{
    public static async Task<BuildResult> ExecuteAsync(EvaluatedProject project, BuildConfiguration configurationName,
        string operation, string compiler, string? moduleId, int jobs, CancellationToken cancellationToken)
    {
        if (RuntimeInformation.OSArchitecture != Architecture.X64 ||
            (project.Platform == "Windows") != OperatingSystem.IsWindows() ||
            (project.Platform == "Linux") != OperatingSystem.IsLinux())
        {
            throw new InvalidOperationException("Direct builds require a matching Windows/Linux x64 host. Use WSL for Linux builds.");
        }

        var configuration = project.Configurations.Single(value => value.Name == configurationName);
        if (moduleId is not null && !configuration.Modules.ContainsKey(moduleId))
        {
            throw new InvalidOperationException($"Module '{moduleId}' is not in target '{project.Target.Name}'.");
        }

        var partition = Path.Combine(project.Target.Name, project.Platform, project.Architecture, configurationName.ToString());
        var objectRoot = Path.Combine(project.Root, "Artifacts", "Obj", partition);
        var binaryRoot = Path.Combine(project.Root, "Artifacts", "Bin", partition);
        var lockPath = Path.Combine(project.Root, "Artifacts", "Obj", ".Locks", partition.Replace(Path.DirectorySeparatorChar, '_') + ".lock");
        Directory.CreateDirectory(Path.GetDirectoryName(lockPath)!);
        await using var buildLock = await AcquireLockAsync(lockPath, cancellationToken);

        // Clean always scopes to the requested target/configuration, even when invoked from a module project.
        if (operation is "clean" or "rebuild")
        {
            RemoveOutputTree(project.Root, objectRoot);
            RemoveOutputTree(project.Root, binaryRoot);
            Console.WriteLine($"Cleaned {partition}.");
            if (operation == "clean")
            {
                return new(0, 0, 0);
            }
        }

        var installation = await Installation.DiscoverAsync(project.Platform, compiler, cancellationToken);
        Console.WriteLine($"Toolchain: {installation.Name}");
        var identity = ActionCache.Hash(JsonSerializer.Serialize(await ActionCache.SnapshotAsync(installation.Tools, cancellationToken)));
        var selected = new Dictionary<string, EvaluatedModule>(StringComparer.OrdinalIgnoreCase);

        void Select(string id)
        {
            var module = configuration.Modules[id];
            if (!selected.TryAdd(module.Id, module))
            {
                return;
            }

            foreach (var dependency in module.Dependencies)
            {
                Select(dependency);
            }
        }

        Select(moduleId ?? project.Target.EntryModule);
        var modules = selected.Values.OrderBy(module => module.Id, StringComparer.Ordinal).ToArray();
        var sharedSearchIdentity = ActionCache.SearchIdentity(installation.SystemIncludes.Append(Path.Combine(project.Root, "Source")), cancellationToken);
        var searchIdentities = modules.ToDictionary(module => module.Id, module => ActionCache.Hash(sharedSearchIdentity +
            ActionCache.SearchIdentity(ModuleSettings.For(configuration, module).Includes
                .Concat(module.Sources.Select(path => Path.GetDirectoryName(path)!)), cancellationToken)));
        var compilation = modules.SelectMany(module => module.Sources.Select(source =>
        {
            var directory = Path.Combine(objectRoot, module.Id, "Direct");
            Directory.CreateDirectory(directory);
            var output = Path.Combine(directory, Path.GetFileNameWithoutExtension(source) + "-" +
                ActionCache.Hash(Path.GetRelativePath(project.Root, source))[..16] + installation.ObjectExtension);
            var dependencies = output + ".deps";
            return new Compilation(module.Id, source, output, dependencies,
                installation.Compile(project.Root, source, output, dependencies, ModuleSettings.For(configuration, module), configurationName));
        })).ToArray();
        await WriteCompilationDatabaseAsync(project, configurationName, compilation, cancellationToken);
        var options = new ParallelOptions
        {
            MaxDegreeOfParallelism = jobs,
            CancellationToken = cancellationToken,
        };
        var compiled = 0;
        var archived = 0;
        var linked = 0;
        await Parallel.ForEachAsync(compilation, options, async (action, token) =>
        {
            var statePath = action.Output + ".state.json";
            var signature = ActionCache.Signature(action.Command, identity, searchIdentities[action.Module]);
            if (await ActionCache.IsCurrentAsync(statePath, signature, [action.Source], [action.Output], token))
            {
                return;
            }

            File.Delete(statePath);
            File.Delete(action.Dependencies);
            File.Delete(action.Output);
            Console.WriteLine($"Compile {action.Module}: {Path.GetFileName(action.Source)}");
            var diagnostics = await RunWithResponseFileAsync(action.Command, action.Output + ".rsp", token);
            PrintDiagnostics(diagnostics);
            var dependencies = await installation.ReadDependenciesAsync(action.Dependencies, token);
            var inputs = dependencies.Select(path => Path.GetFullPath(path, project.Root)).Append(action.Source);
            await ActionCache.SaveAsync(statePath, signature, inputs, [action.Output], token);
            Interlocked.Increment(ref compiled);
        });

        bool IsExecutable(EvaluatedModule module) => project.Target.OutputKind != TargetOutputKind.StaticLibrary &&
            string.Equals(module.Id, project.Target.EntryModule, StringComparison.OrdinalIgnoreCase);
        string Binary(EvaluatedModule module) => Path.Combine(binaryRoot, module.Id, installation.BinaryName(module.Id, IsExecutable(module)));
        string[] Objects(EvaluatedModule module) => compilation.Where(action => action.Module == module.Id).Select(action => action.Output).ToArray();

        async Task<bool> RunOutputAsync(NativeCommand command, string output, string[] inputs, bool executable, CancellationToken token)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(output)!);
            var statePath = Path.Combine(objectRoot, Path.GetFileName(output) + ".state.json");
            var signature = ActionCache.Signature(command, identity, "");
            var outputs = project.Platform == "Windows" && executable ? new[]
            {
                output,
                Path.ChangeExtension(output, ".pdb")
            } : new[]
            {
                output
            };
            if (await ActionCache.IsCurrentAsync(statePath, signature, inputs, outputs, token))
            {
                return false;
            }

            File.Delete(statePath);
            // Recreate archives instead of updating them: removed source objects must not survive in an archive.
            File.Delete(output);
            Console.WriteLine($"{(executable ? "Link" : "Archive")} {Path.GetFileName(output)}");
            PrintDiagnostics(await RunWithResponseFileAsync(command, statePath + ".rsp", token));
            await ActionCache.SaveAsync(statePath, signature, inputs, outputs, token);
            return true;
        }

        await Parallel.ForEachAsync(modules.Where(module => !module.Sources.IsEmpty && !IsExecutable(module)), options, async (module, token) =>
        {
            var objects = Objects(module);
            if (await RunOutputAsync(installation.Archive(project.Root, Binary(module), objects), Binary(module), objects, false, token))
            {
                Interlocked.Increment(ref archived);
            }
        });

        var entry = modules.SingleOrDefault(IsExecutable);
        if (entry is not null)
        {
            var objects = Objects(entry);
            var libraries = modules.Where(module => !module.Sources.IsEmpty && module.Id != entry.Id)
                .Select(module => (Path: Binary(module), WholeArchive: module.Definition.LinkWholeArchive)).ToArray();
            var systemLibraries = modules.SelectMany(module => module.Definition.SystemLibraries).Distinct(StringComparer.Ordinal).ToArray();
            var linkInputs = await installation.LinkInputsAsync(systemLibraries, configurationName, cancellationToken);
            var command = installation.Link(project.Root, Binary(entry), objects, libraries, systemLibraries, project.Target.OutputKind, configurationName);
            if (await RunOutputAsync(command, Binary(entry), objects.Concat(libraries.Select(library => library.Path)).Concat(linkInputs).ToArray(), true, cancellationToken))
            {
                linked++;
            }
        }

        Console.WriteLine($"Build complete: {compiled} compiled, {archived} archived, {linked} linked.");
        return new(compiled, archived, linked);
    }

    private sealed record Compilation(string Module, string Source, string Output, string Dependencies, NativeCommand Command);

    private static async Task WriteCompilationDatabaseAsync(EvaluatedProject project, BuildConfiguration configuration,
        Compilation[] compilation, CancellationToken cancellationToken)
    {
        var directory = Path.Combine(project.Root, "Artifacts", "Projects", project.Target.Name, project.Platform, project.Architecture, configuration.ToString());
        Directory.CreateDirectory(directory);
        await File.WriteAllTextAsync(Path.Combine(directory, "compile_commands.json"), JsonSerializer.Serialize(compilation.Select(action => new
        {
            directory = project.Root,
            file = action.Source,
            output = action.Output,
            arguments = new[]
            {
                action.Command.Executable
            }.Concat(action.Command.Arguments),
        }), new JsonSerializerOptions
        {
            WriteIndented = true,
        }), cancellationToken);
    }

    private static async Task<string> RunWithResponseFileAsync(NativeCommand command, string path, CancellationToken cancellationToken)
    {
        // MSVC and GCC/Clang accept quoted response tokens with backslashes escaped before quotes/end quotes.
        static string Quote(string argument) => "\"" + System.Text.RegularExpressions.Regex.Replace(argument,
            "(\\\\*)(\"|$)", match => new string('\\', match.Groups[1].Length * 2) + (match.Groups[2].Value == "\"" ? "\\\"" : "")) + "\"";
        // GCC's response parser treats every backslash as an escape, unlike CommandLineToArgvW.
        string Encode(string argument) => OperatingSystem.IsWindows() ? Quote(argument)
            : "\"" + argument.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";
        var encoding = OperatingSystem.IsWindows()
            ? (System.Text.Encoding)new System.Text.UnicodeEncoding(false, true) : new System.Text.UTF8Encoding(false);
        await File.WriteAllTextAsync(path, string.Join(' ', command.Arguments.Select(Encode)), encoding, cancellationToken);
        return await (command with
        {
            Arguments = ["@" + path]
        }).RunAsync(cancellationToken);
    }

    private static void PrintDiagnostics(string text)
    {
        if (!string.IsNullOrWhiteSpace(text))
        {
            Console.WriteLine(text.TrimEnd());
        }
    }

    private static async Task<FileStream> AcquireLockAsync(string path, CancellationToken cancellationToken)
    {
        var reported = false;
        while (true)
        {
            cancellationToken.ThrowIfCancellationRequested();
            try
            {
                return new(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            }
            catch (IOException exception) when ((exception.HResult & 0xffff) is 32 or 33 or 11)
            {
                if (!reported)
                {
                    Console.WriteLine("Waiting for another build of this target/configuration...");
                    reported = true;
                }

                await Task.Delay(200, cancellationToken);
            }
        }
    }

    private static void RemoveOutputTree(string root, string path)
    {
        var artifacts = Path.GetFullPath(Path.Combine(root, "Artifacts")) + Path.DirectorySeparatorChar;
        var full = Path.GetFullPath(path);
        var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        if (!full.StartsWith(artifacts, comparison))
        {
            throw new InvalidOperationException($"Output path escapes Artifacts: {full}");
        }

        // Refuse redirected output trees, including redirected ancestors.
        for (var directory = new DirectoryInfo(full); directory is not null; directory = directory.Parent)
        {
            if (directory.Exists && directory.Attributes.HasFlag(FileAttributes.ReparsePoint))
            {
                throw new InvalidOperationException($"Refusing to clean a redirected output path: {directory.FullName}");
            }
        }

        if (Directory.Exists(full))
        {
            Directory.Delete(full, recursive: true);
        }
    }
}
