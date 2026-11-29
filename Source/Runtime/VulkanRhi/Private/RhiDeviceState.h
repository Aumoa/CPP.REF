#pragma once

#include "RhiDevice.h"
#include "VulkanRayAcceleration.h"
#include <vulkan/vulkan.h>

namespace libe
{
    struct RhiDevice::State
    {
        VkInstance Instance = VK_NULL_HANDLE;
        VkPhysicalDevice PhysicalDevice = VK_NULL_HANDLE;
        VkSurfaceKHR Surface = VK_NULL_HANDLE;
        VkDevice Device = VK_NULL_HANDLE;
        VkQueue GraphicsQueue = VK_NULL_HANDLE;
        uint32_t GraphicsFamily = 0;
        VulkanRayFunctions Ray;
        PFN_vkCreateRayTracingPipelinesKHR CreateRayPipelines = nullptr;
        PFN_vkGetRayTracingShaderGroupHandlesKHR GetRayShaderGroupHandles = nullptr;
        PFN_vkCmdTraceRaysKHR TraceRays = nullptr;
        bool SupportsRayQuery = false;
        bool SupportsRayDispatch = false;

        ~State() noexcept
        {
            if (Device != VK_NULL_HANDLE)
            {
                vkDeviceWaitIdle(Device);
                vkDestroyDevice(Device, nullptr);
            }

            if (Surface != VK_NULL_HANDLE)
            {
                vkDestroySurfaceKHR(Instance, Surface, nullptr);
            }

            if (Instance != VK_NULL_HANDLE)
            {
                vkDestroyInstance(Instance, nullptr);
            }
        }
    };
}
