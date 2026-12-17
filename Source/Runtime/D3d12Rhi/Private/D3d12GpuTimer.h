#pragma once

#include "RhiGpuProfiler.h"
#pragma push_macro("TEXT")
#undef TEXT
#include <d3d12.h>
#include <wrl/client.h>
#pragma pop_macro("TEXT")
#include <chrono>
#include <memory>
#include <stdexcept>

namespace libe
{
    class D3d12GpuTimer final
    {
    public:
        void Begin(ID3D12Device* device, ID3D12CommandQueue* queue,
            const std::shared_ptr<RhiGpuProfiler>& profiler, uint64_t frameId, RhiFrameTimeline timeline)
        {
            m_profiler = profiler && profiler->IsEnabled() ? profiler : nullptr;
            m_active.fill(false);
            if (m_profiler)
            {
                m_timings = {};
                m_timings.FrameId = frameId;
                m_timings.Timeline = timeline;
                LARGE_INTEGER frequency;
                LARGE_INTEGER now;
                QueryPerformanceFrequency(&frequency);
                QueryPerformanceCounter(&now);
                const auto cpu = RhiFrameTimeline::Now();
                UINT64 qpc = 0;
                m_calibrated = SUCCEEDED(queue->GetClockCalibration(&m_gpuOrigin, &qpc));
                m_cpuOrigin = cpu + static_cast<int64_t>((static_cast<double>(qpc) - now.QuadPart) *
                    1.0e9 / static_cast<double>(frequency.QuadPart));
            }
            if (!m_profiler || m_readback)
            {
                return;
            }

            const D3D12_QUERY_HEAP_DESC queries
            {
                .Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP,
                .Count = static_cast<UINT>(kGpuTimestampCount),
            };
            Check(device->CreateQueryHeap(&queries, IID_PPV_ARGS(&m_queries)));
            Check(queue->GetTimestampFrequency(&m_frequency));
            const D3D12_HEAP_PROPERTIES heap
            {
                .Type = D3D12_HEAP_TYPE_READBACK,
            };
            const D3D12_RESOURCE_DESC buffer
            {
                .Dimension = D3D12_RESOURCE_DIMENSION_BUFFER,
                .Width = kGpuTimestampCount * sizeof(uint64_t),
                .Height = 1,
                .DepthOrArraySize = 1,
                .MipLevels = 1,
                .SampleDesc =
                {
                    .Count = 1,
                },
                .Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
            };
            Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_readback)));
        }

        bool IsRecording() const noexcept
        {
            return m_profiler != nullptr;
        }

        RhiGpuTimings& Sample() noexcept
        {
            return m_timings;
        }

        void Mark(int64_t RhiFrameTimeline::* marker)
        {
            if (m_profiler)
            {
                m_timings.Timeline.*marker = RhiFrameTimeline::Now();
            }
        }

        using Clock = std::chrono::steady_clock;

        Clock::time_point CpuNow() const
        {
            return m_profiler ? Clock::now() : Clock::time_point{};
        }

        void EndCpu(RhiCpuPass pass, Clock::time_point start)
        {
            if (m_profiler)
            {
                m_timings.CpuMilliseconds[CpuPassIndex(pass)] =
                    std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            }
        }

        void RecordDynamicUpload(uint64_t bytes, bool initial, uint32_t edits = 0)
        {
            m_timings.DynamicMeshUploadBytes += bytes;
            m_timings.DynamicMeshComputeEdits += edits;
            m_timings.DynamicMeshInitializations += initial ? 1 : 0;
        }

        void RecordStaticBlas(uint64_t bytes)
        {
            m_timings.StaticMeshBlasInputBytes += bytes;
            ++m_timings.StaticMeshBlasBuilds;
        }

        void RecordDynamicBlas(bool refit)
        {
            if (refit)
            {
                ++m_timings.DynamicMeshBlasRefits;
            }
            else
            {
                ++m_timings.DynamicMeshBlasBuilds;
            }
        }

        void SetRayInstanceCount(uint32_t count)
        {
            m_timings.RayInstanceCount = count;
        }

        void RecordSurfaceUpload(uint64_t bytes, uint64_t staticBytes, uint32_t capacity, RaySurfaceRebuild reason)
        {
            m_timings.RaySurfaceUploadBytes = bytes;
            m_timings.RaySurfaceStaticUploadBytes = staticBytes;
            m_timings.RaySurfaceCapacityRows = capacity;
            m_timings.SurfaceRebuild = reason;
        }

        void Start(ID3D12GraphicsCommandList* commands, RhiGpuPass pass)
        {
            if (m_profiler)
            {
                m_active[GpuPassIndex(pass)] = true;
                commands->EndQuery(m_queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, static_cast<UINT>(GpuPassIndex(pass) * 2));
            }
        }

        void End(ID3D12GraphicsCommandList* commands, RhiGpuPass pass)
        {
            if (m_profiler)
            {
                commands->EndQuery(m_queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP, static_cast<UINT>(GpuPassIndex(pass) * 2 + 1));
            }
        }

        void Resolve(ID3D12GraphicsCommandList* commands)
        {
            if (!m_profiler)
            {
                return;
            }
            for (std::size_t index = 0; index < kGpuPassCount; ++index)
            {
                if (m_active[index])
                {
                    commands->ResolveQueryData(m_queries.Get(), D3D12_QUERY_TYPE_TIMESTAMP,
                        static_cast<UINT>(index * 2), 2, m_readback.Get(), index * 2 * sizeof(uint64_t));
                }
            }
        }

        // Called after the target's existing submission fence; never introduces a GPU wait.
        void Publish()
        {
            if (!m_profiler)
            {
                return;
            }
            const D3D12_RANGE read
            {
                0, kGpuTimestampCount * sizeof(uint64_t),
            };
            void* mapped = nullptr;
            Check(m_readback->Map(0, &read, &mapped));
            const auto* ticks = static_cast<const uint64_t*>(mapped);
            for (std::size_t index = 0; index < kGpuPassCount; ++index)
            {
                if (m_active[index] && ticks[index * 2 + 1] >= ticks[index * 2])
                {
                    m_timings.Milliseconds[index] = double(ticks[index * 2 + 1] - ticks[index * 2]) * 1000.0 / double(m_frequency);
                }
            }
            if (m_calibrated)
            {
                const auto cpuTime = [&](uint64_t tick)
                {
                    return m_cpuOrigin + static_cast<int64_t>((static_cast<double>(tick) - m_gpuOrigin) *
                        1.0e9 / static_cast<double>(m_frequency));
                };
                const auto total = GpuPassIndex(RhiGpuPass::Total) * 2;
                m_timings.Timeline.GpuStart = cpuTime(ticks[total]);
                m_timings.Timeline.GpuEnd = cpuTime(ticks[total + 1]);
            }
            const D3D12_RANGE noWrites
            {
            };
            m_readback->Unmap(0, &noWrites);
            m_profiler->Publish(m_timings);
            m_profiler.reset();
        }

    private:
        static void Check(HRESULT result)
        {
            if (FAILED(result))
            {
                throw std::runtime_error("Cannot create/read D3D12 GPU timestamps.");
            }
        }

        Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_queries;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_readback;
        bool m_calibrated = false;
        UINT64 m_gpuOrigin = 0;
        int64_t m_cpuOrigin = 0;
        UINT64 m_frequency = 0;
        std::shared_ptr<RhiGpuProfiler> m_profiler;
        RhiGpuTimings m_timings;
        std::array<bool, kGpuPassCount> m_active{};
    };
}
