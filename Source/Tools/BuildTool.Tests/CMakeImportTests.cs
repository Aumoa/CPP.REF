using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class CMakeImportTests
{
    private static ThirdPartyDefinition Read(GenerationFixture fixture, string text, string platform = "Windows",
        BuildConfiguration configuration = BuildConfiguration.Debug, IReadOnlyDictionary<string, string>? variables = null)
    {
        File.WriteAllText(Path.Combine(fixture.Root, "CMakeLists.txt"), text);
        return CMakeSourceReader.Import(new(fixture.Root, fixture.Root, "Test", platform, "x64", configuration),
            "ThirdParty.Sample", "1.0", "SOURCES", variables, "CMakeLists.txt");
    }

    [Theory]
    [InlineData("Windows", BuildConfiguration.Debug, "windows.c", "debug.c")]
    [InlineData("Linux", BuildConfiguration.Release, "linux.c", "release.c")]
    public void ReadsListsVariablesAndTargetConditions(string platform, BuildConfiguration configuration, string system, string mode)
    {
        using var fixture = new GenerationFixture();
        var imported = Read(fixture, """
            # set(SOURCES bogus.c)
            #[=[ list(APPEND SOURCES bogus.c) ]=]
            set(COMMON common.c "dir with spaces/a.c")
            set(SOURCES ${COMMON})
            list(PREPEND SOURCES first.c)
            list(APPEND SOURCES common.c remove.c)
            list(REMOVE_ITEM SOURCES remove.c)
            list(REMOVE_DUPLICATES SOURCES)
            if(WIN32)
                list(APPEND SOURCES windows.c)
            elseif(UNIX AND NOT APPLE)
                list(APPEND SOURCES linux.c)
            else()
                list(APPEND SOURCES other.c)
            endif()
            if(CMAKE_BUILD_TYPE STREQUAL "Debug")
                list(APPEND SOURCES debug.c)
            else()
                list(APPEND SOURCES release.c)
            endif()
            """, platform, configuration);
        Assert.Equal(new[]
        {
            "first.c", "common.c", "dir with spaces/a.c", system, mode,
        }, imported.SourceFiles);
        var overridden = imported with
        {
            SourceFiles = ["replacement.c"],
            DisabledWarnings = ["4267"],
        };
        Assert.Equal(5, imported.SourceFiles.Length);
        Assert.Single(overridden.SourceFiles);
    }

    [Fact]
    public void ReadsSelfAppendOptionAndExplicitInputsWithoutExecutingUnrelatedCommands()
    {
        using var fixture = new GenerationFixture();
        var imported = Read(fixture, """
            execute_process(COMMAND cmake -E touch should-not-exist)
            option(USE_EXTRA "extra" OFF)
            set(SOURCES [=[file # (one).c]=])
            set(SOURCES ${SOURCES} another.c)
            if(USE_EXTRA)
                list(APPEND SOURCES extra.c)
            endif()
            if(TRUE OR FALSE AND FALSE)
                list(APPEND SOURCES precedence-must-not-add.c)
            endif()
            if(FALSE)
                if(UNRESOLVED)
                    list(APPEND SOURCES should-not-appear.c)
                endif()
            endif()
            """, variables: new Dictionary<string, string>
            {
                ["USE_EXTRA"] = "ON",
            });
        Assert.Equal(new[]
        {
            "file # (one).c", "another.c", "extra.c",
        }, imported.SourceFiles);
        Assert.False(File.Exists(Path.Combine(fixture.Root, "should-not-exist")));
    }

    [Theory]
    [InlineData("set(SOURCES ${MISSING})", "unresolved variable")]
    [InlineData("set(SOURCES $<CONFIG:Debug>)", "dynamic expression")]
    [InlineData("set(SOURCES $ENV{HOME}/a.c)", "dynamic expression")]
    [InlineData("file(GLOB SOURCES *.c)", "unsupported command")]
    [InlineData("foreach(x a.c) list(APPEND SOURCES ${x}) endforeach()", "unsupported function/macro/loop")]
    [InlineData("function(fill) set(SOURCES a.c) endfunction()", "unsupported function/macro/loop")]
    [InlineData("if(UNKNOWN) set(SOURCES a.c) endif()", "unresolved condition")]
    [InlineData("set(SOURCES a.c) list(TRANSFORM SOURCES TOUPPER)", "unsupported list operation")]
    [InlineData("set(SOURCES a.c PARENT_SCOPE)", "PARENT_SCOPE")]
    [InlineData("set(SOURCES a.c", "unterminated command")]
    [InlineData("if(TRUE) set(SOURCES a.c)", "unterminated block")]
    [InlineData("set(SOURCES \"a.c)", "unterminated quoted")]
    public void RejectsUnresolvedOrUnsupportedSelectedInputs(string text, string message)
    {
        using var fixture = new GenerationFixture();
        var error = Assert.Throws<InvalidOperationException>(() => Read(fixture, text));
        Assert.Contains("CMakeLists.txt:", error.Message);
        Assert.Contains(message, error.Message);
    }

    [Fact]
    public async Task BuildsImportedCSourceAndKeepsWarningsLocal()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry", "PrivateDependencies = [\"ThirdParty.Sample\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        var directory = Path.Combine(fixture.Root, "ThirdParty", "Sample");
        Directory.CreateDirectory(directory);
        File.WriteAllText(Path.Combine(directory, "CMakeLists.txt"), "set(SOURCES sample.c)");
        File.WriteAllText(Path.Combine(directory, "Sample.ThirdParty.cs"), """
            using BuildTool.Rules;
            public sealed class Sample : ThirdPartyRules
            {
                public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) =>
                    FromCMake(context, "ThirdParty.Sample", "1", "SOURCES") with
                    {
                        DisabledWarnings = context.Platform == "Windows" ? ["4100"] : ["unused-parameter"],
                    };
            }
            """);
        File.WriteAllText(Path.Combine(directory, "sample.c"), """
            #ifdef __cplusplus
            #error Expected actual C compilation
            #endif
            #if __STDC_VERSION__ != 201710L
            #error Expected C17
            #endif
            int Sample(int unused)
            {
                return 42;
            }
            """);
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), """
            extern "C" int Sample(int unused);
            int main()
            {
                return Sample(0) == 42 ? 0 : 1;
            }
            """);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        var configuration = project.Configurations[0];
        var entry = configuration.Modules["test.Entry"];
        var dependency = configuration.Modules["ThirdParty.Sample"];
        Assert.Empty(ModuleSettings.For(configuration, entry).DisabledWarnings);
        Assert.Single(ModuleSettings.For(configuration, dependency).DisabledWarnings);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var command = installation.Compile(fixture.Root, dependency.Sources.Single(), "sample.obj", "sample.deps",
            ModuleSettings.For(configuration, dependency), BuildConfiguration.Debug);
        Assert.Contains(platform == "Windows" ? "/wd4100" : "-Wno-unused-parameter", command.Arguments);
        using var log = new StringWriter();
        var result = await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None, log);
        Assert.Equal(2, result.Compiled);
        var unchanged = await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None, log);
        Assert.Equal(0, unchanged.Compiled);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", "Debug", "test.Entry",
            installation.BinaryName("test.Entry", true));
        await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
    }
}
