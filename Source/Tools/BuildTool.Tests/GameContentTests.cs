using BuildTool.Execution;
using BuildTool.ProjectModel;
using libe;
using System.IO.Compression;
using Xunit;

namespace BuildTool.Tests;

public sealed class GameContentTests
{
    [Fact]
    public void CookNativeActorUsesPlayerModuleIdentityAndDerivedSchema()
    {
        using var fixture = new GenerationFixture();
        var types = HeaderTool.MetadataGenerator.ParseHeader("""
            namespace libe
            {
                LIBECLASS()
                class Actor : public Object
                {
                    GENERATED_BODY()
                };
            }

            LIBECLASS()
            class Machine : public libe::Actor
            {
                GENERATED_BODY()
                LIBEPROPERTY(FormerlySerializedAs = "Health")
                int32_t Durability;
            };
            """, "Machine.h");
        var modules = new Dictionary<string, string>
        {
            ["Machine"] = "Game.Runtime",
        };
        var schema = new ArchiveSchemaCatalog(types, modules);
        var scene = Path.Combine(fixture.Root, "Native.libeasset");
        void WriteScene(string module) => File.WriteAllText(scene, $$"""
            version: 6
            actors:
              - type: Machine
                module: {{module}}
                properties: { Machine: { Durability: 100 } }
                components: []
            """);

        WriteScene("Game.Runtime");
        var output = BinaryAssetDocument.Compile(scene, "Scene", schema);
        Assert.Equal("LSC7"u8.ToArray(), output[..4]);
        // Actor values end with the derived field, followed by empty component and script payload counts.
        Assert.Equal(100, System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(output.AsSpan(output.Length - 12)));
        var document = File.ReadAllText(scene);
        File.WriteAllText(scene, document.Replace("Durability:", "Health:"));
        Assert.Equal(output, BinaryAssetDocument.Compile(scene, "Scene", schema));
        File.WriteAllText(scene, document.Replace("Durability:", "Health: 1, Durability:"));
        Assert.Throws<InvalidDataException>(() => BinaryAssetDocument.Compile(scene, "Scene", schema));
        WriteScene("Other.Runtime");
        Assert.Throws<InvalidDataException>(() => BinaryAssetDocument.Compile(scene, "Scene", schema));
    }

