using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json.Nodes;
using System.Xml.Linq;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

internal sealed record CommandResult(int ExitCode, string Output)
{
    public void AssertSuccess()
    {
        Assert.True(ExitCode == 0, Output);
    }

    public void AssertFailure(string message)
    {
        Assert.True(ExitCode != 0, Output);
        Assert.Contains(message, Output, StringComparison.OrdinalIgnoreCase);
    }
}

internal sealed class GenerationFixture : IDisposable
{
    public static readonly XNamespace Ns = "http://schemas.microsoft.com/developer/msbuild/2003";

    private readonly string testRoot;
    private readonly string repositoryRoot;

    public string Root
    {
        get;
    }

    public bool HideDotnetFromPath
    {
        get;
        init;
    }

    public string SolutionPath => Path.Combine(Root, "TestEngine.slnx");
    public string ManifestPath => Path.Combine(Root, "TestEngine.libeproj");

    public JsonObject Manifest
    {
        get;
    } = new()
    {
        ["schemaVersion"] = 3,
        ["name"] = "TestEngine",
        ["owner"] = "Engine",
    };

    public Dictionary<string, JsonObject> Targets
    {
        get;
    } = new(StringComparer.Ordinal)
    {
        ["Targets/Test.Target.json"] = Target("Test", "test.Entry"),
    };

