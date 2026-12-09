using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal static class MetalShaderCompiler
{
    public static async Task<ShaderAction[]> PlanAsync(EvaluatedProject project, ShaderCompiler.SourceDefinition[] sources,
        string toonRenderingDefinition, CancellationToken cancellationToken)
    {
        var environment = new Dictionary<string, string>();
        async Task<string> Xcrun(params string[] arguments) =>
            (await new NativeCommand("/usr/bin/xcrun", arguments, project.Root, environment).RunAsync(cancellationToken)).Trim();

        var compiler = await Xcrun("--sdk", "macosx", "--find", "metal");
        var linker = await Xcrun("--sdk", "macosx", "--find", "metallib");
        var sdk = await Xcrun("--sdk", "macosx", "--show-sdk-path");
        environment["SDKROOT"] = sdk;
        // Execute the driver too: Xcode may expose a shim even when the optional toolchain is absent.
        var version = await new NativeCommand(compiler, ["--version"], project.Root, environment).RunAsync(cancellationToken);
        var identity = ActionCache.Hash(version + sdk + JsonSerializer.Serialize(
            await ActionCache.SnapshotAsync([compiler, linker], cancellationToken)));
        (string Tool, string Identity) dxc = default;
        string? spirvCross = null;
        string? spirvCrossIdentity = null;
        if (sources.Any(source => source.Shader.Profile != "metal-library"))
        {
            dxc = await ShaderCompiler.DiscoverDxcAsync(cancellationToken);
            spirvCross = ShaderCompiler.FindShaderTool("LIBE_SPIRV_CROSS", "spirv-cross")
                ?? throw new InvalidOperationException("SPIRV-Cross was not found. Install it or set LIBE_SPIRV_CROSS to its executable path.");
            spirvCrossIdentity = ActionCache.Hash(JsonSerializer.Serialize(
                await ActionCache.SnapshotAsync([spirvCross], cancellationToken)));
        }

        string Relative(string path) => Path.GetRelativePath(project.Root, path).Replace('\\', '/');
        var pending = new List<ShaderAction>();
        foreach (var (module, shader, directory, asset, includePaths) in sources)
        {
            Directory.CreateDirectory(directory);
            var source = Path.GetFullPath(shader.Source, module.Directory);
            var usesDxc = shader.Profile != "metal-library";
            var air = Path.Combine(directory, shader.Name + ".air");
            var binary = Path.Combine(directory, shader.Name + ".metallib");
            var header = asset is null ? Path.Combine(directory, shader.Name + ".generated.h") : null;
            var dependencies = binary + ".d";
            var metalSource = usesDxc ? Path.Combine(directory, shader.Name + ".metal") : source;
            var configuration = asset?.Configuration ?? module.Configuration;
            var isDebug = configuration == BuildConfiguration.Debug;
            // Unoptimized translated ray shaders can fault or return inconsistent pixels on Metal.
            var optimization = isDebug && !shader.OptimizeInDebug && shader.Profile is not ("ps_6_5" or "cs_6_5")
                ? "-O0" : "-O3";
            var metalCommand = new NativeCommand(compiler,
            [
                "-std=metal3.0", "-isysroot", sdk, "-Werror", "-c", Relative(metalSource), "-o", Relative(air),
                // SPIRV-Cross can leave unused temporaries after lowering control flow.
                .. usesDxc ? new[] { "-Wno-unused-variable" } : ["-MD", "-MF", Relative(dependencies), "-MT", "dependency_target"],
                optimization,
                .. isDebug ? new[] { "-gline-tables-only" } : [],
            ], project.Root, environment);
            var libraryCommand = new NativeCommand(linker, [Relative(air), "-o", Relative(binary)], project.Root, environment);
            var command = metalCommand;
            NativeCommand[] followups = [libraryCommand];
            var toolIdentity = identity;
            var search = usesDxc
                ? ShaderCompiler.SearchIdentity(asset?.SourcePath ?? source, includePaths, cancellationToken)
                : ActionCache.SearchIdentity([Path.GetDirectoryName(source)!], cancellationToken);
            if (usesDxc)
            {
                var spirv = Path.Combine(directory, shader.Name + ".spv");
                command = ShaderCompiler.CreateDxcCommand(project, shader, configuration, dxc.Tool!, source, spirv,
                    includePaths, toonRenderingDefinition);
                followups =
                [
                    new(spirvCross!,
                    [
                        Relative(spirv), "--msl", "--msl-version", "30000", "--msl-decoration-binding",
                        "--output", Relative(metalSource),
                    ], project.Root, environment),
                    metalCommand,
                    libraryCommand,
                ];
                toolIdentity += dxc.Identity + spirvCrossIdentity;
            }

            var signature = ActionCache.Signature(command, toolIdentity,
                search + (asset is null ? "metal-embedded-header-v2:" + shader.Name : "metal-surface-shader-v3:" + asset.RayId + ":" + asset.Output) +
                JsonSerializer.Serialize(followups));
            var action = new ShaderAction(module.Id, source, shader.EntryPoint, binary, header, dependencies,
                binary + ".state.json", signature, command, usesDxc, followups, asset);
            if (!await ActionCache.IsCurrentAsync(action.StatePath, signature, action.Inputs, action.Outputs, cancellationToken))
            {
                pending.Add(action);
            }
        }

        return pending.ToArray();
    }
}
