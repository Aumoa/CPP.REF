using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal sealed record BuildResult(int Compiled, int Archived, int Linked, int Managed = 0);

internal static class NativeBuilder
{
    // Bump for native compilation changes that are not reflected in the command or tracked inputs.
    private const string NativeCompilerCacheVersion = "native-v1";

    public static async Task<BuildResult> ExecuteAsync(EvaluatedProject project, BuildConfiguration configurationName,
        string operation, string compiler, string? moduleId, int jobs, CancellationToken cancellationToken,
        TextWriter? output = null, string? packageOutput = null, Action<string>? reportPackageStage = null)
    {
        var elapsed = Stopwatch.StartNew();
        output ??= Console.Out;
        var hostSupported = project.Platform switch
        {
            "Android" => true, // The NDK selects a cross-toolchain for the host.
            "Windows" => OperatingSystem.IsWindows() && RuntimeInformation.OSArchitecture == Architecture.X64,
            "Linux" => OperatingSystem.IsLinux() && RuntimeInformation.OSArchitecture == Architecture.X64,
            "MacOS" or "iOS" or "iOSSimulator" => OperatingSystem.IsMacOS() && RuntimeInformation.OSArchitecture == Architecture.Arm64,
            _ => false,
        };
        if (!hostSupported)
        {
            throw new InvalidOperationException($"Cannot build {project.Platform} on this host. Use a matching Windows/Linux x64 host or an arm64 Mac for Apple targets.");
        }

        var configuration = project.Configurations.Single(value => value.Name == configurationName);
        var package = operation == "package";
        var mobilePackage = package && project.IsMobile;
        if (mobilePackage && (project.Target.OutputKind != TargetOutputKind.WindowedExecutable ||
            project.Target.Type == TargetType.Server || configurationName != BuildConfiguration.Development))
        {
            throw new NotSupportedException($"{project.Platform} packaging requires a Development WindowedExecutable game target.");
        }
        if (package && (moduleId is not null || project.Manifest.Owner != ProjectOwner.Game ||
            project.Target.OutputKind == TargetOutputKind.StaticLibrary ||
            configuration.Modules.Values.Any(module => module.Definition.Role == ModuleRole.Editor) ||
            configurationName is not (BuildConfiguration.Development or BuildConfiguration.Release)))
        {
            throw new InvalidOperationException("package requires a whole standalone game executable in Development or Release.");
        }
        if (project.Platform is not ("MacOS" or "iOS" or "iOSSimulator") && configuration.Modules.Values.Any(module =>
            !module.Definition.Frameworks.IsEmpty || module.Sources.Any(source =>
                Path.GetExtension(source).Equals(".mm", StringComparison.OrdinalIgnoreCase))))
        {
            throw new NotSupportedException("Objective-C++ sources and Apple frameworks require an Apple target.");
        }

        if (moduleId is not null && !configuration.Modules.ContainsKey(moduleId))
        {
            throw new InvalidOperationException($"Module '{moduleId}' is not in target '{project.Target.Name}'.");
        }
        var gameModuleOnly = moduleId is not null && configuration.IsNativeGameModule(moduleId)
            ? configuration.Modules[moduleId] : null;

        var partition = Path.Combine(project.Target.Name, project.Platform, project.Architecture, configurationName.ToString());
        var objectRoot = Path.Combine(project.Root, "Artifacts", "Obj", partition);
        var binaryRoot = Path.Combine(project.Root, "Artifacts", "Bin", partition);
        var packageDestination = packageOutput is null ? Path.Combine(project.Root, "Artifacts", "Packages", partition)
            : Path.TrimEndingDirectorySeparator(Path.GetFullPath(packageOutput));
        var symbolRoot = package && project.Target.Type == TargetType.Server &&
            configurationName == BuildConfiguration.Release && project.Platform is "Windows" or "Linux"
            ? Path.Combine(project.Root, "Artifacts", "Symbols", partition) : null;
        if (package && packageOutput is not null)
        {
            ValidateExplicitPackagePath(packageDestination);
            if (symbolRoot is not null)
            {
                var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
                var symbols = Path.Combine(project.Root, "Artifacts", "Symbols") + Path.DirectorySeparatorChar;
                var destination = packageDestination + Path.DirectorySeparatorChar;
                if (destination.StartsWith(symbols, comparison) || symbols.StartsWith(destination, comparison))
                {
                    throw new InvalidOperationException("Choose a package output outside the project's symbol archive.");
                }
            }
        }
        var lockPath = Path.Combine(project.Root, "Artifacts", "Obj", ".Locks", partition.Replace(Path.DirectorySeparatorChar, '_') + ".lock");
        Directory.CreateDirectory(Path.GetDirectoryName(lockPath)!);
        reportPackageStage?.Invoke("WaitForBuildSlot");
        await using var buildLock = await AcquireLockAsync(lockPath, cancellationToken);
        reportPackageStage?.Invoke("PrepareBuild");

        if (operation is "clean" or "rebuild")
        {
            if (gameModuleOnly is null)
            {
                RemoveOutputTree(project.Root, objectRoot);
                RemoveOutputTree(project.Root, binaryRoot);
            }
            else
            {
                // Keep the previous publication available while the editor might still be using it.
                RemoveOutputTree(project.Root, Path.Combine(objectRoot, gameModuleOnly.Id));
            }
            var cleaned = gameModuleOnly is null ? partition : Path.Combine(partition, gameModuleOnly.Id);
            output.WriteLine(FormattableString.Invariant($"Cleaned {cleaned} in {elapsed.Elapsed.TotalSeconds:F2}s."));
            if (operation == "clean")
            {
                return new(0, 0, 0);
            }
        }

        project = await project.RefreshReflectionAsync(configurationName, cancellationToken);
        configuration = project.Configurations.Single(value => value.Name == configurationName);
        var installation = await Installation.DiscoverAsync(project.Platform, compiler, cancellationToken, project.Target.OutputKind);
        output.WriteLine($"Toolchain: {installation.Name}");
        var identity = ActionCache.Hash(JsonSerializer.Serialize(await ActionCache.SnapshotAsync(installation.Tools, cancellationToken)));
        var compilerIdentity = $"{identity}:{NativeCompilerCacheVersion}";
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

        var buildsTarget = moduleId is null || moduleId.Equals(project.Target.EntryModule, StringComparison.OrdinalIgnoreCase);
        if (gameModuleOnly is not null)
        {
            selected.Add(gameModuleOnly.Id, gameModuleOnly);
        }
        else
        {
            Select(moduleId ?? project.Target.EntryModule);
        }
        if (buildsTarget)
        {
            foreach (var id in project.Target.AdditionalModules)
            {
                Select(id);
            }
        }
        var modules = selected.Values.OrderBy(module => module.Id, StringComparer.Ordinal).ToArray();
        var generatedSources = await NativeCompilation.GenerateReflectionAsync(project, configurationName, modules, cancellationToken);

        var refreshSurfaces = gameModuleOnly is not null && configuration.Modules.ContainsKey("libe.RenderCore");
        var (surfaceAssets, inactiveSurfaceAssets) = project.Target.OutputKind != TargetOutputKind.StaticLibrary &&
            (selected.ContainsKey("libe.RenderCore") || refreshSurfaces)
            ? await SurfaceShaderAsset.PrepareAsync(project, configuration, objectRoot,
                Path.Combine(binaryRoot, project.Target.EntryModule), cancellationToken)
            : ([], []);
        if (refreshSurfaces)
        {
            // Surface IDs and parameter layouts must still agree with the host's embedded ray shaders.
            await SurfaceShaderAsset.PrepareRayShaderAsync(project.EngineRoot ?? project.Root, objectRoot,
                surfaceAssets, cancellationToken, validateOnly: true);
        }
        var shaders = await ShaderCompiler.PlanAsync(project, configuration, modules, objectRoot, surfaceAssets, cancellationToken);
        var shaderHeaders = shaders.Where(shader => shader.Header is not null).ToArray();
        var shaderModules = shaderHeaders.Select(shader => shader.Module).ToHashSet(StringComparer.Ordinal);
        var sharedSearchIdentity = ActionCache.SearchIdentity(installation.SystemIncludes.Append(Path.Combine(project.Root, "Source")), cancellationToken);
        var searchIdentities = modules.ToDictionary(module => module.Id, module => ActionCache.Hash(sharedSearchIdentity +
            ActionCache.SearchIdentity(ModuleSettings.For(configuration, module).Includes.Where(path => !path.StartsWith(objectRoot, StringComparison.Ordinal))
                .Concat(module.Sources.Select(path => Path.GetDirectoryName(path)!)), cancellationToken)));
        var compilation = NativeCompilation.Create(project, configuration, modules, installation, objectRoot, generatedSources);

        // A partial module build must not replace the target-wide editor database.
        if (moduleId is null)
        {
            await NativeCompilation.WriteDatabaseAsync(project, configurationName, compilation, cancellationToken);
        }

        var options = new ParallelOptions
        {
            MaxDegreeOfParallelism = jobs,
            CancellationToken = cancellationToken,
        };

        // Plan the entire selected dependency closure before running any compiler or linker.
        var candidates = compilation.Select(action => (Action: action,
            Signature: ActionCache.Signature(action.Command, compilerIdentity, searchIdentities[action.Module]))).ToArray();
        var pending = new bool[candidates.Length];
        await Parallel.ForEachAsync(Enumerable.Range(0, candidates.Length), options, async (index, token) =>
        {
            var (action, signature) = candidates[index];
            pending[index] = shaderModules.Contains(action.Module) || !await ActionCache.IsCurrentAsync(action.Output + ".state.json", signature,
                [action.Source], [action.Output], token);
        });
        var pendingCompilation = candidates.Where((_, index) => pending[index]).ToArray();

        var changedOutputs = pendingCompilation.Select(item => item.Action.Output).ToHashSet(StringComparer.Ordinal);
        var archives = new List<OutputAction>();
        bool IsExecutable(EvaluatedModule module) => project.Target.OutputKind != TargetOutputKind.StaticLibrary &&
            string.Equals(module.Id, project.Target.EntryModule, StringComparison.OrdinalIgnoreCase);
        string Binary(EvaluatedModule module) => Path.Combine(binaryRoot, module.Id, installation.BinaryName(module.Id, IsExecutable(module)));
        string[] Objects(EvaluatedModule module) => compilation.Where(action => action.Module == module.Id).Select(action => action.Output).ToArray();
        bool HasObjects(EvaluatedModule module) => compilation.Any(action => action.Module == module.Id);

        async Task<OutputAction?> PlanOutputAsync(NativeCommand command, string path, string[] inputs, bool executable,
            string[]? additionalOutputs = null, string? gameModulePointer = null)
        {
            var statePath = Path.Combine(objectRoot, Path.GetFileName(path) + ".state.json");
            var signature = ActionCache.Signature(command, identity, "");
            string[] outputs = project.Platform == "Windows" && executable ? [path, Path.ChangeExtension(path, ".pdb")] : [path];
            if (additionalOutputs is not null)
            {
                outputs = [.. outputs, .. additionalOutputs];
            }
            if (gameModulePointer is not null)
            {
                outputs = [.. outputs, gameModulePointer];
            }
            if (!inputs.Any(changedOutputs.Contains) &&
                await ActionCache.IsCurrentAsync(statePath, signature, inputs, outputs, cancellationToken) &&
                (gameModulePointer is null || await HasPublishedGameModuleAsync(gameModulePointer, path, cancellationToken)))
            {
                return null;
            }

            // A planned producer makes its consumers pending even if it eventually emits identical bytes.
            changedOutputs.UnionWith(outputs);
            return new(command, path, statePath, signature, inputs, outputs);
        }

        foreach (var module in modules.Where(module => HasObjects(module) && !IsExecutable(module) && !configuration.IsNativeGameModule(module.Id)))
        {
            var objects = Objects(module);
            var action = await PlanOutputAsync(installation.Archive(project.Root, Binary(module), objects), Binary(module), objects, false);
            if (action is not null)
            {
                archives.Add(action);
            }
        }

        OutputAction? link = null;
        var entry = modules.SingleOrDefault(IsExecutable);
        if (entry is not null)
        {
            var objects = Objects(entry);
            var libraries = modules.Where(module => HasObjects(module) && module.Id != entry.Id && !configuration.IsNativeGameModule(module.Id))
                .Select(module => (Path: Binary(module), WholeArchive: module.Definition.LinkWholeArchive)).ToArray();
            var systemLibraries = modules.Where(module => !configuration.IsNativeGameModule(module.Id))
                .SelectMany(module => module.Definition.SystemLibraries).Distinct(StringComparer.Ordinal).ToArray();
            var frameworks = modules.SelectMany(module => module.Definition.Frameworks).Distinct(StringComparer.Ordinal).ToArray();
            var linkInputs = await installation.LinkInputsAsync(systemLibraries, frameworks, configurationName, cancellationToken);
            var command = installation.Link(project.Root, Binary(entry), objects, libraries, systemLibraries, frameworks, project.Target.OutputKind, configurationName);
            link = await PlanOutputAsync(command, Binary(entry),
                objects.Concat(libraries.Select(library => library.Path)).Concat(linkInputs).ToArray(), true,
                configuration.NativeGameModule is null ? null : [Path.ChangeExtension(Binary(entry), ".lib")]);
        }

        OutputAction? gameLink = null;
        (string Pointer, string Host)? gamePublication = null;
        var hostStamp = Path.Combine(objectRoot, "NativeGameHost.sha256");
        string? hostContract = null;

        async Task<string> HostStampAsync(string host, CancellationToken token)
        {
            var binaries = await ActionCache.SnapshotAsync([host, Path.ChangeExtension(host, ".lib")], token);
            return ActionCache.Hash(hostContract + JsonSerializer.Serialize(binaries));
        }
        if (configuration.NativeGameModule is { } gameModuleId && selected.TryGetValue(gameModuleId, out var gameModule))
        {
            var host = Binary(configuration.Modules[project.Target.EntryModule]);
            var importLibrary = Path.ChangeExtension(host, ".lib");
            if (link is null && (!File.Exists(host) || !File.Exists(importLibrary)))
            {
                throw new InvalidOperationException("Build the full editor target before rebuilding its nativeGameModule.");
            }

            hostContract = await HostContractAsync(configuration, identity, objectRoot, cancellationToken);
            if (gameModuleOnly is not null && (!File.Exists(hostStamp) ||
                await File.ReadAllTextAsync(hostStamp, cancellationToken) != await HostStampAsync(host, cancellationToken)))
            {
                throw new InvalidOperationException("The native game host contract changed or is missing. " +
                    "Close the editor and rebuild the full editor target before refreshing.");
            }

            var objects = Objects(gameModule);
            var dll = Path.Combine(objectRoot, gameModule.Id, gameModule.Id + ".dll");
            var systemLibraries = gameModule.Definition.SystemLibraries.ToArray();
            var systemInputs = await installation.LinkInputsAsync(systemLibraries, [], configurationName, cancellationToken);
            var command = ((VisualStudioInstallation)installation).LinkGameModule(project.Root, dll, objects, importLibrary, systemLibraries);
            var gameModulePointer = GameModulePointer(binaryRoot, gameModule.Id);
            gamePublication = (gameModulePointer, host);
            gameLink = await PlanOutputAsync(command, dll, [.. objects, host, importLibrary, .. systemInputs], true,
                gameModulePointer: gameModulePointer);
        }

        List<string>? packageFiles = package ? [] : null;
        List<string>? packageAssemblies = package ? [] : null;
        var managed = gameModuleOnly is not null ? [] : await ManagedBuilder.PlanAsync(project, configuration, modules, cancellationToken, packageFiles, packageAssemblies);
        var deployments = new List<FileDeployment>();
        var destinations = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        GameContent? gameContent = null;
        if (entry is not null)
        {
            if (!mobilePackage)
            {
                packageFiles?.Add(Binary(entry));
            }
            if (await ManagedHostDeployment.PlanAsync(project, configurationName, cancellationToken) is { } host)
            {
                deployments.Add(host);
            }
            if (project.Target.ScriptEntryPoint is not null)
            {
                packageFiles?.Add(ManagedHostDeployment.OutputPath(project, configurationName));
            }

            var executableDirectory = Path.GetDirectoryName(Binary(entry))!;
            var isEditor = modules.Any(module => module.Definition.Role == ModuleRole.Editor);
            var inactiveDescriptors = inactiveSurfaceAssets.Select(shader => shader.DescriptorPath)
                .ToHashSet(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
            if (project.Manifest.Owner == ProjectOwner.Game && !isEditor &&
                selected.ContainsKey("libe.Launch") && selected.ContainsKey("libe.Engine"))
            {
                gameContent = new GameContent(Path.Combine(executableDirectory, "GameContent"), project.Target.Type == TargetType.Server);
                await gameContent.PrepareAsync(project, objectRoot, deployments, cancellationToken, inactiveDescriptors);
            }

            async Task StageRuntimeAssetAsync(string source, string relative)
            {
                if (!destinations.TryAdd(relative, source))
                {
                    throw new InvalidOperationException($"Duplicate runtime asset destination: {relative}");
                }

                if (gameContent?.IncludeRuntimeAsset(source) == true)
                {
                    return;
                }
                if (mobilePackage)
                {
                    throw new NotSupportedException($"{project.Platform} requires a registered runtime asset in an Engine game: {source}");
                }

                var destination = Path.Combine(executableDirectory, relative);
                packageFiles?.Add(destination);
                var state = Path.Combine(objectRoot, "RuntimeAssets", relative + ".state.json");
                if (await FileDeployment.PlanAsync(source, destination, state, cancellationToken) is { } assetDeployment)
                {
                    deployments.Add(assetDeployment);
                }
            }

            foreach (var module in modules)
            {
                foreach (var asset in module.Definition.RuntimeAssets)
                {
                    var (source, relative) = ResolveRuntimeAsset(module.ProjectRoot, module.Directory, module.Id, asset);
                    var descriptor = source.EndsWith(".meta", StringComparison.OrdinalIgnoreCase) ? source[..^5] : source;
                    if (!inactiveDescriptors.Contains(descriptor))
                    {
                        await StageRuntimeAssetAsync(source, relative);
                    }
                }
            }

            if (isEditor)
            {
                var engineRoot = project.EngineRoot ?? project.Root;
                var builtInShaders = Path.Combine("Assets", "BuiltIn", "Shaders") + Path.DirectorySeparatorChar;
                var sources = surfaceAssets
                    .Where(shader => Path.GetRelativePath(engineRoot, shader.DescriptorPath)
                        .StartsWith(builtInShaders, StringComparison.Ordinal))
                    .SelectMany(shader => new[] { shader.DescriptorPath, shader.DescriptorPath + ".meta", shader.SourcePath })
                    .Distinct(StringComparer.Ordinal);
                foreach (var source in sources)
                {
                    var relative = Path.GetRelativePath(engineRoot, source);
                    if (!destinations.TryGetValue(relative, out var stagedSource) || stagedSource != source)
                    {
                        await StageRuntimeAssetAsync(source, relative);
                    }
                }
            }
            if (gameContent is not null && packageFiles is not null)
            {
                packageFiles.AddRange(gameContent.PackageFiles(executableDirectory, cancellationToken));
            }
        }
        if (packageFiles is not null && entry is null)
        {
            throw new InvalidOperationException("The package target must produce a native executable.");
        }
        var total = shaders.Length + pendingCompilation.Length + archives.Count +
            (link is null ? 0 : 1) + (gameLink is null ? 0 : 1) + managed.Length + deployments.Count;
        var progress = new BuildProgress(total, output);
        reportPackageStage?.Invoke("BuildPlayer");
        output.WriteLine($"Building {moduleId ?? project.Target.EntryModule} ({project.Platform}/{project.Architecture}/{configurationName}): {progress.Total} tasks.");
        var shadersCompiled = 0;
        var compiled = 0;
        var archived = 0;
        var linked = 0;
        var managedCompiled = 0;
        var staged = 0;

        async Task RunOutputAsync(OutputAction action, CancellationToken token, (string Pointer, string Host)? publication = null)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(action.Output)!);
            File.Delete(action.StatePath);
            // Recreate archives instead of updating them: removed source objects must not survive in an archive.
            File.Delete(action.Output);
            await progress.RunAsync("Link", Path.GetFileName(action.Output),
                async () =>
                {
                    var diagnostics = await RunWithResponseFileAsync(installation, action.Command, action.StatePath + ".rsp", token);
                    if (publication is { } game)
                    {
                        if (hostContract != await HostContractAsync(configuration, identity, objectRoot, token))
                        {
                            throw new InvalidOperationException("Host headers changed during compilation. Rebuild the full editor target.");
                        }
                        await PublishGameModuleAsync(action.Output, game.Pointer, game.Host, token);
                    }
                    return diagnostics;
                });
            await ActionCache.SaveAsync(action.StatePath, action.Signature, action.Inputs, action.Outputs, token);
        }

