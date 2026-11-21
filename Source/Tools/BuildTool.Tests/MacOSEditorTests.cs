using System.Buffers.Binary;
using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class MacOSEditorTests(ITestOutputHelper output)
{
    [MacOSTheory(requireGui: true, requirePixels: true)]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    [Trait("Category", "Graphics")]
    public async Task ProductionLaunchRendersEditorAndCloses(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Launch\", \"libe.MacOSPlatform\"],", "Editor");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        var repository = FindRepository();
        var destination = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private");
        File.Delete(Path.Combine(destination, "Entry.cpp"));
        File.Copy(Path.Combine(repository, "Source", "Editor", "EditorEngine", "Private", "EditorApplication.cpp"),
            Path.Combine(destination, "EditorApplication.cpp"));
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Engine", "Tests", "MacOSEditorSmoke.mm"),
            Path.Combine(destination, "Main.mm"));
        // Replace only the entry point to drive native window operations from the owning UI thread.
        // LaunchApplication and every Engine/renderer/backend source remain production inputs.
        var launchRule = Path.Combine(fixture.Root, "Source", "Runtime", "Launch", "Launch.Module.cs");
        var rule = await File.ReadAllTextAsync(launchRule);
        var begin = rule.IndexOf("        SourceDirectories =", StringComparison.Ordinal);
        var end = rule.IndexOf("        PrivateDefinitions =", begin, StringComparison.Ordinal);
        Assert.True(begin >= 0 && end > begin);
        await File.WriteAllTextAsync(launchRule, rule[..begin] + "        SourceDirectories = [\"Private\"],\n" + rule[end..]);
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", "MacOS", "arm64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(4));
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 4, timeout.Token);
        var current = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 4, timeout.Token);
        Assert.Equal(0, current.Compiled);
        Assert.Equal(0, current.Linked);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(), "test.Entry", "test.Entry");
        var captures = Path.Combine(AppContext.BaseDirectory, "MacOSEditorCaptures", configuration.ToString());
        var result = await new NativeCommand(binary, [captures], Path.GetTempPath(), new Dictionary<string, string>
        {
            ["MTL_DEBUG_LAYER"] = "1",
        }).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.Contains("MACOS_EDITOR_PASS", result);
        Assert.Equal(4, result.Split("EDITOR_PIXELS_PASS:", StringSplitOptions.None).Length - 1);
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
        Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);
        foreach (var name in new[]
        {
            "initial", "resized-small", "resized-large", "restored",
        })
        {
            var bytes = await File.ReadAllBytesAsync(Path.Combine(captures, name + ".rgb"), timeout.Token);
            var width = BinaryPrimitives.ReadInt32LittleEndian(bytes);
            var height = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(4));
            Assert.Equal(8 + checked(width * height * 3), bytes.Length);
            var frame = new EditorSmokeTest.WindowCapture(width, height, bytes[8..]);
            Assert.True(frame.HasExpectedFrame(), $"Editor scene/Slate/glyph pixels did not match in {name} ({width}x{height}).");
        }
    }

    private static string FindRepository()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        while (directory is not null && !File.Exists(Path.Combine(directory.FullName, "libe.project.json")))
        {
            directory = directory.Parent;
        }
        return directory?.FullName ?? throw new InvalidOperationException("Cannot find engine sources.");
    }
}
