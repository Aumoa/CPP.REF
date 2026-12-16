using System.Diagnostics;
using System.Text;
using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

[Trait("Category", "NativeRuntime")]
public sealed class NativeRuntimeTests(NativeRuntimeFixture fixture, ITestOutputHelper output)
    : IClassFixture<NativeRuntimeFixture>
{
    [Fact]
    public Task DebugRuntimeContracts() => RunContractsAsync(BuildConfiguration.Debug);

    [ReleaseRuntimeFact]
    public Task ReleaseRuntimeContracts() => RunContractsAsync(BuildConfiguration.Release);

    private async Task RunContractsAsync(BuildConfiguration configuration)
    {
        var elapsed = Stopwatch.StartNew();
        using var buildLog = new StringWriter();
        try
        {
            await fixture.BuildAsync(configuration, buildLog);
        }
        finally
        {
            output.WriteLine(buildLog.ToString());
        }

        foreach (var (_, name) in NativeRuntimeFixture.Probes)
        {
            output.WriteLine($"Running {configuration}/{name}");
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
            var diagnostics = await fixture.Command(configuration, [name]).RunAsync(timeout.Token);
            output.WriteLine(diagnostics);
        }

        output.WriteLine($"Running {configuration}/ManagedComponents");
        using (var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30)))
        {
            output.WriteLine(await fixture.Command(configuration, ["ManagedComponents"]).RunAsync(timeout.Token));
        }

        // Debug diagnoses these contract violations; optimized builds need not check them.
        if (configuration == BuildConfiguration.Debug)
        {
            var command = fixture.Command(configuration, ["ObjectLifetimeTests", "--foreign-access"]);
            var start = new ProcessStartInfo(command.Executable)
            {
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                WorkingDirectory = command.WorkingDirectory,
                CreateNoWindow = true,
            };
            foreach (var argument in command.Arguments)
            {
                start.ArgumentList.Add(argument);
            }

            using var process = Process.Start(start)!;
            var stdout = process.StandardOutput.ReadToEndAsync();
            var stderr = process.StandardError.ReadToEndAsync();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
            try
            {
                await process.WaitForExitAsync(timeout.Token);
            }
            catch (OperationCanceledException)
            {
                process.Kill(entireProcessTree: true);
                await process.WaitForExitAsync();
                throw new TimeoutException("Owner-thread contract probe timed out.");
            }

            var diagnostics = await stderr;
            Assert.True(process.ExitCode != 0 && diagnostics.Contains(
                "check failed: m_ownerThread == std::this_thread::get_id()", StringComparison.Ordinal),
                $"{process.ExitCode}\n{await stdout}\n{diagnostics}");
        }

        output.WriteLine($"{configuration}: {NativeRuntimeFixture.Probes.Length + 1} probes passed in {elapsed.Elapsed.TotalSeconds:F2}s.");
    }
}

internal sealed class ReleaseRuntimeFactAttribute : FactAttribute
{
    public ReleaseRuntimeFactAttribute()
    {
        if (Environment.GetEnvironmentVariable("LIBE_TEST_RELEASE_RUNTIME") != "1")
        {
            Skip = "Set LIBE_TEST_RELEASE_RUNTIME=1 to repeat the CPU runtime suite in Release.";
        }
    }
}

// One source copy and rule evaluation when either configuration runs.
public sealed class NativeRuntimeFixture : IAsyncLifetime
{
    internal static readonly (string Module, string Name)[] Probes =
    [
        ("Core", "StringTests"),
        ("Core", "TaskTests"),
        ("Networking", "UdpSocketTests"),
        ("Networking", "UdpSessionTests"),
        ("NetworkObjects", "NetworkObjectsTests"),
        ("CoreObject", "ObjectLifetimeTests"),
        ("Assets", "PrimitiveMeshTests"),
        ("Assets", "HeightFieldTests"),
        ("Engine", "ActorTests"),
        ("Engine", "CameraTests"),
        ("Engine", "SceneTests"),
        ("Engine", "ComponentTests"),
        ("Engine", "TickTests"),
        ("Engine", "MovementTests"),
        ("Engine", "SkeletalPoseTests"),
        ("Engine", "InputTests"),
        ("Font", "FontFaceTests"),
        ("Slate", "WidgetTests"),
        ("Slate", "TextBlockTests"),
        ("SlateNullRenderer", "SlateNullRendererTests"),
        ("SlateRhiRenderer", "GlyphCurveDataTests"),
    ];

    // Deep linked worktrees leave little room for MSVC's generated dependency paths.
    private readonly GenerationFixture m_fixture = new(shortPath: true);
    private EvaluatedProject m_project = null!;
    private Installation m_installation = null!;