        try
        {
            var actions = new List<NativeBuildAction>();
            foreach (var deployment in deployments)
            {
                actions.Add(new(deployment.Output, [deployment.Source], async token =>
                {
                    await progress.RunAsync("Stage", Path.GetFileName(deployment.Output), () => deployment.ExecuteAsync(token));
                    Interlocked.Increment(ref staged);
                }));
            }
            foreach (var action in managed)
            {
                actions.Add(new(action.Output, action.Inputs, async token =>
                {
                    await progress.RunAsync("Managed", Path.GetFileName(action.Output),
                        () => ManagedBuilder.ExecuteAsync(action, token));
                    Interlocked.Increment(ref managedCompiled);
                }));
            }
            foreach (var shader in shaders)
            {
                actions.Add(new(shader.Output, [], async token =>
                {
                    await progress.RunAsync("Shader", Path.GetFileName(shader.Asset?.DescriptorPath ?? shader.Output),
                        () => ShaderCompiler.ExecuteAsync(shader, token));
                    Interlocked.Increment(ref shadersCompiled);
                }));
            }

            // Outputs with only cached inputs are ready before unrelated queued compilation.
            foreach (var archive in archives)
            {
                actions.Add(new(archive.Output, archive.Inputs, async token =>
                {
                    await RunOutputAsync(archive, token);
                    Interlocked.Increment(ref archived);
                }));
            }
            if (link is not null)
            {
                actions.Add(new(link.Output, link.Inputs, async token =>
                {
                    await RunOutputAsync(link, token);
                    Interlocked.Increment(ref linked);
                }));
            }

            if (gameLink is not null)
            {
                // Publish the DLL only after the companion surface shaders have compiled successfully.
                var inputs = gameLink.Inputs.Concat(shaders.Where(shader => shader.Asset is not null)
                    .Select(shader => shader.Output)).ToArray();
                actions.Add(new(gameLink.Output, inputs, async token =>
                {
                    await RunOutputAsync(gameLink, token, gamePublication);
                    Interlocked.Increment(ref linked);
                }));
            }

            foreach (var item in pendingCompilation)
            {
                var action = item.Action;
                // Preserve the native shader-header barrier while independent managed actions run immediately.
                actions.Add(new(action.Output, shaderHeaders.Select(shader => shader.Output).ToArray(), async token =>
                {
                    Directory.CreateDirectory(Path.GetDirectoryName(action.Output)!);
                    var statePath = action.Output + ".state.json";
                    File.Delete(statePath);
                    File.Delete(action.Dependencies);
                    File.Delete(action.Output);
                    await progress.RunAsync("Compile", Path.GetFileName(action.Source), async () =>
                    {
                        var diagnostics = await RunWithResponseFileAsync(installation, action.Command, action.Output + ".rsp", token);
                        // MSVC echoes the input basename even with /nologo. Keep actual diagnostics only.
                        return string.Join(Environment.NewLine, diagnostics.Split('\n')
                            .Where(line => line.TrimEnd('\r') != Path.GetFileName(action.Source)));
                    });
                    var dependencies = await installation.ReadDependenciesAsync(action.Dependencies, token);
                    var inputs = dependencies.Select(path => Path.GetFullPath(path, project.Root)).Append(action.Source);
                    await ActionCache.SaveAsync(statePath, item.Signature, inputs, [action.Output], token);
                    Interlocked.Increment(ref compiled);
                }));
            }

            await NativeActionScheduler.ExecuteAsync(actions, jobs, cancellationToken);
            if (buildsTarget && gamePublication is { } publication)
            {
                await File.WriteAllTextAsync(hostStamp, await HostStampAsync(publication.Host, cancellationToken), cancellationToken);
            }
            gameContent?.RemoveObsoleteAssets();
            if (entry is not null && inactiveSurfaceAssets.Length != 0)
            {
                var executableDirectory = Path.GetDirectoryName(Binary(entry))!;
                ValidateOutputTree(project.Root, executableDirectory);
                foreach (var shader in inactiveSurfaceAssets)
                {
                    cancellationToken.ThrowIfCancellationRequested();
                    shader.RemoveOutputs(executableDirectory, destinations.ContainsKey(shader.RuntimePath));
                }
            }
        }
        catch (Exception exception)
        {
            var failedTasks = exception is NativeBuildFailedException failure
                ? $", {failure.InnerExceptions.Count} failed, {failure.Skipped} skipped"
                : "";
            output.WriteLine(FormattableString.Invariant($"Build {(cancellationToken.IsCancellationRequested ? "cancelled" : "failed")}: {shadersCompiled} shaders, {compiled} compiled, {archived} archived, {linked} linked, {managedCompiled} managed, {staged} staged{failedTasks} in {elapsed.Elapsed.TotalSeconds:F2}s."));
            throw;
        }

