using System.Text;
using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal sealed record ShaderAction(string Module, string Source, string EntryPoint, string Binary, string? Header,
    string Dependencies, string StatePath, string Signature, NativeCommand Command, bool UsesDxc,
    NativeCommand[] FollowupCommands, SurfaceShaderAsset? Asset)
{
    public string Output => Header ?? Asset!.Output;
    public string[] Outputs => [Binary, Output];
    public string[] Inputs => Asset is null ? [Source] : [Source, Asset.SourcePath, Asset.DescriptorPath, Asset.DescriptorPath + ".meta"];
}

internal static class ShaderCompiler
{
    public static async Task<ShaderAction[]> PlanAsync(EvaluatedProject project, EvaluatedConfiguration configuration, EvaluatedModule[] modules,
        string objectRoot, SurfaceShaderAsset[] assets, CancellationToken cancellationToken)
    {
        var raySource = modules.Any(module => module.Id == "libe.RenderCore")
            ? await SurfaceShaderAsset.PrepareRayShaderAsync(project.EngineRoot ?? project.Root, objectRoot, assets, cancellationToken)
            : null;
        var sources = GetSources(project.Root, configuration, modules, objectRoot, assets, raySource).ToArray();
        if (sources.Length == 0)
        {
            return [];
        }

        if (project.Platform == "MacOS")
        {
            return await MetalShaderCompiler.PlanAsync(project, sources, configuration.ToonRenderingDefinition, cancellationToken);
        }

        var (tool, identity) = await DiscoverDxcAsync(cancellationToken);
        var pending = new List<ShaderAction>();
        foreach (var (module, shader, directory, asset, includePaths) in sources)
        {
            Directory.CreateDirectory(directory);
            var source = Path.GetFullPath(shader.Source, module.Directory);
            var binary = Path.Combine(directory, shader.Name + (project.Platform == "Windows" ? ".dxil" : ".spv"));
            var header = asset is null ? Path.Combine(directory, shader.Name + ".generated.h") : null;
            var command = CreateDxcCommand(project, shader, asset?.Configuration ?? module.Configuration,
                tool, source, binary, includePaths, configuration.ToonRenderingDefinition);
            var search = SearchIdentity(asset?.SourcePath ?? source, includePaths, cancellationToken);
            var signature = ActionCache.Signature(command, identity, search +
                (asset is null ? "embedded-header-v2:" + shader.Name : "surface-shader-v3:" + asset.RayId + ":" + asset.Output));
            var action = new ShaderAction(module.Id, source, shader.EntryPoint, binary, header, binary + ".d",
                binary + ".state.json", signature, command, true, [], asset);
            if (!await ActionCache.IsCurrentAsync(action.StatePath, signature, action.Inputs, action.Outputs, cancellationToken))
            {
                pending.Add(action);
            }
        }

        return pending.ToArray();
    }

    internal sealed record SourceDefinition(EvaluatedModule Module, ShaderDefinition Shader, string Directory,
        SurfaceShaderAsset? Asset, string[] IncludePaths);

    private static IEnumerable<SourceDefinition> GetSources(string projectRoot, EvaluatedConfiguration configuration, EvaluatedModule[] modules,
        string objectRoot, SurfaceShaderAsset[] assets, string? raySource)
    {
        var artifacts = Path.Combine(projectRoot, "Artifacts") + Path.DirectorySeparatorChar;
        string[] Includes(EvaluatedModule module) => ModuleSettings.For(configuration, module).Includes
            .Where(path => !path.StartsWith(artifacts, StringComparison.OrdinalIgnoreCase))
            .Prepend(Path.Combine(module.ProjectRoot, "Assets", "Shaders"))
            .Distinct(StringComparer.Ordinal).ToArray();

        foreach (var module in modules.Where(module => !module.Definition.Shaders.IsEmpty))
        {
            var includes = Includes(module);
            foreach (var shader in module.Definition.Shaders)
            {
                var definition = raySource is not null && module.Id == "libe.RenderCore" &&
                    Path.GetFileName(shader.Source) == "StaticMesh.hlsl"
                    ? shader with
                    {
                        Source = raySource,
                    }
                    : shader;
                yield return new(module, definition, Path.Combine(objectRoot, module.Id, "Shaders"), null, includes);
            }
        }

        if (assets.Length != 0)
        {
            var renderer = modules.Single(module => module.Id == "libe.RenderCore");
            var includes = Includes(renderer);
            foreach (var asset in assets)
            {
                yield return new(renderer, asset.Definition, Path.GetDirectoryName(asset.WrapperPath)!, asset, includes);
            }
        }
    }

    internal static async Task<(string Tool, string Identity)> DiscoverDxcAsync(CancellationToken cancellationToken)
    {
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
        return (tool, ActionCache.Hash(JsonSerializer.Serialize(await ActionCache.SnapshotAsync(tools, cancellationToken))));
    }

