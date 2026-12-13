using System.Globalization;
using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class ShaderBuildTests
{
    [Theory]
    [InlineData("Android", true)]
    [InlineData("iOS", false)]
    [InlineData("iOSSimulator", false)]
    public async Task MobileVertexShadersSelectTheTargetBackendOnAnyHost(string platform, bool vulkan)
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", """
            Shaders = [new("Private/Triangle.hlsl", "VertexMain", "vs_6_0", "TestVertex")],
            """);
        var source = Path.Combine(Path.GetDirectoryName(rule)!, "Private", "Triangle.hlsl");
        File.WriteAllText(source, "// fixture");
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", platform, "arm64");
        var configuration = project.Configurations[0];
        var shader = configuration.Modules["test.Entry"].Definition.Shaders.Single();
        var command = ShaderCompiler.CreateDxcCommand(project, shader, configuration.Name, "dxc", source,
            Path.Combine(fixture.Root, "TestVertex.spv"), [], configuration.ToonRenderingDefinition);

        Assert.Contains("-fspv-target-env=vulkan1.1", command.Arguments);
        Assert.Contains(vulkan ? "LIBE_SHADER_VULKAN=1" : "LIBE_SHADER_METAL=1", command.Arguments);
        Assert.Equal(vulkan, command.Arguments.Contains("-fvk-invert-y"));
    }

    [Fact]
    public void DxcDependenciesPreserveSpacesAndPathCharacters()
    {
        Assert.Equal(new[]
        {
            "Assets/Shader.hlsl",
            "Assets/Shared constants #1$.hlsli",
            @"C:\Shared files\Common.hlsli",
        }, DependencyFile.ReadDxc("""
            Artifacts/Shader.dxil: Assets/Shader.hlsl \
             Assets/Shared constants #1$.hlsli \
             C:\Shared files\Common.hlsli
            """));
        Assert.Throws<InvalidOperationException>(() => DependencyFile.ReadDxc("broken"));
    }

    [Fact]
    public async Task ShaderIncludesOutputsAndFailuresParticipateInIncrementalBuilds()
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", """
            Shaders =
            [
                new("Private/Shader.hlsl", "VertexMain", "vs_6_0", "TestVertex"),
            ],
            """);
        var directory = Path.Combine(Path.GetDirectoryName(rule)!, "Private");
        var shader = Path.Combine(directory, "Shader.hlsl");
        var include = Path.Combine(directory, "Constants Shared.hlsli");
        File.WriteAllText(include, "#define OFFSET 0.0\n");
        var commonDirectory = Path.Combine(fixture.Root, "Assets", "Shaders");
        Directory.CreateDirectory(commonDirectory);
        var commonInclude = Path.Combine(commonDirectory, "Backend Shared.hlsli");
        var commonSource = $$"""
            #if LIBE_SHADER_D3D12 != {{(OperatingSystem.IsWindows() ? 1 : 0)}}
            #error Incorrect D3D12 backend definition.
            #endif
            #if LIBE_SHADER_VULKAN != {{(OperatingSystem.IsLinux() ? 1 : 0)}}
            #error Incorrect Vulkan backend definition.
            #endif
            #if LIBE_SHADER_METAL != {{(OperatingSystem.IsMacOS() ? 1 : 0)}}
            #error Incorrect Metal backend definition.
            #endif
            #define SHARED_OFFSET 0.0
            """;
        File.WriteAllText(commonInclude, commonSource);
        const string validShader = """
            #include "Constants Shared.hlsli"
            #include "Backend Shared.hlsli"
            float4 VertexMain(float3 position : POSITION) : SV_Position
            {
                return float4(position.x + OFFSET + SHARED_OFFSET, position.yz, 1.0);
            }
            """;
        File.WriteAllText(shader, validShader);
        File.WriteAllText(Path.Combine(directory, "Entry.cpp"), """
            #include "TestVertex.generated.h"
            static_assert(sizeof(libe::shaders::kTestVertex) > 0);
            int GetShaderSize()
            {
                return sizeof(libe::shaders::kTestVertex);
            }
            """);
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", platform, architecture);
        async Task<string> Build(bool expectCompilation)
        {
            using var output = new StringWriter(CultureInfo.InvariantCulture);
            var result = await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default",
                null, 2, CancellationToken.None, output);
            Assert.Equal(expectCompilation ? 1 : 0, result.Compiled);
            Assert.Equal(expectCompilation ? 1 : 0, result.Archived);
            var log = output.ToString();
            Assert.Contains(expectCompilation ? "[1/3] Shader TestVertex.generated.h" : "0 tasks.", log);
            return log;
        }

        await Build(true);
        await Build(false);
        var timestamp = File.GetLastWriteTimeUtc(include);
        File.WriteAllText(include, "#define OFFSET 0.125\n");
        File.SetLastWriteTimeUtc(include, timestamp);
        await Build(true);
        await Build(false);
        // Common include content participates even when its timestamp is preserved.
        var commonTimestamp = File.GetLastWriteTimeUtc(commonInclude);
        File.WriteAllText(commonInclude, commonSource.Replace("SHARED_OFFSET 0.0", "SHARED_OFFSET 0.25"));
        File.SetLastWriteTimeUtc(commonInclude, commonTimestamp);
        await Build(true);
        await Build(false);
        // The shader-local directory is searched before the common root.
        var shadowInclude = Path.Combine(directory, "Backend Shared.hlsli");
        File.WriteAllText(shadowInclude, commonSource);
        await Build(true);
        File.Delete(shadowInclude);
        await Build(true);
        await Build(false);
        var generated = Path.Combine(fixture.Root, "Artifacts", "Obj", "Test", platform, architecture, "Debug",
            "test.Entry", "Shaders");
        File.Delete(Path.Combine(generated, "TestVertex.generated.h"));
        await Build(true);
        File.WriteAllText(shader, "invalid shader source");
        var failure = await Assert.ThrowsAsync<NativeBuildFailedException>(() => Build(true));
        Assert.Single(failure.InnerExceptions);
        Assert.Equal(2, failure.Skipped);
        Assert.Empty(Directory.GetFiles(generated, "*.state.json"));
        Assert.False(File.Exists(Path.Combine(generated, "TestVertex.generated.h")));
        File.WriteAllText(shader, validShader);
        await Build(true);
        await Build(false);
    }

    [Theory]
    [InlineData("../Escape")]
    [InlineData("Duplicate")]
    public async Task ShaderOutputNamesAreValidatedBeforeGeneration(string name)
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", $$"""
            Shaders =
            [
                new("Private/Shader.hlsl", "VertexMain", "vs_6_0", "{{name}}"),
                new("Private/Shader.hlsl", "VertexMain", "vs_6_0", "{{name}}"),
            ],
            """);
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(rule)!, "Private", "Shader.hlsl"), "// fixture");
        (await fixture.GenerateAsync()).AssertFailure("invalid shader definitions");
    }
}