        output.WriteLine(FormattableString.Invariant($"Build complete: {shadersCompiled} shaders, {compiled} compiled, {archived} archived, {linked} linked, {managedCompiled} managed, {staged} staged in {elapsed.Elapsed.TotalSeconds:F2}s."));
        if (packageFiles is not null)
        {
            reportPackageStage?.Invoke("PackageAssets");
            if (packageOutput is null)
            {
                ValidateOutputTree(project.Root, packageDestination);
            }
            else
            {
                ValidateExplicitPackagePath(packageDestination);
            }
            if (symbolRoot is not null)
            {
                ValidateOutputTree(project.Root, symbolRoot);
            }
            string? content = null;
            if (mobilePackage && packageFiles.Count != 0)
            {
                content = Path.Combine(objectRoot, "PlayerContent");
                ValidateOutputTree(project.Root, content);
                await GamePackage.WriteAsync(Path.GetDirectoryName(Binary(entry!))!, content, packageFiles, cancellationToken,
                    schemas: ArchiveSchemaCatalog.ForTarget(configuration.Modules.Values));
            }
            if (mobilePackage && project.Platform != "Android")
            {
                var staging = Path.Combine(objectRoot, "App");
                RemoveOutputTree(project.Root, staging);
                var bundle = await IosPackage.CreateAsync(project, staging, Binary(entry!), content, cancellationToken);
                await GamePackage.WriteAsync(staging, packageDestination, Directory.EnumerateFiles(bundle, "*", SearchOption.AllDirectories),
                    cancellationToken, replaceExisting: packageOutput is null);
                var kind = project.Platform == "iOSSimulator" ? "Simulator" : "Unsigned device";
                output.WriteLine($"{kind} app: " + Path.Combine(packageDestination, Path.GetFileName(bundle)));
                return new(compiled, archived, linked, managedCompiled);
            }
            if (mobilePackage)
            {
                var staging = Path.Combine(objectRoot, "Apk");
                var keyDirectory = Path.Combine(project.Root, "Artifacts", "Android");
                ValidateOutputTree(project.Root, staging);
                ValidateOutputTree(project.Root, keyDirectory);
                var signed = await AndroidPackage.CreateAsync(project, staging, keyDirectory,
                    (AndroidNdkInstallation)installation, Binary(entry!), content, cancellationToken);
                await GamePackage.WriteAsync(staging, packageDestination, [signed], cancellationToken,
                    replaceExisting: packageOutput is null);
                output.WriteLine("Development APK (test key): " + Path.Combine(packageDestination, Path.GetFileName(signed)));
                return new(compiled, archived, linked, managedCompiled);
            }

            var executable = Path.GetRelativePath(binaryRoot, Binary(entry!));
            var (count, symbols) = await GamePackage.WriteAsync(binaryRoot, packageDestination, packageFiles, cancellationToken,
                replaceExisting: packageOutput is null,
                schemas: ArchiveSchemaCatalog.ForTarget(configuration.Modules.Values),
                managedAssemblies: packageAssemblies,
                symbols: symbolRoot is null ? null : new PackageSymbols(symbolRoot, executable));
            output.WriteLine($"Packaged {count} files in {packageDestination}.");
            output.WriteLine("Package executable: " + Path.Combine(packageDestination, executable));
            if (symbols is not null)
            {
                output.WriteLine("Package symbols: " + symbols);
            }
        }
        return new(compiled, archived, linked, managedCompiled);
    }

    internal static (string Source, string Relative) ResolveRuntimeAsset(
        string projectRoot, string moduleDirectory, string moduleId, string asset)
    {
        var assetsRoot = Path.Combine(projectRoot, "Assets");
        var relativePath = asset.Replace('\\', '/');
        if (relativePath.StartsWith("../", StringComparison.Ordinal))
        {
            // Older rules use a path from the module to the same owning Assets directory.
            var legacyPrefix = Path.GetRelativePath(moduleDirectory, assetsRoot).Replace('\\', '/') + "/";
            var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
            if (relativePath.StartsWith(legacyPrefix, comparison))
            {
                relativePath = relativePath[legacyPrefix.Length..];
            }
        }

        var parts = relativePath.Split('/');
        if (parts.Any(part => part.Length == 0 || part.EndsWith('.') || part.EndsWith(' ') ||
            part.Any(character => char.IsControl(character) || "<>:\"|?*".Contains(character))))
        {
            throw new InvalidOperationException(
                $"{moduleId}: expected a file path relative to Assets/ without absolute or parent components: '{asset}'. " +
                "For an old module-relative path, remove the prefix through Assets/.");
        }

        var relative = Path.Combine("Assets", Path.Combine(parts));
        var source = assetsRoot;
        for (var index = 0; index <= parts.Length; ++index)
        {
            if (index > 0)
            {
                source = Path.Combine(source, parts[index - 1]);
            }

            var isFile = index == parts.Length;
            if (!(isFile ? File.Exists(source) : Directory.Exists(source)))
            {
                throw new InvalidOperationException($"{moduleId}: expected an existing runtime file under Assets/: '{asset}'.");
            }
            if ((File.GetAttributes(source) & FileAttributes.ReparsePoint) != 0)
            {
                throw new InvalidOperationException($"{moduleId}: runtime asset '{asset}' crosses a link at '{source}'.");
            }
            if (!isFile && Manifest.IsProjectRoot(source))
            {
                throw new InvalidOperationException($"{moduleId}: runtime asset '{asset}' crosses a nested project at '{source}'.");
            }
        }

        return (source, relative);
    }

    // A module-only link sees the current headers but uses a previously linked host.
    // Fingerprint the two sides' compile settings and all host headers, including generated reflection.
    private static async Task<string> HostContractAsync(EvaluatedConfiguration configuration, string toolchain,
        string objectRoot, CancellationToken cancellationToken)
    {
        var modules = configuration.Modules.Values.OrderBy(module => module.Id, StringComparer.Ordinal).ToArray();
        var settings = modules.Select(module => new
        {
            module.Id,
            Settings = ModuleSettings.For(configuration, module),
        });
        var host = modules.Where(module => !configuration.IsNativeGameModule(module.Id)).ToArray();
        var generated = host.Where(module => module.Definition.GenerateReflection)
            .SelectMany(module => Directory.EnumerateFiles(module.PublicIncludes[^1], "*.generated.h", SearchOption.AllDirectories));
        // Shader headers in Obj are generated after planning and never exported to game code.
        var headers = host.SelectMany(module => module.Headers)
            .Where(path => !path.StartsWith(objectRoot + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase));
        var inputs = await ActionCache.SnapshotAsync(headers.Concat(generated), cancellationToken);
        return ActionCache.Hash(JsonSerializer.Serialize(new { toolchain, settings, inputs }));
    }

    internal static string GameModulePointer(string binaryRoot, string moduleId) =>
        Path.Combine(binaryRoot, "NativeGame", moduleId, "current.txt");

    private static async Task<bool> HasPublishedGameModuleAsync(string pointer, string dll, CancellationToken cancellationToken)
    {
        var relative = (await File.ReadAllTextAsync(pointer, cancellationToken)).Trim().Split('/');
        if (relative.Length != 2 || !Guid.TryParseExact(relative[0], "N", out _) || relative[1] != Path.GetFileName(dll))
        {
            return false;
        }
        var published = Path.Combine(Path.GetDirectoryName(pointer)!, relative[0], relative[1]);
        return File.Exists(published) && File.Exists(Path.ChangeExtension(published, ".pdb")) &&
            File.Exists(Path.Combine(Path.GetDirectoryName(published)!, "host.sha256"));
    }

    private static async Task PublishGameModuleAsync(string dll, string pointer, string host, CancellationToken cancellationToken)
    {
        var root = Path.GetDirectoryName(pointer)!;
        ValidateOutputAncestors(root);
        var previous = File.Exists(pointer) ? (await File.ReadAllTextAsync(pointer, cancellationToken)).Split('/')[0] : null;
        var version = Guid.NewGuid().ToString("N");
        var versionDirectory = Path.Combine(root, version);
        var pending = Path.Combine(root, version + ".tmp");
        Directory.CreateDirectory(versionDirectory);
        try
        {
            File.Copy(dll, Path.Combine(versionDirectory, Path.GetFileName(dll)));
            var pdb = Path.ChangeExtension(dll, ".pdb");
            File.Copy(pdb, Path.Combine(versionDirectory, Path.GetFileName(pdb)));
            var hostIdentity = await ActionCache.SnapshotAsync([host], cancellationToken);
            await File.WriteAllTextAsync(Path.Combine(versionDirectory, "host.sha256"), hostIdentity[host] + "\n", cancellationToken);
            await File.WriteAllTextAsync(pending, version + "/" + Path.GetFileName(dll) + "\n", cancellationToken);
            cancellationToken.ThrowIfCancellationRequested();
            File.Move(pending, pointer, overwrite: true);
            PruneGameModules(root, Path.GetFileName(dll), version, previous);
        }
        finally
        {
            File.Delete(pending);
        }
    }

    private static void PruneGameModules(string root, string dll, string current, string? previous)
    {
        // The partition lock serializes publishers. Never recurse into a version directory.
        try
        {
            foreach (var directory in new DirectoryInfo(root).EnumerateDirectories())
            {
                if (!Guid.TryParseExact(directory.Name, "N", out _) || directory.Name == current ||
                    directory.Name == previous || directory.Attributes.HasFlag(FileAttributes.ReparsePoint))
                {
                    continue;
                }
                try
                {
                    var binary = Path.Combine(directory.FullName, dll);
                    var stamp = Path.Combine(directory.FullName, "host.sha256");
                    if (!File.Exists(stamp))
                    {
                        continue;
                    }
                    // Windows refuses deletion of a mapped image. Leave its symbols and stamp intact.
                    File.Delete(binary);
                    File.Delete(Path.ChangeExtension(binary, ".pdb"));
                    File.Delete(stamp);
                    directory.Delete();
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException)
                {
                    // Retained by an editor/debugger or contains unrelated files. Retry on a later publication.
                }
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // Cleanup cannot invalidate a successfully published version.
        }
    }

    private sealed record OutputAction(NativeCommand Command, string Output, string StatePath, string Signature, string[] Inputs, string[] Outputs);

    private static async Task<string> RunWithResponseFileAsync(Installation installation, NativeCommand command,
        string path, CancellationToken cancellationToken)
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
            Arguments = installation.ResponseFileArguments(path)
        }).RunAsync(cancellationToken);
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
            // Windows reports sharing/lock violations. EWOULDBLOCK is 11 on Linux and 35 on macOS.
            catch (IOException exception) when ((exception.HResult & 0xffff) is 32 or 33 or 11 ||
                (OperatingSystem.IsMacOS() && (exception.HResult & 0xffff) == 35))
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
        ValidateOutputTree(root, path);
        if (Directory.Exists(path))
        {
            Directory.Delete(path, recursive: true);
        }
    }

    private static void ValidateOutputTree(string root, string path)
    {
        var artifacts = Path.GetFullPath(Path.Combine(root, "Artifacts")) + Path.DirectorySeparatorChar;
        var full = Path.GetFullPath(path);
        var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        if (!full.StartsWith(artifacts, comparison))
        {
            throw new InvalidOperationException($"Output path escapes Artifacts: {full}");
        }

        ValidateOutputAncestors(full);
    }

    private static void ValidateExplicitPackagePath(string path)
    {
        ValidateOutputAncestors(path);
        if (path == Path.GetPathRoot(path) || File.Exists(path) ||
            Directory.Exists(path) && Directory.EnumerateFileSystemEntries(path).Any())
        {
            throw new InvalidOperationException("Choose a new or empty output folder.");
        }
    }

    private static void ValidateOutputAncestors(string full)
    {
        for (var directory = new DirectoryInfo(full); directory is not null; directory = directory.Parent)
        {
            if (directory.Exists && directory.Attributes.HasFlag(FileAttributes.ReparsePoint))
            {
                throw new InvalidOperationException($"Refusing to use a redirected output path: {directory.FullName}");
            }
        }
    }
}
