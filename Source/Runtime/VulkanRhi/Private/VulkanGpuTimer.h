#pragma once

#include "RhiGpuProfiler.h"
#include <vulkan/vulkan.h>
#include <memory>
#include <stdexcept>
#include <vector>

namespace libe
{
    class VulkanGpuTimer final
    {
    public:
        ~VulkanGpuTimer() noexcept
        {
            if (m_pool != VK_NULL_HANDLE)
            {
                vkDestroyQueryPool(m_device, m_pool, nullptr);
            }
        }

        // The target has already waited for the previous submission before reuse.
        void Begin(VkPhysicalDevice physical, VkDevice device, uint32_t family, VkCommandBuffer commands,
            const std::shared_ptr<RhiGpuProfiler>& profiler)
        {
            Publish();
            m_submitted = false;
            m_profiler = profiler && profiler->IsEnabled() ? profiler : nullptr;
            m_active.fill(false);
            if (!m_profiler)
            {
                return;
            }
            if (!m_initialized)
            {
                uint32_t count = 0;
                vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
                std::vector<VkQueueFamilyProperties> families(count);
                vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
                m_validBits = families[family].timestampValidBits;
                VkPhysicalDeviceProperties properties;
                vkGetPhysicalDeviceProperties(physical, &properties);
                m_period = properties.limits.timestampPeriod;
                m_device = device;
                if (m_validBits != 0 && m_period > 0)
                {
                    const VkQueryPoolCreateInfo info
                    {
                        .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                        .pNext = nullptr,
                        .flags = 0,
                        .queryType = VK_QUERY_TYPE_TIMESTAMP,
                        .queryCount = static_cast<uint32_t>(kGpuTimestampCount),
                        .pipelineStatistics = 0,
                    };
                    if (vkCreateQueryPool(device, &info, nullptr, &m_pool) != VK_SUCCESS)
                    {
                        throw std::runtime_error("Cannot allocate Vulkan GPU timestamps.");
                    }
                }
                m_initialized = true;
            }
            if (m_pool != VK_NULL_HANDLE)
            {
                vkCmdResetQueryPool(commands, m_pool, 0, static_cast<uint32_t>(kGpuTimestampCount));
            }
        }

        void Start(VkCommandBuffer commands, RhiGpuPass pass)
        {
            if (m_profiler && m_pool != VK_NULL_HANDLE)
            {
                m_active[GpuPassIndex(pass)] = true;
                const auto stage = pass == RhiGpuPass::Total ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT :
                    VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
                vkCmdWriteTimestamp(commands, stage, m_pool,
                    static_cast<uint32_t>(GpuPassIndex(pass) * 2));
            }
        }

        void End(VkCommandBuffer commands, RhiGpuPass pass)
        {
            if (m_profiler && m_pool != VK_NULL_HANDLE)
            {
                vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_pool,
                    static_cast<uint32_t>(GpuPassIndex(pass) * 2 + 1));
            }
        }

        // No WAIT flag: completion comes from the target's existing fence.
        void MarkSubmitted() noexcept
        {
            m_submitted = true;
        }

        void Publish()
        {
            if (!m_profiler || !m_submitted)
            {
                return;
            }
            RhiGpuTimings timings;
            timings.IsSupported = m_pool != VK_NULL_HANDLE;
            const auto mask = m_validBits == 64 ? ~uint64_t(0) : ((uint64_t(1) << m_validBits) - 1);
            for (std::size_t index = 0; index < kGpuPassCount; ++index)
            {
                if (!m_active[index])
                {
                    continue;
                }
                std::array<uint64_t, 2> ticks{};
                const auto result = vkGetQueryPoolResults(m_device, m_pool, static_cast<uint32_t>(index * 2), 2,
                    sizeof(ticks), ticks.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
                if (result == VK_SUCCESS)
                {
                    timings.Milliseconds[index] = double((ticks[1] - ticks[0]) & mask) * double(m_period) * 1e-6;
                }
                else if (result != VK_NOT_READY)
                {
                    throw std::runtime_error("Cannot read Vulkan GPU timestamps.");
                }
            }
            m_profiler->Publish(timings);
            m_profiler.reset();
        }

    private:
        VkDevice m_device = VK_NULL_HANDLE;
        VkQueryPool m_pool = VK_NULL_HANDLE;
        bool m_initialized = false;
        bool m_submitted = false;
        uint32_t m_validBits = 0;
        float m_period = 0;
        std::shared_ptr<RhiGpuProfiler> m_profiler;
        std::array<bool, kGpuPassCount> m_active{};
    };
}
