using System.Text.Json;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal static class MetalShaderCompiler
{
    public static async Task<ShaderAction[]> PlanAsync(EvaluatedProject project, EvaluatedModule[] modules,
        BuildConfiguration configuration, string objectRoot, CancellationToken cancellationToken)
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
        var pending = new List<ShaderAction>();
        foreach (var module in modules)
        {
            foreach (var shader in module.Definition.Shaders)
            {
                var directory = Path.Combine(objectRoot, module.Id, "Shaders");
                Directory.CreateDirectory(directory);
                var source = Path.GetFullPath(shader.Source, module.Directory);
                var air = Path.Combine(directory, shader.Name + ".air");
                var binary = Path.Combine(directory, shader.Name + ".metallib");
                var header = Path.Combine(directory, shader.Name + ".h");
                var dependencies = binary + ".d";
                string Relative(string path) => Path.GetRelativePath(project.Root, path).Replace('\\', '/');
                var command = new NativeCommand(compiler,
                [
                    "-std=metal3.0", "-isysroot", sdk, "-Werror", "-c", Relative(source), "-o", Relative(air),
                    "-MD", "-MF", Relative(dependencies), "-MT", "dependency_target",
                    .. configuration == BuildConfiguration.Debug ? new[] { "-O0", "-gline-tables-only" } : ["-O3"],
                ], project.Root, environment);
                var libraryCommand = new NativeCommand(linker, [Relative(air), "-o", Relative(binary)], project.Root, environment);
                var search = ActionCache.SearchIdentity([Path.GetDirectoryName(source)!], cancellationToken);
                var signature = ActionCache.Signature(command, identity,
                    search + "metal-embedded-header-v1:" + shader.Name + JsonSerializer.Serialize(libraryCommand));
                var state = binary + ".state.json";
                if (!await ActionCache.IsCurrentAsync(state, signature, [source], [binary, header], cancellationToken))
                {
                    pending.Add(new(module.Id, source, binary, header, dependencies, state, signature, command, libraryCommand));
                }
            }
        }

        return pending.ToArray();
    }
}
