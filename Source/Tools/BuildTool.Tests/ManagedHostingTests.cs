using System.Text.Json;
using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class ManagedHostingTests
{
    [Fact]
    public async Task NativeHostRunsScriptsAndDrainsObjectsWithoutEditingProjects()
    {
        const BuildConfiguration name = BuildConfiguration.Development;
        using var fixture = new GenerationFixture(shortPath: true);
        fixture.CopyEngineRuntime();
        fixture.Manifest["owner"] = "Game";
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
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
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", platform, architecture);
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(5));
        var token = timeout.Token;
        async Task<BuildResult> Build(TextWriter? output = null) => await NativeBuilder.ExecuteAsync(project, name,
            "build", "default", null, 4, token, output ?? TextWriter.Null);
        var built = await NativeBuilder.ExecuteAsync(project, name, "package", "default", null, 4, token, TextWriter.Null);
        Assert.True(built.Linked == 1 && built.Managed > 0);
        Assert.False(File.Exists(fixture.SolutionPath));
        Assert.Empty(Directory.EnumerateFiles(Path.Combine(fixture.Root, "Artifacts"), "*.csproj", SearchOption.AllDirectories));
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, architecture, name.ToString(), "test.Entry",
            OperatingSystem.IsWindows() ? "test.Entry.exe" : "test.Entry");
        var command = new NativeCommand(binary, [], Path.GetTempPath(), new Dictionary<string, string>(), Utf8Output: true);
        var package = Path.Combine(fixture.Root, "Artifacts", "Packages", "Test", platform, architecture, name.ToString());
        var packaged = command with
        {
            Executable = Path.Combine(package, "test.Entry", Path.GetFileName(binary)),
        };
        var logs = Directory.CreateDirectory(Path.Combine(Path.GetDirectoryName(packaged.Executable)!, "Logs"));
        string Seed(string name, int ageDays)
        {
            var file = Path.Combine(logs.FullName, name);
            File.WriteAllText(file, "previous session");
            File.SetLastWriteTimeUtc(file, DateTime.UtcNow.AddDays(-ageDays));
            return file;
        }

        var expired = Seed("test.Entry-20250101-010203-deadbeef.log", 31);
        var recent = Seed("test.Entry-20250101-010203-00000001.log", 29);
        var other = Seed("test.Other-20250101-010203-deadbeef.log", 31);
        var unrelated = Seed("test.Entry-not-a-session.log", 31);
        var ran = await packaged.RunAsync(token);
        Assert.False(File.Exists(expired));
        Assert.True(File.Exists(recent) && File.Exists(other) && File.Exists(unrelated));
        var session = Assert.Single(logs.GetFiles(), file => file.FullName != recent &&
            file.FullName != other && file.FullName != unrelated);
        var lines = await File.ReadAllLinesAsync(session.FullName, token);
        Assert.Equal(3, lines.Length);
        Assert.EndsWith(@"[Info] [Game] 시작\u0000😀", lines[0]);
        Assert.EndsWith("[Warning] [Loading] Worker", lines[1]);
        Assert.EndsWith("[Error] [Save] Failed", lines[2]);
        Assert.Contains("C# constructed a native Marker.", ran);
        Assert.Contains("Host lifecycle passed.", ran);
        Assert.Empty(Directory.EnumerateFiles(package, "*.pdb", SearchOption.AllDirectories));
        var runtimeConfig = Path.Combine(ManagedPaths.OutputDirectory(project, name.ToString()), "test.Entry.runtimeconfig.json");
        using (var json = JsonDocument.Parse(File.ReadAllText(runtimeConfig)))
        {
            Assert.Equal("11.0.0", json.RootElement.GetProperty("runtimeOptions").GetProperty("framework").GetProperty("version").GetString());
        }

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
        var generated = Path.Combine(fixture.Root, "Artifacts", "Generated", "Bindings", "Test", platform, architecture,
            name.ToString(), "Managed", "test.Entry", "Headers", "Public", "Entry.g.cs");
        Assert.DoesNotContain("bool Execute(", File.ReadAllText(generated));

        var libraryName = platform switch
        {
            "Windows" => "nethost.dll",
            "MacOS" => "libnethost.dylib",
            _ => "libnethost.so",
        };
        var library = Path.Combine(Path.GetDirectoryName(binary)!, libraryName);
        File.Delete(library);
        using var log = new StringWriter();
        Assert.Equal(new BuildResult(0, 0, 0, 0), await Build(log));
        Assert.Contains("Stage ", log.ToString());
        Assert.True(File.Exists(library));
        File.Delete(runtimeConfig);
        Assert.True((await Build()).Managed > 0);
        Assert.Contains("Host lifecycle passed.", await command.RunAsync(token));

        // A startup exception must return through the ABI and close the session without running the loop.
        File.WriteAllText(startup, renamedStartup.Replace("Console.WriteLine(\"C# constructed a native Marker.\");",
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
                libe.Log.Info("시작\0😀");
                Task.Run(() => libe.Log.Warning("Worker", "Loading")).GetAwaiter().GetResult();
                libe.Log.Error("Failed", "Save");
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
        #include "Internal/LogHistory.h"
        #include "PlatformProcess.h"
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

        int32_t Run(void*, const char*) noexcept
        {
            return demo::Created == 1 && demo::Destroyed == 0 && demo::Calls == 1 ? 0 : 2;
        }

        int main()
        {
            demo::Owner = std::this_thread::get_id();
            try
            {
                libe::detail::StartLogFile(libe::PlatformProcess::GetExecutablePath());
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

                const auto entries = libe::detail::ReadLogAfter(0);
                using libe::detail::LogLevel;
                if (entries.size() != 3 || entries[0].Level != LogLevel::Info ||
                    entries[0].Category.View() != u"Game" || entries[0].Message.View() != std::u16string_view(u"시작\0😀", 5) ||
                    entries[1].Level != LogLevel::Warning || entries[1].Category.View() != u"Loading" ||
                    entries[1].Message.View() != u"Worker" || entries[2].Level != LogLevel::Error ||
                    entries[2].Category.View() != u"Save" || entries[2].Message.View() != u"Failed")
                {
                    return 5;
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
