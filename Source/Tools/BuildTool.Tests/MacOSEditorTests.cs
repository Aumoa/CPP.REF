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
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        fixture.Targets["Targets/Test.Target.json"]["entryModule"] = "libe.EditorEngine";
        fixture.Targets["Targets/Test.Target.json"]["scriptEntryPoint"] = "libe.EditorStartup";
        var repository = FindRepository();
        var source = Path.Combine(repository, "Source", "Editor", "EditorEngine");
        var destination = Path.Combine(fixture.Root, "Source", "Editor", "EditorEngine");
        foreach (var file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
        {
            var copy = Path.Combine(destination, Path.GetRelativePath(source, file));
            Directory.CreateDirectory(Path.GetDirectoryName(copy)!);
            File.Copy(file, copy);
        }

        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Engine", "Tests", "MacOSEditorSmoke.mm"),
            Path.Combine(destination, "Private", "Main.mm"));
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
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(),
            "libe.EditorEngine", "libe.EditorEngine");
        var captures = Path.Combine(AppContext.BaseDirectory, "MacOSEditorCaptures", configuration.ToString());
        var gameManifest = Path.Combine(fixture.Root, "Chess.libeproj");
        await File.WriteAllTextAsync(gameManifest, """
            { "schemaVersion": 3, "name": "Chess", "owner": "Game" }
            """, timeout.Token);
        var result = await new NativeCommand(binary, [captures, "--project", gameManifest], Path.GetTempPath(), new Dictionary<string, string>
        {
            ["MTL_DEBUG_LAYER"] = "1",
        }).RunAsync(timeout.Token);
        output.WriteLine(result);
        Assert.Contains("MACOS_EDITOR_PASS", result);
        Assert.Equal(13, result.Split("EDITOR_PIXELS_PASS:", StringSplitOptions.None).Length - 1);
        Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
        Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);
        var handles = new Dictionary<string, (int Left, int Right)>();
        foreach (var name in new[]
        {
            "initial", "resized-small", "resized-large", "restored", "left-splitter-dragged", "right-splitter-dragged",
            "actor-selected", "actor-position-preview", "actor-position-canceled",
            "actor-rotation-preview", "actor-scale-preview",
            "camera-managed-drawer-preview", "camera-managed-drawer-canceled",
        })
        {
            var bytes = await File.ReadAllBytesAsync(Path.Combine(captures, name + ".rgb"), timeout.Token);
            var width = BinaryPrimitives.ReadInt32LittleEndian(bytes);
            var height = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(4));
            Assert.Equal(8 + checked(width * height * 3), bytes.Length);
            var frame = new EditorSmokeTest.WindowCapture(width, height, bytes[8..]);
            if (name == "initial")
            {
                Assert.True(frame.HasDefaultPaneWidths(), "The default Outliner and Properties widths did not match.");
            }
            (int Row, int Column)? editing = name switch
            {
                "actor-position-preview" => (0, 0),
                "actor-rotation-preview" => (1, 2),
                "actor-scale-preview" => (2, 0),
                "camera-managed-drawer-preview" => (1, 0),
                _ => null,
            };
            var cameraSelected = name.StartsWith("camera-", StringComparison.Ordinal);
            Assert.True(frame.HasExpectedFrame(triangleX: editing == (0, 0) ? 0.4 : 0.1,
                    rotationDegrees: editing is (1, 2) or (2, 0) ? 25 : 0, scaleX: editing == (2, 0) ? 0.45 : 0.8,
                    cameraX: editing == (1, 0) ? -0.1 : 0.2),
                $"Editor layout, scene and FPS pixels did not match in {name} ({width}x{height}).");
            if (name.StartsWith("actor-", StringComparison.Ordinal) || cameraSelected)
            {
                Assert.True(frame.HasActorProperties(editing, cameraSelected), $"Actor properties did not match in {name}.");
            }
            Assert.True(frame.TryGetSplitters(out var splitters));
            handles.Add(name, splitters);
        }

        var restored = handles["restored"];
        var leftDragged = handles["left-splitter-dragged"];
        var rightDragged = handles["right-splitter-dragged"];
        Assert.InRange(leftDragged.Left - restored.Left, 47, 49);
        Assert.Equal(leftDragged.Left, rightDragged.Left);
        Assert.InRange(leftDragged.Right - rightDragged.Right, 31, 33);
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
