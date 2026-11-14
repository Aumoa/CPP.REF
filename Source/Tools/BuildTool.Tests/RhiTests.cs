using System.Text.Json.Nodes;
using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class RhiTests(ITestOutputHelper output)
{
    [Theory]
    [InlineData("Windows", "libe.D3d12Rhi", "libe.VulkanRhi", "d3d12.lib")]
    [InlineData("Linux", "libe.VulkanRhi", "libe.D3d12Rhi", "vulkan")]
    public async Task EngineSelectsOneGraphicsBackend(string platform, string expected, string excluded, string library)
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Engine\"],");
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var plan = JsonNode.Parse(File.ReadAllText(Path.Combine(fixture.Root,
            "Artifacts", "Projects", "Test", platform, "x64", "Debug", "build-plan.json")))!;
        var modules = plan["Modules"]!.AsArray();
        Assert.Contains(modules, module => module!["Id"]!.GetValue<string>() == "libe.Rhi");
        Assert.DoesNotContain(modules, module => module!["Id"]!.GetValue<string>() == excluded);
        var backend = modules.Single(module => module!["Id"]!.GetValue<string>() == expected)!;
        Assert.Contains(library, backend["SystemLibraries"]!.AsArray().Select(item => item!.GetValue<string>()));
    }

    [Fact]
    [Trait("Category", "Graphics")]
    public async Task HostDeviceSupportsInitializationShutdownAndReinitialization()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        var backend = OperatingSystem.IsWindows() ? "libe.D3d12Rhi" : "libe.VulkanRhi";
        fixture.Module("Entry", $"PrivateDependencies = [\"libe.Rhi\", \"{backend}\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), """
            #include <RhiDevice.h>
            #include <RhiSwapchain.h>
            #include <iostream>
            #include <stdexcept>

            void Require(bool condition)
            {
                if (!condition)
                {
                    throw std::runtime_error("RHI lifecycle check failed.");
                }
            }

            void RequireNoInfo(const libe::RhiDevice& device)
            {
                try
                {
                    (void)device.GetInfo();
                }
                catch (const std::logic_error&)
                {
                    return;
                }

                throw std::runtime_error("Uninitialized device returned adapter information.");
            }

            int main()
            {
                try
                {
                    libe::RhiDevice device;
                    Require(!device.IsInitialized());
                    RequireNoInfo(device);
                    libe::RhiSwapchain swapchain;
                    swapchain.Shutdown();
                    bool rejectedSwapchain = false;
                    try
                    {
                        swapchain.Initialize(device);
                    }
                    catch (const std::logic_error&)
                    {
                        rejectedSwapchain = true;
                    }

                    Require(rejectedSwapchain);
                    device.Shutdown();
                    for (int iteration = 0; iteration < 2; ++iteration)
                    {
                        device.Initialize();
                        Require(device.IsInitialized());
                        const auto& info = device.GetInfo();
                        Require(!info.m_adapterName.empty());
                        rejectedSwapchain = false;
                        try
                        {
                            swapchain.Initialize(device);
                        }
                        catch (const std::logic_error&)
                        {
                            rejectedSwapchain = true;
                        }

                        Require(rejectedSwapchain); // A headless device has no presentation surface.
            #if defined(_WIN32)
                        Require(info.m_api == libe::GraphicsApi::Direct3D12);
            #else
                        Require(info.m_api == libe::GraphicsApi::Vulkan);
            #endif
                        std::cout << info.m_adapterName << "; software=" << info.m_isSoftwareAdapter << '\n';
                        bool rejected = false;
                        try
                        {
                            device.Initialize();
                        }
                        catch (const std::logic_error&)
                        {
                            rejected = true;
                        }

                        Require(rejected && device.IsInitialized());
                        device.Shutdown();
                        device.Shutdown();
                        Require(!device.IsInitialized());
                        RequireNoInfo(device);
                    }

                    // Also exercise automatic destruction of a live device.
                    device.Initialize();
                    return 0;
                }
                catch (const std::exception& exception)
                {
                    std::cerr << exception.what() << '\n';
                    return 1;
                }
            }
            """);
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", "Debug", "test.Entry",
            installation.BinaryName("test.Entry", true));
        var diagnostics = await new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);
        Assert.False(string.IsNullOrWhiteSpace(diagnostics));
        output.WriteLine(diagnostics);
    }
}