    public async Task InitializeAsync()
    {
        m_fixture.CopyEngineRuntime();
        m_fixture.Module("Entry", """
            GenerateReflection = true,
            SceneEventContract = "Events.json",
            ManagedReferences = ["libe.Engine", "libe.Slate", "libe.SlateCore"],
            PrivateDependencies = ["libe.ManagedHost", "libe.Engine", "libe.Networking", "libe.NetworkObjects", "libe.Font", "libe.Slate", "libe.SlateNullRenderer", "ThirdParty.NotoSans", "ThirdParty.FreeType"],
            PrivateDefinitions = ["LIBE_TEST_SUITE=1"],
            """);
        m_fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        m_fixture.Targets["Targets/Test.Target.json"]["scriptEntryPoint"] = "libe.Tests.ComponentProbe";
        var entry = Path.Combine(m_fixture.Root, "Source", "Runtime", "Entry", "Private");
        foreach (var (module, name) in Probes)
        {
            File.Copy(Path.Combine(m_fixture.Root, "Source", "Runtime", module, "Tests", name + ".cpp"),
                Path.Combine(entry, name + ".cpp"));
        }
        foreach (var (module, name) in new[]
        {
            ("Font", "GlyphOutlineBuilder.h"),
            ("SlateRhiRenderer", "GlyphCurveData.h"),
        })
        {
            File.Copy(Path.Combine(m_fixture.Root, "Source", "Runtime", module, "Private", name), Path.Combine(entry, name));
        }
        File.WriteAllText(Path.Combine(entry, "ManagedComponents.h"), ManagedComponentFixture.Header);
        var scripts = Path.Combine(Path.GetDirectoryName(entry)!, "Scripts");
        Directory.CreateDirectory(scripts);
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(entry)!, "Events.json"), """
            { "Progress": { "Count": "int", "Ratio": "float", "Ready": "bool" } }
            """);
        File.WriteAllText(Path.Combine(scripts, "ComponentProbe.cs"), ManagedComponentFixture.Script);
        File.WriteAllText(Path.Combine(entry, "Entry.cpp"), GenerateDriver());

        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        // Runtime behavior tests need build inputs, not an IDE generation subprocess.
        var manifest = m_fixture.WriteDefinitions();
        m_project = await EvaluatedProject.LoadAsync(manifest, "Test", platform, architecture);
        m_installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
    }

    internal Task<BuildResult> BuildAsync(BuildConfiguration configuration, TextWriter output) =>
        NativeBuilder.ExecuteAsync(m_project, configuration, "build", "default", null,
            Math.Clamp(System.Environment.ProcessorCount, 1, 4), CancellationToken.None, output);

    internal NativeCommand Command(BuildConfiguration configuration, string[] arguments) => new(
        Path.Combine(m_fixture.Root, "Artifacts", "Bin", "Test", m_project.Platform, m_project.Architecture,
            configuration.ToString(), "test.Entry", m_installation.BinaryName("test.Entry", true)),
        arguments, m_fixture.Root, new Dictionary<string, string>());

    public Task DisposeAsync()
    {
        m_fixture.Dispose();
        return Task.CompletedTask;
    }

    private static string GenerateDriver()
    {
        var source = new StringBuilder("#include \"ManagedHost.h\"\n#include <iostream>\n#include <string_view>\n\n");
        source.AppendLine("extern \"C\" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;");
        foreach (var (_, name) in Probes)
        {
            source.Append("int Run").Append(name)
                .AppendLine(name == "ObjectLifetimeTests" ? "(int argc, char** argv);" : "();");
        }
        source.AppendLine("""

            int main(int argc, char** argv)
            {
                if (argc < 2)
                {
                    std::cerr << "A runtime probe name is required.\n";
                    return 2;
                }

                const std::string_view name(argv[1]);
                if (name == "ManagedComponents")
                {
                    try
                    {
                        const libe::ManagedApplicationDesc desc
                        {
                            .AssemblyName = "test.Entry",
                        };
                        return libe::RunManagedApplication(desc, *LibeGetObjectBindingApi(),
                            +[](void*, const char*) noexcept -> int32_t
                            {
                                return 0;
                            }, nullptr);
                    }
                    catch (const std::exception& error)
                    {
                        std::cerr << error.what() << '\n';
                        return 1;
                    }
                }
            """);
        foreach (var (_, name) in Probes)
        {
            var arguments = name == "ObjectLifetimeTests" ? "argc - 1, argv + 1" : "";
            source.AppendLine($$"""
                    if (name == "{{name}}")
                    {
                        return Run{{name}}({{arguments}});
                    }
                """);
        }
        return source.AppendLine("""
                std::cerr << "Unknown runtime probe: " << name << '\n';
                return 2;
            }
            """).ToString();
    }
}
