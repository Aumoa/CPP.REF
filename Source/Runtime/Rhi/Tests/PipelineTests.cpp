#include "RhiDevice.h"
#include "RhiOffscreenTarget.h"
#include "RhiPipeline.h"
#include "TestVertex.generated.h"
#include "TestPixel.generated.h"
#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace
{
    constexpr uint32_t kExtent = 32;
    constexpr std::array<float, 4> kClearColor
    {
        0.0f, 0.0f, 0.0f, 1.0f,
    };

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
        libe::RhiDevice device;
        device.Initialize();
        libe::RhiOffscreenTarget target;
        target.Initialize(device);
        const libe::RhiPipelineDesc desc
        {
            .VertexShader = std::as_bytes(std::span(libe::shaders::kTestVertex)),
            .PixelShader = std::as_bytes(std::span(libe::shaders::kTestPixel)),
        };
        auto pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(device, desc);
        std::weak_ptr<libe::RhiPipeline> weak = pipeline;
        target.BeginFrame(kExtent, kExtent, kClearColor);
        libe::RhiDrawCommand draw
        {
            .Pipeline = pipeline,
            .Constants = {},
            .ConstantCount = 8,
            .VertexCount = 3,
            .Viewport =
            {
                .Width = kExtent,
                .Height = kExtent,
            },
        };
        target.Draw(draw);
        pipeline.reset();
        draw.Pipeline.reset();
        Require(!weak.expired());
        (void)target.ReadPixels();
        Require(weak.expired());

        pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(device, desc);
        weak = pipeline;
        target.BeginFrame(kExtent, kExtent, kClearColor);
        draw.Pipeline = pipeline;
        target.Draw(draw);
        pipeline.reset();
        draw.Pipeline.reset();
        target.CancelFrame();
        Require(weak.expired());

        pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(device, desc);
        target.Shutdown();
        target.Initialize(device);
        target.BeginFrame(kExtent, kExtent, kClearColor);
        draw.Pipeline = pipeline;
        target.Draw(draw);
        (void)target.ReadPixels();
        draw.Pipeline.reset();
        pipeline.reset();

        libe::RhiDevice other;
        other.Initialize();
        pipeline = std::make_shared<libe::RhiPipeline>();
        pipeline->Initialize(other, desc);
        target.BeginFrame(kExtent, kExtent, kClearColor);
        draw.Pipeline = pipeline;
        bool rejected = false;
        try
        {
            target.Draw(draw);
        }
        catch (const std::logic_error&)
        {
            rejected = true;
        }
        Require(rejected);
        target.CancelFrame();
        other.Shutdown();
        draw.Pipeline.reset();
        pipeline.reset();
        target.Shutdown();
        device.Shutdown();
        std::cout << "Pipeline lifetime checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
