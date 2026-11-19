using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class StringTests
{
    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeStringContract(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Core\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Core", "Tests", "StringTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        (await fixture.GenerateAsync("Test", "--platform", platform, "--architecture", architecture)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, architecture);
        var firstBuild = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        Assert.True(firstBuild.Linked > 0);
        var incrementalBuild = await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        Assert.Equal(0, incrementalBuild.Compiled);
        Assert.Equal(0, incrementalBuild.Archived);
        Assert.Equal(0, incrementalBuild.Linked);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, architecture, configuration.ToString(), "test.Entry",
            installation.BinaryName("test.Entry", true));
        await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
    }

    [Fact]
    public async Task AppleLinkerIncludesWholeArchiveWithoutReferencedSymbols()
    {
        if (!OperatingSystem.IsMacOS())
        {
            return;
        }

        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "PrivateDependencies = [\"test.Registration\"],");
        fixture.Module("Registration", "LinkWholeArchive = true,");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Registration", "Private", "Registration.cpp"), """
            #include <cstdlib>
            namespace
            {
                struct Registration
                {
                    Registration()
                    {
                        setenv("LIBE_FORCE_LOAD_TEST", "registered", 1);
                    }
                };
                Registration instance;
            }
            """);
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), """
            #include <cstdlib>
            #include <cstring>
            int main()
            {
                const char* value = std::getenv("LIBE_FORCE_LOAD_TEST");
                return value != nullptr && std::strcmp(value, "registered") == 0 ? 0 : 1;
            }
            """);
        (await fixture.GenerateAsync("Test", "--platform", "MacOS", "--architecture", "arm64")).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", "MacOS", "arm64");
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "MacOS", "arm64", "Debug", "test.Entry", "test.Entry");
        await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
    }

}
