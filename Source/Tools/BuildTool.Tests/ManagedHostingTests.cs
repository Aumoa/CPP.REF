using System.Text.Json;
using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class ManagedHostingTests
{
    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeHostRunsScriptsAndDrainsObjectsWithoutEditingProjects(BuildConfiguration name)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        fixture.Targets["Targets/Test.Target.json"]["scriptEntryPoint"] = "Fixture.Startup";
        var rule = fixture.Module("Entry", $$"""
            GenerateReflection = true,
            PrivateDependencies = ["libe.ManagedHost", "libe.{{platform}}Platform"],
            """);
        var module = Path.GetDirectoryName(rule)!;
        File.WriteAllText(Path.Combine(module, "Public", "Entry.h"), NativeHeader);
        File.WriteAllText(Path.Combine(module, "Private", "Entry.cpp"), NativeMain);
        var scripts = Path.Combine(module, "Scripts");
        Directory.CreateDirectory(scripts);
        var startup = Path.Combine(scripts, "Startup.cs");
        File.WriteAllText(startup, ManagedStartup);
        Directory.CreateDirectory(Path.Combine(fixture.Root, "Targets"));
        var targetPath = Path.Combine(fixture.Root, "Targets", "Test.Target.json");
        File.WriteAllText(targetPath, fixture.Targets["Targets/Test.Target.json"].ToJsonString());
        File.WriteAllText(Path.Combine(fixture.Root, "libe.project.json"), fixture.Manifest.ToJsonString());
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(5));
        var token = timeout.Token;
        async Task<BuildResult> Build(TextWriter? output = null) => await NativeBuilder.ExecuteAsync(project, name,
            "build", "default", null, 4, token, output ?? TextWriter.Null);
        var built = await Build();
        Assert.True(built.Linked == 1 && built.Managed > 0);
        Assert.False(File.Exists(fixture.SolutionPath));
        Assert.Empty(Directory.EnumerateFiles(Path.Combine(fixture.Root, "Artifacts"), "*.csproj", SearchOption.AllDirectories));
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", name.ToString(), "test.Entry",
            OperatingSystem.IsWindows() ? "test.Entry.exe" : "test.Entry");
        var command = new NativeCommand(binary, [], Path.GetTempPath(), new Dictionary<string, string>(), Utf8Output: true);
        var ran = await command.RunAsync(token);
        Assert.Contains("C# constructed a native Marker.", ran);
        Assert.Contains("Host lifecycle passed.", ran);
        var runtimeConfig = Path.Combine(ManagedPaths.OutputDirectory(project, name.ToString()), "test.Entry.runtimeconfig.json");
        using (var json = JsonDocument.Parse(File.ReadAllText(runtimeConfig)))
        {
            Assert.Equal("11.0.0", json.RootElement.GetProperty("runtimeOptions").GetProperty("framework").GetProperty("version").GetString());
        }
        Assert.Equal(new BuildResult(0, 0, 0, 0), await Build());

        // A reused evaluated project must refresh both halves when an annotated method changes.
        var header = Path.Combine(module, "Public", "Entry.h");
        var renamedHeader = NativeHeader.Replace("bool Execute(int count, float step, bool enabled)",
            "int Renamed(float step, int count, bool enabled)").Replace("return Calls == 1;", "return Calls;");
        var renamedStartup = ManagedStartup.Replace("!marker.Execute(-1, 2.75f, true)",
            "marker.Renamed(2.75f, -1, true) != 1");
        File.WriteAllText(header, renamedHeader);
        File.WriteAllText(startup, renamedStartup);
        var renamed = await Build();
        Assert.True(renamed.Compiled > 0 && renamed.Managed > 0);
        Assert.Contains("Host lifecycle passed.", await command.RunAsync(token));
        File.WriteAllText(header, NativeHeader);
        File.WriteAllText(startup, ManagedStartup);
        var restored = await Build();
        Assert.True(restored.Compiled > 0 && restored.Managed > 0);
        Assert.Contains("Host lifecycle passed.", await command.RunAsync(token));
        var generated = Path.Combine(fixture.Root, "Artifacts", "Generated", "Bindings", "Test", platform, "x64",
            name.ToString(), "Managed", "test.Entry", "Headers", "Public", "Entry.g.cs");
        Assert.DoesNotContain("Renamed", File.ReadAllText(generated));
        Assert.Equal(new BuildResult(0, 0, 0, 0), await Build());

        var library = Path.Combine(Path.GetDirectoryName(binary)!, OperatingSystem.IsWindows() ? "nethost.dll" : "libnethost.so");
        File.Delete(library);
        using var log = new StringWriter();
        Assert.Equal(new BuildResult(0, 0, 0, 0), await Build(log));
        Assert.Contains("Stage ", log.ToString());
        Assert.True(File.Exists(library));
        File.Delete(runtimeConfig);
        Assert.True((await Build()).Managed > 0);
        Assert.Contains("Host lifecycle passed.", await command.RunAsync(token));

        // A startup exception must return through the ABI and close the session without running the loop.
        File.WriteAllText(startup, ManagedStartup.Replace("Console.WriteLine(\"C# constructed a native Marker.\");",
            "throw new InvalidOperationException(\"startup failure 한글\");"));
        var changed = await Build();
        Assert.Equal(0, changed.Compiled);
        Assert.Equal(1, changed.Managed);
        var failure = await command.RunAsync(token);
        Assert.Contains("startup failure 한글", failure);
        Assert.Contains("Managed failure cleaned.", failure);
    }

    [Theory]
    [InlineData("bad type")]
    [InlineData("Broken;()")]
    public async Task RejectsInvalidScriptEntryPoint(string entry)
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        fixture.Targets["Targets/Test.Target.json"]["scriptEntryPoint"] = entry;
        (await fixture.GenerateAsync()).AssertFailure("scriptEntryPoint");
    }

    [Fact]
    public async Task RejectsScriptEntryWithoutNativeHostAndManagedPair()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        fixture.Targets["Targets/Test.Target.json"]["scriptEntryPoint"] = "Fixture.Startup";
        (await fixture.GenerateAsync()).AssertFailure("entry Script pair");
    }

    private const string ManagedStartup = """
        using Demo;
        namespace Fixture;

        public static class Startup
        {
            private static Object? s_held;

            public static void Start()
            {
                var marker = new Marker();
                s_held = marker;
                if (!marker.Execute(-1, 2.75f, true))
                {
                    throw new InvalidOperationException("The scalar native method did not execute correctly.");
                }
                if (!s_held.IsAlive)
                {
                    throw new InvalidOperationException("The native Marker was not created.");
                }

                Console.WriteLine("C# constructed a native Marker.");
            }
        }
        """;

    private const string NativeHeader = """
        #pragma once
        #include "Object.h"
        #include "ReflectionMacros.h"
        #include <thread>
        #include "Entry.generated.h"

        namespace demo
        {
            extern int Created;
            extern int Destroyed;
            extern int WrongThread;
            extern int Calls;
            extern std::thread::id Owner;

            LIBECLASS()
            class Marker final : public libe::Object
            {
                GENERATED_BODY()

            public:
                Marker()
                {
                    ++Created;
                }

                LIBEFUNCTION()
                bool Execute(int count, float step, bool enabled) noexcept
                {
                    Calls += enabled ? count + static_cast<int>(step) : 0;
                    return Calls == 1;
                }

                virtual ~Marker() noexcept override
                {
                    ++Destroyed;
                    if (std::this_thread::get_id() != Owner)
                    {
                        ++WrongThread;
                    }
                }
            };
        }
        """;

    private const string NativeMain = """
        #include "Entry.h"
        #include "ManagedHost.h"
        #include <cstdio>
        #include <string_view>

        namespace demo
        {
            int Created = 0;
            int Destroyed = 0;
            int WrongThread = 0;
            int Calls = 0;
            std::thread::id Owner;
        }

        extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

        int32_t Run(void*) noexcept
        {
            return demo::Created == 1 && demo::Destroyed == 0 && demo::Calls == 1 ? 0 : 2;
        }

        int main()
        {
            demo::Owner = std::this_thread::get_id();
            try
            {
                const auto* objects = LibeGetObjectBindingApi();
                const libe::ManagedApplicationDesc desc
                {
                    .AssemblyName = "test.Entry",
                };
                const auto status = libe::RunManagedApplication(desc, *objects, Run, nullptr);
                if (status != 0 || demo::Created != 1 || demo::Destroyed != 1 || demo::WrongThread != 0)
                {
                    return 3;
                }

                std::puts("Host lifecycle passed.");
                return 0;
            }
            catch (const std::exception& error)
            {
                std::puts(error.what());
                if (demo::Created == 1 && demo::Destroyed == 1 && demo::WrongThread == 0 &&
                    std::string_view(error.what()).find("startup failure") != std::string_view::npos)
                {
                    std::puts("Managed failure cleaned.");
                    return 0;
                }

                return 4;
            }
        }
        """;
}
