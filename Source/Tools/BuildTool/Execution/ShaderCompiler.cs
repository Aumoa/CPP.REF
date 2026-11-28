using System.Text;
using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal sealed record ShaderAction(string Module, string Source, string Binary, string Header,
    string Dependencies, string StatePath, string Signature, NativeCommand Command, NativeCommand? LibraryCommand = null);

internal static class ShaderCompiler
{
    public static async Task<ShaderAction[]> PlanAsync(EvaluatedProject project, EvaluatedModule[] modules,
        string objectRoot, CancellationToken cancellationToken)
    {
        if (modules.All(module => module.Definition.Shaders.IsEmpty))
        {
            return [];
        }

        if (project.Platform == "MacOS")
        {
            return await MetalShaderCompiler.PlanAsync(project, modules, objectRoot, cancellationToken);
        }

        string[] backendDefines = project.Platform switch
        {
            "Windows" => ["LIBE_SHADER_D3D12=1", "LIBE_SHADER_VULKAN=0"],
            "Linux" => ["LIBE_SHADER_D3D12=0", "LIBE_SHADER_VULKAN=1"],
            _ => throw new NotSupportedException($"Shader compilation is not supported for {project.Platform}."),
        };
        var tool = FindDxc();
        // Include support libraries from common SDK/distribution layouts, not just the driver executable.
        var toolDirectory = Path.GetDirectoryName(tool)!;
        var libraryDirectories = new[]
        {
            toolDirectory,
            Path.GetFullPath(Path.Combine(toolDirectory, "..", "lib")),
            Path.GetFullPath(Path.Combine(toolDirectory, "..", "lib", "x86_64-linux-gnu")),
        };
        var tools = libraryDirectories.Distinct(StringComparer.Ordinal).Where(Directory.Exists)
            .SelectMany(directory => Directory.EnumerateFiles(directory))
            .Where(path => Path.GetFileName(path).StartsWith("dxcompiler", StringComparison.OrdinalIgnoreCase) ||
                Path.GetFileName(path).StartsWith("dxil", StringComparison.OrdinalIgnoreCase) ||
                Path.GetFileName(path).StartsWith("libdxcompiler", StringComparison.OrdinalIgnoreCase))
            .Append(tool);
        var identity = ActionCache.Hash(JsonSerializer.Serialize(await ActionCache.SnapshotAsync(tools, cancellationToken)));
        var pending = new List<ShaderAction>();
        foreach (var module in modules)
        {
            var commonIncludes = Path.Combine(module.ProjectRoot, "Assets", "Shaders");
            foreach (var shader in module.Definition.Shaders)
            {
                var directory = Path.Combine(objectRoot, module.Id, "Shaders");
                Directory.CreateDirectory(directory);
                var source = Path.GetFullPath(shader.Source, module.Directory);
                var binary = Path.Combine(directory, shader.Name + (project.Platform == "Windows" ? ".dxil" : ".spv"));
                var header = Path.Combine(directory, shader.Name + ".h");
                var dependencies = binary + ".d";
                var arguments = new List<string>
                {
                    Path.GetRelativePath(project.Root, source).Replace('\\', '/'), "-E", shader.EntryPoint, "-T", shader.Profile, "-HV", "2021", "-Zpr", "-WX",
                    "-Fo", Path.GetRelativePath(project.Root, binary).Replace('\\', '/'),
                };
                // Keep DXC paths relative: older Linux builds reject non-ASCII absolute include paths.
                arguments.AddRange(["-I", Path.GetRelativePath(project.Root, commonIncludes).Replace('\\', '/')]);
                foreach (var define in backendDefines)
                {
                    arguments.AddRange(["-D", define]);
                }
                if (shader.Profile == "ps_6_5")
                {
                    arguments.AddRange(["-D", "LIBE_SHADER_RAY_QUERY=1"]);
                }

                arguments.AddRange(module.Configuration == BuildConfiguration.Debug
                    ? project.Platform == "Windows" ? ["-Od", "-Zi", "-Qembed_debug"] : new[] { "-Od" }
                    : new[] { "-O3" });
                if (project.Platform == "Linux")
                {
                    arguments.Add("-spirv");
                    if (shader.Profile == "ps_6_5")
                    {
                        arguments.AddRange(["-fspv-target-env=vulkan1.2", "-fspv-extension=SPV_KHR_ray_query"]);
                    }
                    else
                    {
                        arguments.Add("-fspv-target-env=vulkan1.1");
                    }
                    if (shader.Profile.StartsWith("vs_", StringComparison.Ordinal))
                    {
                        arguments.Add("-fvk-invert-y");
                    }
                }

                var command = new NativeCommand(tool, arguments.ToArray(), project.Root, new Dictionary<string, string>());
                var search = ActionCache.SearchIdentity([Path.GetDirectoryName(source)!, commonIncludes], cancellationToken);
                var signature = ActionCache.Signature(command, identity, search + "embedded-header-v2:" + shader.Name);
                var state = binary + ".state.json";
                if (!await ActionCache.IsCurrentAsync(state, signature, [source], [binary, header], cancellationToken))
                {
                    pending.Add(new(module.Id, source, binary, header, dependencies, state, signature, command));
                }
            }
        }

        return pending.ToArray();
    }

