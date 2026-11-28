using System.Text.Json.Nodes;
using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class VisualStudioCodeTests
{
    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task WorkspaceCommandsBuildTheSelectedGraphAndMatchTheDatabase(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        var leafRule = fixture.Module("Leaf", "PublicDefinitions = [\"EXPORTED_VALUE=7\"],");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Leaf\"],");
        fixture.Module("Unused");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"),
            "int main()\n{\n    return EXPORTED_VALUE == 7 ? 0 : 1;\n}\n");
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(leafRule)!, "Private", "Value.c"),
            "int ReadValue(void)\n{\n    return 7;\n}\n");
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture,
            "--ide", "vscode", "--configuration", configuration.ToString())).AssertSuccess();

        var workspacePath = Path.Combine(fixture.Root, "TestEngine.code-workspace");
        var workspaceContent = File.ReadAllText(workspacePath);
        var workspace = JsonNode.Parse(workspaceContent)!;
        Assert.Equal(".", workspace["folders"]![0]!["path"]!.GetValue<string>());
        var databaseDirectory = Path.Combine(fixture.Root, "Artifacts", "Projects", "Test", platform, architecture, configuration.ToString());
        var databasePath = Path.Combine(databaseDirectory, "compile_commands.json");
        var before = File.ReadAllText(databasePath);
        var commands = JsonNode.Parse(before)!.AsArray();
        Assert.Equal(3, commands.Count);
        Assert.DoesNotContain("Unused.cpp", before);
        Assert.Contains("EXPORTED_VALUE=7", before);
        var compileArguments = commands.SelectMany(command => command!["arguments"]!.AsArray())
            .Select(value => value!.GetValue<string>()).ToArray();
        Assert.Contains(platform == "Windows" ? "/std:c17" : "-std=c17", compileArguments);
        Assert.Contains(compileArguments, argument => platform == "Windows"
            ? argument.StartsWith("/std:c++23", StringComparison.Ordinal)
            : argument == "-std=c++23");
        Assert.False(Directory.Exists(Path.Combine(fixture.Root, "Artifacts", "Bin")));

        var launch = Assert.Single(workspace["launch"]!["configurations"]!.AsArray())!;
        var tasks = workspace["tasks"]!["tasks"]!.AsArray();
        Assert.Equal(4, tasks.Count);
        var buildTask = tasks.Single(task => task!["label"]!.GetValue<string>() == launch["preLaunchTask"]!.GetValue<string>())!;
        Assert.Equal("process", buildTask["type"]!.GetValue<string>());
        var arguments = buildTask["args"]!.AsArray().Select(value => value!.GetValue<string>()).ToArray();
        Assert.Contains(Path.Combine(fixture.Root, "libe.project.json"), arguments);
        Assert.Contains(configuration.ToString(), arguments);
        Assert.DoesNotContain("--module", arguments);
        Assert.Equal(platform == "Windows" ? "cppvsdbg" : "lldb", launch["type"]!.GetValue<string>());

        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, architecture);
        var result = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, default, TextWriter.Null);
        Assert.Equal(3, result.Compiled);
        Assert.True(File.Exists(launch["program"]!.GetValue<string>()));
        Assert.Equal(before, File.ReadAllText(databasePath));
        var current = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, default, TextWriter.Null);
        Assert.Equal(new BuildResult(0, 0, 0), current);
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", "test.Leaf", 2, default, TextWriter.Null);
        Assert.Equal(before, File.ReadAllText(databasePath));

        var timestamp = File.GetLastWriteTimeUtc(workspacePath);
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture,
            "--ide", "vscode", "--configuration", configuration.ToString())).AssertSuccess();
        Assert.Equal(workspaceContent, File.ReadAllText(workspacePath));
        Assert.Equal(timestamp, File.GetLastWriteTimeUtc(workspacePath));
    }

    [Fact]
    public async Task StaticTargetsHaveNoLaunchAndInvalidOptionsFail()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        (await fixture.GenerateAsync("Test", "--ide", "unknown")).AssertFailure("Invalid generate options");
        (await fixture.GenerateAsync("Test", "--ide", "plan", "--configuration", "Release")).AssertFailure("Invalid generate options");
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture,
            "--ide", "vscode")).AssertSuccess();
        var workspace = JsonNode.Parse(File.ReadAllText(Path.Combine(fixture.Root, "TestEngine.code-workspace")))!;
        Assert.Empty(workspace["launch"]!["configurations"]!.AsArray());
    }
}