    internal static string SearchIdentity(string source, string[] includePaths, CancellationToken cancellationToken) =>
        ActionCache.SearchIdentity(includePaths.Prepend(Path.GetDirectoryName(source)!), cancellationToken);

    internal static NativeCommand CreateDxcCommand(EvaluatedProject project, ShaderDefinition shader,
        BuildConfiguration configuration, string tool, string source, string output, string[] includePaths,
        string toonRenderingDefinition)
    {
        string Relative(string path) => Path.GetRelativePath(project.Root, path).Replace('\\', '/');
        var arguments = new List<string>
        {
            Relative(source),
        };
        if (shader.EntryPoint.Length != 0)
        {
            arguments.AddRange(["-E", shader.EntryPoint]);
        }
        arguments.AddRange([
            "-T", shader.Profile, "-HV", "2021", "-Zpr", "-WX",
            "-Fo", Relative(output),
            "-D", project.Platform == "Windows" ? "LIBE_SHADER_D3D12=1" : "LIBE_SHADER_D3D12=0",
            "-D", project.Platform == "Linux" ? "LIBE_SHADER_VULKAN=1" : "LIBE_SHADER_VULKAN=0",
            "-D", project.Platform == "MacOS" ? "LIBE_SHADER_METAL=1" : "LIBE_SHADER_METAL=0",
            "-D", toonRenderingDefinition,
        ]);
        // Older Linux DXC builds reject non-ASCII absolute include paths.
        foreach (var path in includePaths)
        {
            arguments.AddRange(["-I", Relative(path)]);
        }
        var isRayLibrary = shader.Profile == "lib_6_3";
        if (isRayLibrary)
        {
            arguments.AddRange(["-D", "LIBE_SHADER_RAY_DISPATCH=1"]);
        }

        var isRayCompute = shader.Profile == "cs_6_5";
        if (isRayCompute)
        {
            arguments.AddRange(["-D", "LIBE_SHADER_RAY_COMPUTE=1"]);
        }

        var isRayProfile = shader.Profile == "ps_6_5" || isRayCompute;
        if (isRayProfile)
        {
            arguments.AddRange(["-D", "LIBE_SHADER_RAY_QUERY=1"]);
        }

        // The Metal ray path needs optimized SPIR-V even when the native target is Debug.
        var isDebug = configuration == BuildConfiguration.Debug;
        var optimize = !isDebug || shader.OptimizeInDebug || (project.Platform == "MacOS" && isRayProfile);
        arguments.Add(optimize ? "-O3" : "-Od");
        if (isDebug && project.Platform == "Windows")
        {
            arguments.AddRange(["-Zi", "-Qembed_debug"]);
        }
        switch (project.Platform)
        {
            case "Windows":
                break;
            case "Linux":
                arguments.Add("-spirv");
                if (isRayLibrary)
                {
                    arguments.AddRange(["-fspv-target-env=vulkan1.2", "-fspv-extension=SPV_KHR_ray_tracing"]);
                }
                else
                {
                    arguments.AddRange(isRayProfile
                        ? ["-fspv-target-env=vulkan1.2", "-fspv-extension=SPV_KHR_ray_query"]
                        : ["-fspv-target-env=vulkan1.1"]);
                }
                if (shader.Profile.StartsWith("vs_", StringComparison.Ordinal))
                {
                    arguments.Add("-fvk-invert-y");
                }
                break;
            case "MacOS":
                arguments.Add("-spirv");
                arguments.AddRange(isRayProfile
                    ? ["-fspv-target-env=vulkan1.2", "-fspv-extension=SPV_KHR_ray_query"]
                    : ["-fspv-target-env=vulkan1.1"]);
                // Separate descriptor sets keep the texture and sampler's slot zero distinct in SPIR-V.
                // SPIRV-Cross preserves the binding numbers as Metal's per-resource-type slots.
                arguments.AddRange([
                    "-fvk-bind-register", "b0", "0", "1", "0",
                    "-fvk-bind-register", "b1", "0", "2", "0",
                    "-fvk-bind-register", "t0", "0", "0", "1",
                    "-fvk-bind-register", "t1", "0", "1", "1",
                    // Acceleration structures occupy Metal buffer slots, so keep them in a separate set.
                    "-fvk-bind-register", "t2", "0", "2", "3",
                    "-fvk-bind-register", "t3", "0", "3", "3",
                    "-fvk-bind-register", "t4", "0", "4", "1",
                    "-fvk-bind-register", "t5", "0", "5", "1",
                    "-fvk-bind-register", "t6", "0", "6", "1",
                    "-fvk-bind-register", "s0", "0", "0", "2"]);
                if (isRayCompute)
                {
                    arguments.AddRange([
                        "-fvk-bind-register", "u0", "0", "4", "1",
                        "-fvk-bind-register", "u1", "0", "5", "1"]);
                }
                else if (shader.Profile.StartsWith("cs_", StringComparison.Ordinal))
                {
                    // General compute writes to a buffer. Use a separate Metal buffer slot from b0, t0 and t2.
                    arguments.AddRange(["-fvk-bind-register", "u0", "0", "3", "4"]);
                }
                break;
            default:
                throw new NotSupportedException($"Shader compilation is not supported for {project.Platform}.");
        }

        return new NativeCommand(tool, arguments.ToArray(), project.Root, new Dictionary<string, string>());
    }