    public static async Task<string> ExecuteAsync(ShaderAction action, CancellationToken cancellationToken)
    {
        File.Delete(action.StatePath);
        File.Delete(action.Header);
        File.Delete(action.Binary);
        File.Delete(action.Dependencies);
        var diagnostics = await action.Command.RunAsync(cancellationToken);
        if (action.LibraryCommand is not null)
        {
            diagnostics += await action.LibraryCommand.RunAsync(cancellationToken);
        }
        else
        {
            await (action.Command with
            {
                Arguments = action.Command.Arguments.Concat(new[]
                {
                    "-MD", "-MF", Path.GetRelativePath(action.Command.WorkingDirectory, action.Dependencies).Replace('\\', '/'),
                }).ToArray(),
            }).RunAsync(cancellationToken);
        }

        var bytes = await File.ReadAllBytesAsync(action.Binary, cancellationToken);
        if (bytes.Length == 0 || (action.LibraryCommand is null && bytes.Length % 4 != 0))
        {
            throw new InvalidOperationException($"Invalid compiled shader: {action.Binary}");
        }

        var name = Path.GetFileNameWithoutExtension(action.Header);
        var text = new StringBuilder("#pragma once\n\nnamespace libe::shaders\n{\n");
        text.Append("    alignas(4) constexpr unsigned char k").Append(name).Append("[] =\n    {\n");
        foreach (var row in bytes.Chunk(16))
        {
            text.Append("        ").AppendJoin(", ", row.Select(value => "0x" + value.ToString("X2"))).Append(",\n");
        }

        text.Append("    };\n}\n");
        var temporary = action.Header + ".tmp";
        await File.WriteAllTextAsync(temporary, text.ToString(), cancellationToken);
        File.Move(temporary, action.Header, overwrite: true);
        var dependencyText = await File.ReadAllTextAsync(action.Dependencies, cancellationToken);
        var inputs = (action.LibraryCommand is null ? DependencyFile.ReadDxc(dependencyText) : DependencyFile.ReadMake(dependencyText))
            .Select(path => Path.GetFullPath(path, action.Command.WorkingDirectory)).Append(action.Source);
        await ActionCache.SaveAsync(action.StatePath, action.Signature, inputs, [action.Binary, action.Header], cancellationToken);
        return diagnostics;
    }

    private static string FindDxc()
    {
        var name = OperatingSystem.IsWindows() ? "dxc.exe" : "dxc";
        var configured = Environment.GetEnvironmentVariable("LIBE_DXC");
        var candidates = new List<string>();
        if (!string.IsNullOrWhiteSpace(configured))
        {
            candidates.Add(configured);
        }
        else
        {
            candidates.AddRange((Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator)
                .Where(directory => !string.IsNullOrWhiteSpace(directory)).Select(directory => Path.Combine(directory, name)));
            if (OperatingSystem.IsWindows())
            {
                var sdk = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Windows Kits", "10", "bin");
                if (Directory.Exists(sdk))
                {
                    candidates.AddRange(Directory.EnumerateDirectories(sdk).OrderDescending(StringComparer.Ordinal)
                        .Select(directory => Path.Combine(directory, "x64", name)));
                }
            }
        }

        return candidates.Where(File.Exists).Select(Path.GetFullPath).FirstOrDefault()
            ?? throw new InvalidOperationException("DXC was not found. Install DXC or set LIBE_DXC to its executable path.");
    }
}
