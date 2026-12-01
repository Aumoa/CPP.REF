#pragma once

#include "RhiGpuProfiler.h"
#import <Metal/Metal.h>
#include <memory>

namespace libe
{
    class MetalGpuTimer final
    {
    public:
        ~MetalGpuTimer() noexcept
        {
            [m_samples release];
        }

        void Begin(id<MTLDevice> device, const std::shared_ptr<RhiGpuProfiler>& profiler)
        {
            m_profiler = profiler && profiler->IsEnabled() ? profiler : nullptr;
            m_active.fill(false);
            if (!m_profiler || m_initialized)
            {
                return;
            }
            m_initialized = true;
            if (![device supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary])
            {
                return;
            }
            for (id<MTLCounterSet> counters in device.counterSets)
            {
                if ([counters.name isEqualToString:MTLCommonCounterSetTimestamp])
                {
                    MTLCounterSampleBufferDescriptor* desc = [[[MTLCounterSampleBufferDescriptor alloc] init] autorelease];
                    desc.counterSet = counters;
                    desc.storageMode = MTLStorageModeShared;
                    // Total uses command-buffer timing, so it needs no counter slots.
                    desc.sampleCount = GpuPassIndex(RhiGpuPass::Total) * 2;
                    NSError* error = nil;
                    m_samples = [device newCounterSampleBufferWithDescriptor:desc error:&error];
                    break;
                }
            }
        }

        void Attach(MTLRenderPassDescriptor* desc, RhiGpuPass pass, bool begin = true, bool end = true)
        {
            if (!m_profiler || m_samples == nil)
            {
                return;
            }
            const auto first = GpuPassIndex(pass) * 2;
            auto* sample = desc.sampleBufferAttachments[0];
            sample.sampleBuffer = m_samples;
            sample.startOfVertexSampleIndex = begin ? first : MTLCounterDontSample;
            sample.endOfVertexSampleIndex = MTLCounterDontSample;
            sample.startOfFragmentSampleIndex = MTLCounterDontSample;
            sample.endOfFragmentSampleIndex = end ? first + 1 : MTLCounterDontSample;
            m_active[GpuPassIndex(pass)] = true;
        }

        void Attach(MTLComputePassDescriptor* desc, RhiGpuPass pass)
        {
            if (!m_profiler || m_samples == nil)
            {
                return;
            }
            const auto first = GpuPassIndex(pass) * 2;
            auto* sample = desc.sampleBufferAttachments[0];
            sample.sampleBuffer = m_samples;
            sample.startOfEncoderSampleIndex = first;
            sample.endOfEncoderSampleIndex = first + 1;
            m_active[GpuPassIndex(pass)] = true;
        }

        // Counter resolution follows the existing command-buffer completion wait.
        void Publish(id<MTLCommandBuffer> buffer)
        {
            if (!m_profiler)
            {
                return;
            }
            RhiGpuTimings timings;
            timings.IsSupported = m_samples != nil;
            for (std::size_t index = 0; index < kGpuPassCount; ++index)
            {
                if (!m_active[index])
                {
                    continue;
                }
                NSData* resolved = [m_samples resolveCounterRange:NSMakeRange(index * 2, 2)];
                if (resolved.length < 2 * sizeof(MTLCounterResultTimestamp))
                {
                    continue;
                }
                const auto* ticks = static_cast<const MTLCounterResultTimestamp*>(resolved.bytes);
                if (ticks[0].timestamp != MTLCounterErrorValue && ticks[1].timestamp != MTLCounterErrorValue &&
                    ticks[1].timestamp >= ticks[0].timestamp)
                {
                    timings.Milliseconds[index] = double(ticks[1].timestamp - ticks[0].timestamp) * 1e-6;
                }
            }
            // Command-buffer timestamps cover overlapping encoders and the final readback blit.
            if (buffer.GPUStartTime > 0 && buffer.GPUEndTime >= buffer.GPUStartTime)
            {
                timings.Milliseconds[GpuPassIndex(RhiGpuPass::Total)] =
                    (buffer.GPUEndTime - buffer.GPUStartTime) * 1000.0;
            }
            m_profiler->Publish(timings);
            m_profiler.reset();
        }

    private:
        id<MTLCounterSampleBuffer> m_samples = nil;
        bool m_initialized = false;
        std::shared_ptr<RhiGpuProfiler> m_profiler;
        std::array<bool, kGpuPassCount> m_active{};
    };
}
