using System.Diagnostics;
using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class ObjectLifetimeTests
{
    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task NativeHandlesPreserveLifetimeAndRejectResurrection(BuildConfiguration configuration)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.CoreObject\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "CoreObject", "Tests", "ObjectLifetimeTests.cpp"),
            Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), overwrite: true);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, configuration, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", configuration.ToString(), "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        Assert.Contains("Object reference lifetime checks passed.", diagnostics);

        // Thread affinity is diagnosed in Debug; Release keeps it as a precondition.
        if (configuration != BuildConfiguration.Debug)
        {
            return;
        }

        foreach (var mode in new[]
        {
            "--foreign-access", "--foreign-release", "--foreign-lock",
            "--foreign-ref-access", "--foreign-ref-copy",
        })
        {
            var start = new ProcessStartInfo(binary)
            {
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                WorkingDirectory = fixture.Root,
            };
            start.ArgumentList.Add(mode);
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
                throw new TimeoutException($"Owner-thread contract probe timed out: {mode}");
            }
            Assert.True(process.ExitCode == 91, $"{mode}: {process.ExitCode}\n{await stdout}\n{await stderr}");
        }
    }
}