    public GenerationFixture(bool shortPath = false)
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null && !File.Exists(Path.Combine(directory.FullName, "Source", "Tools", "BuildTool", "BuildTool.csproj")))
        {
            directory = directory.Parent;
        }

        repositoryRoot = directory?.FullName
            ?? throw new InvalidOperationException("Cannot locate the repository from the test output directory.");
        testRoot = Path.Combine(repositoryRoot, "Artifacts", "Tests", "BuildTool");
        var prefix = shortPath ? "" : "project with spaces 한글 ";
        Root = Path.Combine(testRoot, prefix + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Root);
    }

    public static JsonObject Target(string name, string entryModule) => new()
    {
        ["schemaVersion"] = 1,
        ["name"] = name,
        ["outputKind"] = "StaticLibrary",
        ["entryModule"] = entryModule,
    };

    public string Module(string name, string settings = "", string role = "Runtime", string ruleSetup = "")
    {
        var directory = Path.Combine(Root, "Source", "Runtime", name);
        Directory.CreateDirectory(Path.Combine(directory, "Public"));
        Directory.CreateDirectory(Path.Combine(directory, "Private"));
        File.WriteAllText(Path.Combine(directory, "Public", name + ".h"), "#pragma once\n");
        File.WriteAllText(Path.Combine(directory, "Private", name + ".cpp"), $"#include \"{name}.h\"\n");
        var rule = Path.Combine(directory, name + ".Module.cs");
        var constructor = string.IsNullOrWhiteSpace(ruleSetup) ? "" : $$"""
            public {{name}}()
            {
                {{ruleSetup}}
            }

            """;
        File.WriteAllText(rule, $$"""
            using BuildTool.Rules;

            namespace TestRules;

            public sealed class {{name}} : ModuleRules
            {
                {{constructor}}
                public override ModuleDefinition Evaluate(BuildContext context) => new()
                {
                    Id = "test.{{name}}",
                    PublicIncludePaths = ["Public"],
                    PrivateIncludePaths = ["Private"],
                    TestPaths = ["Tests"],
                    Role = ModuleRole.{{role}},
                    {{settings}}
                };
            }
            """);

        return rule;
    }

    public void CopyEngineRuntime()
    {
        var assets = Path.Combine(repositoryRoot, "Assets");
        foreach (var file in Directory.EnumerateFiles(assets, "*", SearchOption.AllDirectories))
        {
            var destinationPath = Path.Combine(Root, "Assets", Path.GetRelativePath(assets, file));
            Directory.CreateDirectory(Path.GetDirectoryName(destinationPath)!);
            File.Copy(file, destinationPath, overwrite: true);
        }

        var thirdParty = Path.Combine(repositoryRoot, "ThirdParty");
        foreach (var file in Directory.EnumerateFiles(thirdParty, "*", SearchOption.AllDirectories))
        {
            var path = Path.Combine(Root, "ThirdParty", Path.GetRelativePath(thirdParty, file));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.Copy(file, path);
        }

        CopyEngineSource("Runtime");
    }

    public string CopyEngineEditor(string module) => CopyEngineSource(Path.Combine("Editor", module));

    private string CopyEngineSource(string relativePath)
    {
        var source = Path.Combine(repositoryRoot, "Source", relativePath);
        var destination = Path.Combine(Root, "Source", relativePath);
        foreach (var file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
        {
            var path = Path.Combine(destination, Path.GetRelativePath(source, file));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.Copy(file, path);
        }

        return destination;
    }

    public string ProjectPath(string module, string target = "Test") =>
        Path.Combine(Root, "Artifacts", "Projects", target, "test." + module, "test." + module + ".vcxproj");

    public XDocument Project(string module, string target = "Test") => XDocument.Load(ProjectPath(module, target));

    public XDocument Filters(string module) => XDocument.Load(ProjectPath(module) + ".filters");

    public static IEnumerable<XElement> Items(XDocument project, string kind) =>
        project.Root!.Elements(Ns + "ItemGroup").Elements(Ns + kind);

    public static string[] DefinitionPaths(XDocument project) => Items(project, "None")
        .Select(item => (string)item.Attribute("Include")!)
        .ToArray();

    public string WriteDefinitions()
    {
        foreach (var (relative, definition) in Targets)
        {
            var path = Path.Combine(Root, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, definition.ToJsonString());
        }

        File.WriteAllText(ManifestPath, Manifest.ToJsonString());
        return ManifestPath;
    }

    public async Task<CommandResult> GenerateAsync(string target = "Test", params string[] arguments)
    {
        var manifestPath = WriteDefinitions();
        var platformOption = Array.IndexOf(arguments, "--platform");
        var platform = platformOption < 0 ? "Windows" : arguments.ElementAtOrDefault(platformOption + 1);
        string[] command =
        [
            "generate", "--project", manifestPath, "--target", target,
            .. platformOption < 0 ? ["--platform", "Windows"] : Array.Empty<string>(),
            .. arguments.Contains("--architecture") ? Array.Empty<string>()
                : ["--architecture", platform == "MacOS" ? "arm64" : "x64"],
            .. arguments,
        ];
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));

        if (!HideDotnetFromPath)
        {
            using var log = new StringWriter();
            var exitCode = await Program.RunAsync(command, log, log, timeout.Token);
            if (exitCode == 130)
            {
                throw new TimeoutException($"BuildTool exceeded 30 seconds.\n{log}");
            }

            return new(exitCode, log.ToString());
        }

        // Launch the host by absolute path, but leave no dotnet/SDK command for BuildTool to execute.
        var testAssembly = typeof(GenerationFixture).Assembly.Location;
        var host = Path.GetFullPath(Path.Combine(RuntimeEnvironment.GetRuntimeDirectory(),
            "..", "..", "..", OperatingSystem.IsWindows() ? "dotnet.exe" : "dotnet"));
        var start = new ProcessStartInfo(host)
        {
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            // Definitions must resolve their paths independently of the process working directory.
            WorkingDirectory = Path.GetDirectoryName(repositoryRoot)!,
        };

        start.Environment["PATH"] = string.Empty;

        foreach (var argument in new[]
        {
            "exec",
            "--runtimeconfig", Path.ChangeExtension(testAssembly, ".runtimeconfig.json"),
            "--depsfile", Path.ChangeExtension(testAssembly, ".deps.json"),
            typeof(ModuleRules).Assembly.Location,
        }.Concat(command))
        {
            start.ArgumentList.Add(argument);
        }

        using var process = Process.Start(start)
            ?? throw new InvalidOperationException("Cannot start BuildTool.");
        var output = process.StandardOutput.ReadToEndAsync();
        var error = process.StandardError.ReadToEndAsync();

        try
        {
            await process.WaitForExitAsync(timeout.Token);
        }
        catch (OperationCanceledException)
        {
            process.Kill(entireProcessTree: true);
            await process.WaitForExitAsync();
            throw new TimeoutException($"BuildTool exceeded 30 seconds.\n{await output}\n{await error}");
        }

        return new(process.ExitCode, await output + await error);
    }

    public void Dispose()
    {
        var relative = Path.GetRelativePath(testRoot, Root);
        if (Path.IsPathRooted(relative) || relative == "." || relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar))
        {
            throw new InvalidOperationException("Fixture escaped the test directory.");
        }

        Directory.Delete(Root, recursive: true);
    }
}
