#include "PlatformApplication.h"
#include "RhiDevice.h"
#include "RhiPipeline.h"
#include "RhiSwapchain.h"
#include "TestVertex.h"
#include "TestPixel.h"
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace
{
    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Pipeline lifetime check failed.");
        }
    }
}

int main()
{
    try
    {
        libe::PlatformApplication application;
        application.OpenWindow(libe::WindowDesc());
        libe::RhiDevice device;
        device.Initialize(application.GetWindowSurface());
        libe::RhiSwapchain swapchain;
        swapchain.Initialize(device);
        const libe::RhiPipelineDesc desc
        {
            .VertexShader = std::as_bytes(std::span(libe::shaders::kTestVertex)),
            .PixelShader = std::as_bytes(std::span(libe::shaders::kTestPixel)),
        };
        auto pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(device, desc);
        std::weak_ptr<libe::RhiPipeline> weak = pipeline;
        swapchain.BeginFrame(1280, 720, { 0.0f, 0.0f, 0.0f, 1.0f });
        libe::RhiDrawCommand draw
        {
            .Pipeline = pipeline,
            .Constants = {},
            .ConstantCount = 8,
            .VertexCount = 3,
            .Viewport = { .Width = 1280, .Height = 720 },
        };
        swapchain.Draw(draw);
        pipeline.reset();
        draw.Pipeline.reset();
        Require(!weak.expired());
        swapchain.Present();
        Require(weak.expired());

        pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(device, desc);
        weak = pipeline;
        swapchain.BeginFrame(1280, 720, { 0.0f, 0.0f, 0.0f, 1.0f });
        draw.Pipeline = pipeline;
        swapchain.Draw(draw);
        pipeline.reset();
        draw.Pipeline.reset();
        swapchain.CancelFrame();
        Require(weak.expired());

        pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(device, desc);
        swapchain.Shutdown();
        swapchain.Initialize(device);
        swapchain.BeginFrame(1280, 720, { 0.0f, 0.0f, 0.0f, 1.0f });
        draw.Pipeline = pipeline;
        swapchain.Draw(draw);
        swapchain.Present();
        draw.Pipeline.reset();
        pipeline.reset();

        libe::RhiDevice other;
        other.Initialize();
        pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(other, desc);
        swapchain.BeginFrame(1280, 720, { 0.0f, 0.0f, 0.0f, 1.0f });
        draw.Pipeline = pipeline;
        bool rejected = false;
        try
        {
            swapchain.Draw(draw);
        }
        catch (const std::logic_error&)
        {
            rejected = true;
        }
        Require(rejected);
        swapchain.CancelFrame();
        other.Shutdown();
        draw.Pipeline.reset();
        pipeline.reset();
        swapchain.Shutdown();
        device.Shutdown();
        application.CloseWindow();
        std::cout << "Pipeline lifetime checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
