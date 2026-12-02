using BuildTool.Execution;
using BuildTool.ProjectModel;
using Xunit;

namespace BuildTool.Tests;

public sealed class GameContentTests
{
    [Fact]
    public async Task RebuildKeepsSceneOrderAndRepackagesOnlyReferencedAssets()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "Windows", "x64");
        var objects = Path.Combine(fixture.Root, "Artifacts", "Obj");
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin");
        var executableDirectory = Path.Combine(binary, "test.Entry");
        var executable = Path.Combine(executableDirectory, "game");
        var output = Path.Combine(executableDirectory, "GameContent");
        var package = Path.Combine(fixture.Root, "Artifacts", "Packages", "Test");
        var settings = Path.Combine(fixture.Root, "ProjectSettings", "BuildSettings.yaml");
        Directory.CreateDirectory(Path.GetDirectoryName(settings)!);
        const string first = "cfa329d4-2430-4e29-99a4-35d7c528c1b6";
        const string second = "f7b211aa-0098-4e69-93b8-edb8ec7432c4";
        const string mesh = "bbcb27b6-f798-48f0-a542-e16e164cca64";
        const string material = "285194fa-79c2-4ab3-a9c8-d73ed403b4fe";
        const string shader = "aca294eb-7ca3-4218-872a-ed1cc7b2880a";

        async Task WriteAssetAsync(string name, string guid, string type, string contents = "")
        {
            var asset = Path.Combine(fixture.Root, "Assets", name + ".libeasset");
            Directory.CreateDirectory(Path.GetDirectoryName(asset)!);
            await File.WriteAllTextAsync(asset, contents);
            await File.WriteAllTextAsync(asset + ".meta", $"version: 1\nguid: {guid}\ntype: {type}\n");
        }

        async Task StageAsync(string? runtimeAsset = null)
        {
            var content = new GameContent(output);
            var deployments = new List<FileDeployment>();
            await content.PrepareAsync(project, objects, deployments, CancellationToken.None);
            if (runtimeAsset is not null)
            {
                Assert.True(content.IncludeRuntimeAsset(Path.Combine(fixture.Root, "Assets", runtimeAsset)));
            }
            foreach (var deployment in deployments)
            {
                await deployment.ExecuteAsync(CancellationToken.None);
            }
            content.RemoveObsoleteAssets();
            var files = content.PackageFiles(executableDirectory, CancellationToken.None).Append(executable);
            await GamePackage.WriteAsync(binary, package, files, CancellationToken.None);
        }

        var shaders = Path.Combine(executableDirectory, "Shaders");
        Directory.CreateDirectory(shaders);
        await File.WriteAllTextAsync(executable, "native");
        await File.WriteAllTextAsync(executable + ".pdb", "debug");
        await File.WriteAllTextAsync(Path.Combine(shaders, shader + ".bin"), "compiled");
        await WriteAssetAsync("First", first, "Scene", "version: 1\nactors: []\n");
        await WriteAssetAsync("Second", second, "Scene", $$"""
            version: 1
            actors:
              - components:
                  - type: StaticMesh
                    settings: {mesh: {{mesh}}, material: {{material}}}
            """);
        await WriteAssetAsync("Mesh", mesh, "StaticMesh");
        await WriteAssetAsync("Material", material, "Material", $"version: 1\nshader: {shader}\n");
        await WriteAssetAsync("Shader", shader, "Shader");
        await File.WriteAllTextAsync(settings, $"version: 1\nscenes:\n  - {second}\n  - {first}\n");
        await StageAsync();

        var index = Path.Combine(output, "Scenes.txt");
        var staged = Path.Combine(output, "Assets", "Game");
        Assert.Equal(new[] { second, first }, await File.ReadAllLinesAsync(index));
        Assert.True(File.Exists(Path.Combine(staged, "Second.libeasset.meta")));
        var player = Path.Combine(package, "test.Entry");
        var packagedAssets = Path.Combine(player, "GameContent", "Assets", "Game");
        Assert.Equal("native", await File.ReadAllTextAsync(Path.Combine(player, "game")));
        Assert.False(File.Exists(Path.Combine(player, "game.pdb")));
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Material.libeasset")));
        Assert.Equal("LBA1", System.Text.Encoding.ASCII.GetString(
            (await File.ReadAllBytesAsync(Path.Combine(packagedAssets, "Material.libeasset"))).AsSpan(0, 4)));
        Assert.Equal("LBA1", System.Text.Encoding.ASCII.GetString(
            (await File.ReadAllBytesAsync(Path.Combine(packagedAssets, "First.libeasset"))).AsSpan(0, 4)));
        Assert.StartsWith("version:", await File.ReadAllTextAsync(Path.Combine(staged, "First.libeasset")));
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Shader.libeasset.meta")));
        Assert.True(File.Exists(Path.Combine(player, "Shaders", shader + ".bin")));

        var selected = Path.Combine(fixture.Root, "Chosen output");
        Directory.CreateDirectory(selected);
        var existing = Path.Combine(selected, "keep.txt");
        await File.WriteAllTextAsync(existing, "user file");
        await Assert.ThrowsAnyAsync<IOException>(() =>
            GamePackage.WriteAsync(binary, selected, [executable], CancellationToken.None, replaceExisting: false));
        Assert.Equal("user file", await File.ReadAllTextAsync(existing));

        await File.WriteAllTextAsync(settings, $"version: 1\nscenes:\n  - {first}\n");
        await StageAsync();
        Assert.Equal(new[] { first }, await File.ReadAllLinesAsync(index));
        Assert.False(File.Exists(Path.Combine(staged, "Second.libeasset")));
        Assert.False(File.Exists(Path.Combine(staged, "Second.libeasset.meta")));
        Assert.True(File.Exists(Path.Combine(staged, "First.libeasset")));
        Assert.True(File.Exists(Path.Combine(staged, "Mesh.libeasset")));
        Assert.Equal(new[] { first }, await File.ReadAllLinesAsync(Path.Combine(player, "GameContent", "Scenes.txt")));
        Assert.Single(Directory.GetFiles(packagedAssets, "*.libeasset"));
        Assert.False(Directory.Exists(Path.Combine(player, "Shaders")));

        await StageAsync("Material.libeasset");
        Assert.False(File.Exists(Path.Combine(packagedAssets, "Mesh.libeasset")));
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Material.libeasset.meta")));
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Shader.libeasset")));
        Assert.True(File.Exists(Path.Combine(player, "Shaders", shader + ".bin")));

        await File.WriteAllTextAsync(settings, $"version: 1\nscenes:\n  - {mesh}\n");
        var error = await Assert.ThrowsAsync<InvalidDataException>(() => StageAsync());
        Assert.Contains(mesh, error.Message);
        Assert.Equal(new[] { first }, await File.ReadAllLinesAsync(index));
    }
}
