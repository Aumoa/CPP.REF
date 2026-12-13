using System.Globalization;
using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class MetalShaderBuildTests
{
    [MacOSTheory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    [Trait("Category", "Graphics")]
    public async Task LibrariesLoadAndTrackIncludesOutputsAndFailures(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", """
            Frameworks = ["Metal", "Foundation"],
            Shaders = [new("Private/Shader.metal", "", "metal-library", "TestLibrary")],
            """);
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        var directory = Path.Combine(Path.GetDirectoryName(rule)!, "Private");
        File.Delete(Path.Combine(directory, "Entry.cpp"));
        var include = Path.Combine(directory, "Shared constants #1$.h");
        File.WriteAllText(include, "#define TINT 0.25f\n");
        var source = Path.Combine(directory, "Shader.metal");
        const string validSource = """
            #include <metal_stdlib>
            #include "Shared constants #1$.h"
            using namespace metal;
            vertex float4 VertexMain(uint index [[vertex_id]])
            {
                return float4(float(index), TINT, 0.0f, 1.0f);
            }
            fragment float4 PixelMain()
            {
                return float4(TINT, 0.0f, 0.0f, 1.0f);
            }
            """;
        File.WriteAllText(source, validSource);
        File.WriteAllText(Path.Combine(directory, "Entry.mm"), """
            #import <Metal/Metal.h>
            #include "TestLibrary.generated.h"
            #include <cstdio>
            int main()
            {
                @autoreleasepool
                {
                    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
                    dispatch_data_t data = dispatch_data_create(libe::shaders::kTestLibrary,
                        sizeof(libe::shaders::kTestLibrary), dispatch_get_main_queue(), DISPATCH_DATA_DESTRUCTOR_DEFAULT);
                    NSError* error = nil;
                    id<MTLLibrary> library = [device newLibraryWithData:data error:&error];
                    id<MTLFunction> vertex = [library newFunctionWithName:@"VertexMain"];
                    id<MTLFunction> pixel = [library newFunctionWithName:@"PixelMain"];
                    const bool success = device != nil && library != nil && vertex != nil && pixel != nil;
                    if (!success)
                    {
                        std::fprintf(stderr, "%s\n", [[error description] UTF8String]);
                    }
                    [pixel release];
                    [vertex release];
                    [library release];
                    dispatch_release(data);
                    [device release];
                    return success ? 0 : 1;
                }
            }
            """);
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", "MacOS", "arm64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(3));
        async Task Build(bool expectWork)
        {
            using var output = new StringWriter(CultureInfo.InvariantCulture);
            var result = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, timeout.Token, output);
            Assert.Equal(expectWork ? 1 : 0, result.Compiled);
            Assert.Equal(expectWork ? 1 : 0, result.Linked);
            Assert.Contains(expectWork ? "[1/3] Shader TestLibrary.generated.h" : "0 tasks.", output.ToString());
        }

        await Build(true);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", configuration.ToString(), "test.Entry", "test.Entry");
        await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>
        {
            ["MTL_DEBUG_LAYER"] = "1",
        }).RunAsync(timeout.Token);
        await Build(false);
        var timestamp = File.GetLastWriteTimeUtc(include);
        File.WriteAllText(include, "#define TINT 0.75f\n");
        File.SetLastWriteTimeUtc(include, timestamp);
        await Build(true);
        await Build(false);
        var generated = Path.Combine(fixture.Root, "Artifacts", "Obj", "Test", "MacOS", "arm64", configuration.ToString(), "test.Entry", "Shaders");
        File.Delete(Path.Combine(generated, "TestLibrary.generated.h"));
        await Build(true);
        File.Delete(Path.Combine(generated, "TestLibrary.metallib"));
        await Build(true);
        File.WriteAllText(source, "invalid metal source");
        var failure = await Assert.ThrowsAsync<NativeBuildFailedException>(() => Build(true));
        Assert.IsType<InvalidOperationException>(Assert.Single(failure.InnerExceptions));
        Assert.Empty(Directory.GetFiles(generated, "*.state.json"));
        Assert.False(File.Exists(Path.Combine(generated, "TestLibrary.generated.h")));
        File.WriteAllText(source, validSource);
        await Build(true);
        await Build(false);
    }

    [Theory]
    [InlineData("Windows", "VertexMain", "metal-library")]
    [InlineData("Linux", "", "metal-library")]
    [InlineData("MacOS", "VertexMain", "metal-library")]
    [InlineData("MacOS", "VertexMain", "vs_6_0")]
    public async Task IncompatibleShaderDefinitionsAreRejected(string platform, string entryPoint, string profile)
    {
        using var fixture = new GenerationFixture();
        var rule = fixture.Module("Entry", $$"""
            Shaders = [new("Private/Shader.metal", "{{entryPoint}}", "{{profile}}", "TestLibrary")],
            """);
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(rule)!, "Private", "Shader.metal"), "// fixture");
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", platform == "MacOS" ? "arm64" : "x64"))
            .AssertFailure("invalid shader definitions");
    }
}
