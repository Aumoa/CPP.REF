using System.Text.Json;
using System.Runtime.InteropServices;
using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Generation;

internal static class VisualStudioCodeGenerator
{
    public static async Task<string> GenerateAsync(EvaluatedProject project, BuildConfiguration configurationName,
        string compiler, CancellationToken cancellationToken)
    {
        ManagedProjectGenerator.Generate(project);
        var installation = await Installation.DiscoverAsync(project.Platform, compiler, cancellationToken, project.Target.OutputKind);
        var configuration = project.Configurations.Single(value => value.Name == configurationName);
        var modules = configuration.Modules.Values.OrderBy(module => module.Id, StringComparer.Ordinal).ToArray();
        var generated = await NativeCompilation.GenerateReflectionAsync(project, configurationName, modules, cancellationToken);
        var partition = Path.Combine(project.Target.Name, project.Platform, project.Architecture, configurationName.ToString());
        var objectRoot = Path.Combine(project.Root, "Artifacts", "Obj", partition);
        var compilation = NativeCompilation.Create(project, configuration, modules, installation, objectRoot, generated);
        await NativeCompilation.WriteDatabaseAsync(project, configurationName, compilation, cancellationToken);

        string Portable(string path) => path.Replace('\\', '/');
        var database = Portable(NativeCompilation.DatabaseDirectory(project, configurationName));
        var tool = Portable(Path.Combine(project.EngineRoot ?? project.Root, "Source", "Tools", "BuildTool", "BuildTool.csproj"));
        var toolArguments = File.Exists(tool)
            ? new[] { "run", "--project", tool, "--no-launch-profile", "--" }
            : [Portable(typeof(VisualStudioCodeGenerator).Assembly.Location)];
        string[] Arguments(string operation) =>
        [
            ..toolArguments, operation,
            "--project", project.ManifestPath, "--target", project.Target.Name, "--platform", project.Platform,
            ..project.EngineManifestPath is { } engine ? ["--engine", engine] : Array.Empty<string>(),
            "--architecture", project.Architecture, "--configuration", configurationName.ToString(),
            "--compiler", compiler,
        ];
        // Preserve the SDK host used to bootstrap generation, including user-local installs.
        var sdkHost = Path.GetFullPath(Path.Combine(RuntimeEnvironment.GetRuntimeDirectory(),
            "..", "..", "..", OperatingSystem.IsWindows() ? "dotnet.exe" : "dotnet"));
        var dotnet = File.Exists(sdkHost) ? sdkHost : "dotnet";
        var label = $"{project.Target.Name} {project.Platform} {configurationName}";
        var tasks = new List<object>();
        foreach (var operation in new[]
        {
            "build", "rebuild", "clean", "generate"
        })
        {
            var arguments = operation == "generate"
                ? Arguments(operation).Concat(new[]
                {
                    "--ide", "vscode"
                }).ToArray()
                : Arguments(operation);
            tasks.Add(new
            {
                label = $"{operation} {label}",
                type = "process",
                command = dotnet,
                args = arguments,
                options = new
                {
                    cwd = project.Root,
                },
                problemMatcher = new[]
                {
                    project.Platform == "Windows" ? "$msCompile" : "$gcc"
                },
                group = new
                {
                    kind = "build",
                    isDefault = operation == "build",
                },
            });
        }

        var launches = new List<object>();
        if (project.Platform != "Android" && project.Target.OutputKind != TargetOutputKind.StaticLibrary)
        {
            var executable = Path.Combine(project.Root, "Artifacts", "Bin", partition,
                project.Target.EntryModule, installation.BinaryName(project.Target.EntryModule, true));
            launches.Add(new
            {
                name = $"Debug {label}",
                type = project.Platform == "Windows" ? "cppvsdbg" : "lldb",
                request = "launch",
                program = Portable(executable),
                cwd = project.Root,
                args = project.OpensGameProject ? ["--project", project.ManifestPath] : Array.Empty<string>(),
                preLaunchTask = $"build {label}",
            });
        }

        var extensions = new List<string>
        {
            "llvm-vs-code-extensions.vscode-clangd",
            "ms-dotnettools.csharp",
        };
        if (project.Platform != "Android")
        {
            extensions.Add(project.Platform == "Windows" ? "ms-vscode.cpptools" : "vadimcn.vscode-lldb");
        }
        var clangdArguments = new List<string>
        {
            "--compile-commands-dir=" + database,
            "--background-index",
        };
        if (project.Platform != "Windows")
        {
            clangdArguments.Add("--query-driver=" + installation.Compiler);
        }

        var workspace = new Dictionary<string, object>
        {
            ["folders"] = new[]
            {
                new
                {
                    name = project.Manifest.Name,
                    path = ".",
                },
            },
            ["settings"] = new Dictionary<string, object>
            {
                ["clangd.arguments"] = clangdArguments,
                ["C_Cpp.intelliSenseEngine"] = "disabled",
                ["files.exclude"] = new Dictionary<string, bool>
                {
                    ["**/Artifacts"] = true,
                    ["**/.vs"] = true,
                    ["**/bin"] = true,
                    ["**/obj"] = true,
                },
                ["files.watcherExclude"] = new Dictionary<string, bool>
                {
                    ["**/Artifacts/**"] = true,
                },
            },
            ["extensions"] = new
            {
                recommendations = extensions,
            },
            ["tasks"] = new
            {
                version = "2.0.0",
                tasks,
            },
            ["launch"] = new
            {
                version = "0.2.0",
                configurations = launches,
            },
        };
        var path = Path.Combine(project.Root, project.Manifest.Name + ".code-workspace");
        var content = JsonSerializer.Serialize(workspace, new JsonSerializerOptions
        {
            WriteIndented = true,
        }) + "\n";
        if (!File.Exists(path) || await File.ReadAllTextAsync(path, cancellationToken) != content)
        {
            await File.WriteAllTextAsync(path, content, cancellationToken);
        }

        return path;
    }
}