    [Fact]
    public async Task DeferredReferenceUsesTypedEdgesAndReportsTheSourceField()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "Windows", "x64");
        var assets = Path.Combine(fixture.Root, "Assets");
        var settings = Path.Combine(fixture.Root, "ProjectSettings");
        Directory.CreateDirectory(assets);
        Directory.CreateDirectory(settings);
        const string sceneGuid = "cfa329d4-2430-4e29-99a4-35d7c528c1b6";
        const string materialGuid = "285194fa-79c2-4ab3-a9c8-d73ed403b4fe";
        const string shaderGuid = "aca294eb-7ca3-4218-872a-ed1cc7b2880a";
        const string absentGuid = "bbcb27b6-f798-48f0-a542-e16e164cca64";
        await File.WriteAllTextAsync(Path.Combine(settings, "BuildSettings.yaml"), $"version: 1\nscenes: [{sceneGuid}]\n");
        var scene = Path.Combine(assets, "Probe.libeasset");
        await File.WriteAllTextAsync(scene + ".meta", $"version: 1\ntype: Scene\nguid: {sceneGuid}\n");
        await File.WriteAllTextAsync(Path.Combine(assets, "Material.libeasset"), $"version: 1\nshader: {shaderGuid}\n");
        await File.WriteAllTextAsync(Path.Combine(assets, "Material.libeasset.meta"), $"version: 1\ntype: Material\nguid: {materialGuid}\n");
        await File.WriteAllTextAsync(Path.Combine(assets, "Shader.libeasset"), "descriptor");
        await File.WriteAllTextAsync(Path.Combine(assets, "Shader.libeasset.meta"), $"version: 1\ntype: Shader\nguid: {shaderGuid}\n");

        async Task<string[]> PlanAsync(string guid, bool server = false)
        {
            await File.WriteAllTextAsync(scene, $$"""
                version: 5
                actors:
                  - components:
                    - type: probe::Component
                      properties:
                        m_material: {"$asset": {type: Material, guid: "{{guid}}"} }
                        m_duplicate: {"$asset": {type: Material, guid: "{{guid}}"} }
                        m_plainText: "{{absentGuid}}"
                """);
            var output = Path.Combine(fixture.Root, "Output");
            var content = new GameContent(Path.Combine(output, "GameContent"), server);
            await content.PrepareAsync(project, Path.Combine(output, "Obj"), [], CancellationToken.None);
            return content.PackageFiles(output, CancellationToken.None).Select(Path.GetFileName).OfType<string>().ToArray();
        }

        var files = await PlanAsync(materialGuid);
        Assert.Single(files, name => name == "Material.libeasset");
        Assert.Contains(shaderGuid + ".bin", files);
        Assert.DoesNotContain("Material.libeasset", await PlanAsync(""));
        Assert.DoesNotContain("Material.libeasset", await PlanAsync(materialGuid, server: true));
        var missing = await Assert.ThrowsAsync<InvalidDataException>(() => PlanAsync(absentGuid));
        Assert.Contains("Probe.libeasset", missing.Message);
        Assert.Contains("actors[0].components[0] (probe::Component).properties.m_material", missing.Message);
        Assert.Contains(absentGuid, missing.Message);
        var wrongType = await Assert.ThrowsAsync<InvalidDataException>(() => PlanAsync(shaderGuid));
        Assert.Contains("is Shader", wrongType.Message);

        await File.WriteAllTextAsync(Path.Combine(settings, "BuildSettings.yaml"), $$"""
            version: 2
            scenes: [{{sceneGuid}}]
            additionalAssets:
              OtherPlayer:
                - $asset: {type: Material, guid: {{absentGuid}}}
              Test:
                - $asset: {type: Material, guid: {{materialGuid}}}
            """);
        Assert.Contains("Material.libeasset", await PlanAsync(""));
        var excluded = await Assert.ThrowsAsync<InvalidDataException>(() => PlanAsync("", server: true));
        Assert.Contains("additionalAssets.Test[0]", excluded.Message);
        Assert.Contains("excluded from Server", excluded.Message);

        var buildSettings = Path.Combine(settings, "BuildSettings.yaml");
        var profile = await File.ReadAllTextAsync(buildSettings);
        await File.WriteAllTextAsync(buildSettings, profile.Replace(materialGuid, absentGuid, StringComparison.Ordinal));
        var missingRoot = await Assert.ThrowsAsync<InvalidDataException>(() => PlanAsync(""));
        Assert.Contains("additionalAssets.Test[0]", missingRoot.Message);
        Assert.Contains(absentGuid, missingRoot.Message);
    }

    [Fact]
    public async Task DataAssetDependenciesReportTheChainAndValidateEveryIncomingType()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "Windows", "x64");
        var assets = Path.Combine(fixture.Root, "Assets");
        var settings = Path.Combine(fixture.Root, "ProjectSettings");
        Directory.CreateDirectory(assets);
        Directory.CreateDirectory(settings);
        const string root = "50783abf-561d-4602-9d93-bbcf2aed38da";
        const string leaf = "a2fca4d7-a8d3-479d-90d4-4c874699a2ed";
        const string missing = "3200eb74-63f4-4493-b37c-62767509bf81";
        await File.WriteAllTextAsync(Path.Combine(settings, "BuildSettings.yaml"), $$"""
            version: 2
            scenes: []
            additionalAssets:
              Test:
                - $asset: {type: DataAsset, guid: {{root}}}
            """);
        async Task WriteAsset(string name, string guid, string type, string next)
        {
            var path = Path.Combine(assets, name + ".libeasset");
            await File.WriteAllTextAsync(path + ".meta", $"version: 1\ntype: DataAsset\nguid: {guid}\n");
            await File.WriteAllTextAsync(path, $$"""
                version: 1
                schema: probe::Settings
                properties:
                  nested:
                    next: {$asset: {type: {{type}}, guid: {{next}}} }
                    text: "{{missing}}"
                """);
        }

        await WriteAsset("Root", root, "DataAsset", leaf);
        await WriteAsset("Leaf", leaf, "DataAsset", root);
        var output = Path.Combine(fixture.Root, "Output");
        async Task<string[]> PlanAsync()
        {
            var content = new GameContent(Path.Combine(output, "GameContent"));
            await content.PrepareAsync(project, Path.Combine(output, "Obj"), [], CancellationToken.None);
            return content.PackageFiles(output, CancellationToken.None).Select(Path.GetFileName).OfType<string>().ToArray();
        }
        var files = await PlanAsync();
        Assert.Single(files, name => name == "Root.libeasset");
        Assert.Single(files, name => name == "Leaf.libeasset");

        await WriteAsset("Leaf", leaf, "DataAsset", missing);
        var absent = await Assert.ThrowsAsync<InvalidDataException>(() => PlanAsync());
        Assert.Contains("additionalAssets.Test[0]", absent.Message);
        Assert.Contains("Root.libeasset'.properties.nested.next", absent.Message);
        Assert.Contains("Leaf.libeasset'.properties.nested.next", absent.Message);
        Assert.Contains(missing, absent.Message);

        await WriteAsset("Leaf", leaf, "Material", root);
        var wrongType = await Assert.ThrowsAsync<InvalidDataException>(() => PlanAsync());
        Assert.Contains("as Material", wrongType.Message);
        Assert.Contains("is DataAsset", wrongType.Message);
    }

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
        const string texture = "40418eae-438d-455a-a2c0-f545d611520f";

        async Task WriteAssetAsync(string name, string guid, string type, string contents = "")
        {
            var asset = Path.Combine(fixture.Root, "Assets", name + ".libeasset");
            Directory.CreateDirectory(Path.GetDirectoryName(asset)!);
            await File.WriteAllTextAsync(asset, contents);
            await File.WriteAllTextAsync(asset + ".meta", $"version: 1\nguid: {guid}\ntype: {type}\n");
        }

        var schemas = new ArchiveSchemaCatalog(HeaderTool.MetadataGenerator.ParseHeader("""
            namespace libe
            {
                LIBEENUM()
                enum class CameraProjection : uint16_t
                {
                    Perspective,
                    Orthographic,
                };
                LIBESTRUCT()
                struct Camera
                {
                    GENERATED_BODY()
                    LIBEPROPERTY()
                    CameraProjection Projection;
                };
                LIBECLASS()
                class Actor : public Object
                {
                    GENERATED_BODY()
                    LIBEPROPERTY()
                    String m_name;
                    LIBEPROPERTY()
                    bool m_isActive;
                    LIBEPROPERTY()
                    bool m_isTickEnabled;
                    LIBEPROPERTY()
                    Transformf m_transform;
                };
                LIBECLASS()
                class Component : public Object
                {
                    GENERATED_BODY()
                    LIBEPROPERTY()
                    bool m_isTickEnabled;
                };
                LIBECLASS()
                class StaticMeshComponent : public Component
                {
                    GENERATED_BODY()
                };
            }
            """, "Test.h"));
        // The cooker derives the nested layout from the declaration, even for a formerly special-cased enum.
        Assert.Equal(ArchiveLayout.Scalar(0, 2).Identity, Assert.Single(schemas.Resolve("libe::Camera").Fields).Value.Identity);

        async Task StageAsync(string? runtimeAsset = null, bool server = false)
        {
            var content = new GameContent(output, server);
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
            await GamePackage.WriteAsync(binary, package, files, CancellationToken.None, schemas: schemas);
        }

        var shaders = Path.Combine(executableDirectory, "Shaders");
        Directory.CreateDirectory(shaders);
        await File.WriteAllTextAsync(executable, "native");
        await File.WriteAllTextAsync(executable + ".pdb", "debug");
        using (var shaderFile = new BinaryWriter(File.Create(Path.Combine(shaders, shader + ".bin"))))
        {
            shaderFile.Write(SurfaceShaderAsset.CompiledFormat);
            shaderFile.Write(0);
            shaderFile.Write(0);
            shaderFile.Write(0); // Empty name.
            shaderFile.Write(0); // No parameters.
            shaderFile.Write(1);
            shaderFile.Write((byte)0);
        }
        await WriteAssetAsync("First", first, "Scene", "version: 1\nactors: []\n");
        await WriteAssetAsync("Second", second, "Scene", $$"""
            version: 1
            actors:
              - name: Test
                active: true
                tick: false
                position: [0, 0, 0]
                rotation: [0, 0, 0, 1]
                scale: [1, 1, 1]
                components:
                  - type: StaticMesh
                    tick: false
                    settings: {mesh: {{mesh}}, material: {{material}}}
            """);
        await WriteAssetAsync("Mesh", mesh, "StaticMesh");
        await WriteAssetAsync("Material", material, "Material", $"version: 1\nshader: {shader}\n");
        await WriteAssetAsync("Shader", shader, "Shader");
        await WriteAssetAsync("Color", texture, "ColorTexture", "encoded pixels");
        await File.WriteAllTextAsync(settings, $"version: 1\nscenes:\n  - {second}\n  - {first}\n");
        var unorderedScene = Path.Combine(fixture.Root, "Assets", "Second.libeasset");
        var orderedBytes = BinaryAssetDocument.Compile(unorderedScene, "Scene", schemas);
        var yaml = new YamlDotNet.RepresentationModel.YamlStream();
        using (var reader = File.OpenText(unorderedScene))
        {
            yaml.Load(reader);
        }
        YamlDotNet.RepresentationModel.YamlNode ReverseMappings(YamlDotNet.RepresentationModel.YamlNode node) => node switch
        {
            YamlDotNet.RepresentationModel.YamlMappingNode mapping => new YamlDotNet.RepresentationModel.YamlMappingNode(
                mapping.Children.Reverse().Select(pair => new KeyValuePair<YamlDotNet.RepresentationModel.YamlNode, YamlDotNet.RepresentationModel.YamlNode>(
                    pair.Key, ReverseMappings(pair.Value)))),
            YamlDotNet.RepresentationModel.YamlSequenceNode sequence => new YamlDotNet.RepresentationModel.YamlSequenceNode(
                sequence.Children.Select(ReverseMappings)),
            _ => node,
        };
        var shuffled = new YamlDotNet.RepresentationModel.YamlStream(new YamlDotNet.RepresentationModel.YamlDocument(
            ReverseMappings(yaml.Documents[0].RootNode)));
        using (var writer = File.CreateText(unorderedScene))
        {
            shuffled.Save(writer, assignAnchors: false);
        }
        Assert.Equal(orderedBytes, BinaryAssetDocument.Compile(unorderedScene, "Scene", schemas));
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
        Assert.Equal("LMT4", System.Text.Encoding.ASCII.GetString(
            (await File.ReadAllBytesAsync(Path.Combine(packagedAssets, "Material.libeasset"))).AsSpan(0, 4)));
        Assert.False(File.Exists(Path.Combine(packagedAssets, "Color.libeasset")));

        await WriteAssetAsync("Material", material, "Material", $"version: 1\nshader: {shader}\nbaseColorTexture: {texture}\n");
        await StageAsync();
        Assert.Equal("LMT4", System.Text.Encoding.ASCII.GetString(
            (await File.ReadAllBytesAsync(Path.Combine(packagedAssets, "Material.libeasset"))).AsSpan(0, 4)));
        Assert.Equal("encoded pixels", await File.ReadAllTextAsync(Path.Combine(packagedAssets, "Color.libeasset")));
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Color.libeasset.meta")));
        Assert.Equal("LSC2", System.Text.Encoding.ASCII.GetString(
            (await File.ReadAllBytesAsync(Path.Combine(packagedAssets, "First.libeasset"))).AsSpan(0, 4)));
        Assert.StartsWith("version:", await File.ReadAllTextAsync(Path.Combine(staged, "First.libeasset")));
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Shader.libeasset.meta")));
        Assert.True(File.Exists(Path.Combine(player, "Shaders", shader + ".bin")));

        // Mobile publication must copy the cooked bytes without trying to parse them as YAML again.
        var content = Path.Combine(fixture.Root, "Artifacts", "PlayerContent");
        var files = Directory.EnumerateFiles(player, "*", SearchOption.AllDirectories)
            .Where(path => Path.GetFileName(path) != "game").ToArray();
        await GamePackage.WriteAsync(player, content, files, CancellationToken.None);
        using (var apk = new ZipArchive(new MemoryStream(), ZipArchiveMode.Update))
        {
            await AndroidPackage.AddContentAsync(apk, content, CancellationToken.None);
            using var indexReader = new StreamReader(apk.GetEntry("assets/Content.txt")!.Open());
            var paths = (await indexReader.ReadToEndAsync()).Split('\n');
            Assert.Equal(files.Select(path => Path.GetRelativePath(player, path).Replace('\\', '/')).Order(StringComparer.Ordinal),
                paths.Order(StringComparer.Ordinal));
            foreach (var path in paths)
            {
                using var entry = apk.GetEntry("assets/" + path)!.Open();
                using var bytes = new MemoryStream();
                await entry.CopyToAsync(bytes);
                Assert.Equal(await File.ReadAllBytesAsync(Path.Combine(player, path)), bytes.ToArray());
            }
        }

        await StageAsync("Material.libeasset", server: true);
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Second.libeasset")));
        Assert.True(File.Exists(Path.Combine(packagedAssets, "Mesh.libeasset")));
        Assert.False(File.Exists(Path.Combine(packagedAssets, "Material.libeasset")));
        Assert.False(File.Exists(Path.Combine(packagedAssets, "Color.libeasset")));
        Assert.False(File.Exists(Path.Combine(packagedAssets, "Shader.libeasset")));
        Assert.False(Directory.Exists(Path.Combine(player, "Shaders")));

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