    public static async Task<string> ExecuteAsync(ShaderAction action, CancellationToken cancellationToken)
    {
        File.Delete(action.StatePath);
        if (action.Header is { } header)
        {
            File.Delete(header);
        }
        File.Delete(action.Binary);
        File.Delete(action.Dependencies);
        var diagnostics = await action.Command.RunAsync(cancellationToken);
        if (action.UsesDxc)
        {
            await (action.Command with
            {
                Arguments = action.Command.Arguments.Concat(new[]
                {
                    "-MD", "-MF", Path.GetRelativePath(action.Command.WorkingDirectory, action.Dependencies).Replace('\\', '/'),
                }).ToArray(),
            }).RunAsync(cancellationToken);
        }
        foreach (var command in action.FollowupCommands)
        {
            try
            {
                diagnostics += await command.RunAsync(cancellationToken);
            }
            catch (InvalidOperationException exception) when (action.UsesDxc)
            {
                throw new InvalidOperationException($"{action.Source} ({action.EntryPoint}): {exception.Message}", exception);
            }
        }

        var bytes = await File.ReadAllBytesAsync(action.Binary, cancellationToken);
        if (bytes.Length == 0 || (action.FollowupCommands.Length == 0 && bytes.Length % 4 != 0))
        {
            throw new InvalidOperationException($"Invalid compiled shader: {action.Binary}");
        }

        if (action.Asset is { } asset)
        {
            await asset.WriteCompiledAsync(bytes, cancellationToken);
        }
        else
        {
            await WriteHeaderAsync(action.Header!, Path.GetFileNameWithoutExtension(action.Binary), bytes, cancellationToken);
        }

        var dependencyText = await File.ReadAllTextAsync(action.Dependencies, cancellationToken);
        var inputs = (action.UsesDxc ? DependencyFile.ReadDxc(dependencyText) : DependencyFile.ReadMake(dependencyText))
            .Select(path => Path.GetFullPath(path, action.Command.WorkingDirectory)).Concat(action.Inputs);
        await ActionCache.SaveAsync(action.StatePath, action.Signature, inputs, action.Outputs, cancellationToken);
        return diagnostics;
    }

    private static async Task WriteHeaderAsync(string header, string name, byte[] bytes, CancellationToken cancellationToken)
    {
        var text = new StringBuilder("#pragma once\n\nnamespace libe::shaders\n{\n");
        text.Append("    alignas(4) constexpr unsigned char k").Append(name).Append("[] =\n    {\n");
        foreach (var row in bytes.Chunk(16))
        {
            text.Append("        ").AppendJoin(", ", row.Select(value => "0x" + value.ToString("X2"))).Append(",\n");
        }

        text.Append("    };\n}\n");
        var temporary = header + ".tmp";
        await File.WriteAllTextAsync(temporary, text.ToString(), cancellationToken);
        File.Move(temporary, header, overwrite: true);
    }

    internal static string? FindShaderTool(string variable, string name)
    {
        var configured = Environment.GetEnvironmentVariable(variable);
        var candidates = new List<string>();
        if (!string.IsNullOrWhiteSpace(configured))
        {
            candidates.Add(configured);
        }
        else
        {
            candidates.AddRange((Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator)
                .Where(directory => !string.IsNullOrWhiteSpace(directory)).Select(directory => Path.Combine(directory, name)));
            if (OperatingSystem.IsMacOS() && Environment.GetEnvironmentVariable("VULKAN_SDK") is { Length: > 0 } sdkRoot)
            {
                candidates.Add(Path.Combine(sdkRoot, "bin", name));
                candidates.Add(Path.Combine(sdkRoot, "macOS", "bin", name));
            }
            if (OperatingSystem.IsWindows() && name == "dxc.exe")
            {
                var sdk = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Windows Kits", "10", "bin");
                if (Directory.Exists(sdk))
                {
                    candidates.AddRange(Directory.EnumerateDirectories(sdk).OrderDescending(StringComparer.Ordinal)
                        .Select(directory => Path.Combine(directory, "x64", name)));
                }
            }
        }

        return candidates.Where(File.Exists).Select(Path.GetFullPath).FirstOrDefault();
    }

    private static string FindDxc() =>
        FindShaderTool("LIBE_DXC", OperatingSystem.IsWindows() ? "dxc.exe" : "dxc")
        ?? throw new InvalidOperationException("DXC was not found. Install DXC or set LIBE_DXC to its executable path.");
}
