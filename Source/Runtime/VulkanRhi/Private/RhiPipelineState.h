#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

#include <string>

namespace libe
{
    struct RhiPipeline::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        VkDescriptorSetLayout TextureLayout = VK_NULL_HANDLE;
        VkFormat Format = VK_FORMAT_UNDEFINED;

        ~State() noexcept
        {
            if (Device && Device->Device != VK_NULL_HANDLE)
            {
                vkDeviceWaitIdle(Device->Device);
                vkDestroyPipeline(Device->Device, Pipeline, nullptr);
                vkDestroyBuffer(Device->Device, VertexBuffer, nullptr);
                vkFreeMemory(Device->Device, VertexMemory, nullptr);
                vkDestroyShaderModule(Device->Device, VertexShader, nullptr);
                vkDestroyShaderModule(Device->Device, PixelShader, nullptr);
                vkDestroyPipelineLayout(Device->Device, Layout, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, TextureLayout, nullptr);
            }
        }

        VkPipeline Pipeline = VK_NULL_HANDLE;
        VkPipelineLayout Layout = VK_NULL_HANDLE;
        VkShaderModule VertexShader = VK_NULL_HANDLE;
        VkShaderModule PixelShader = VK_NULL_HANDLE;
        VkBuffer VertexBuffer = VK_NULL_HANDLE;
        VkDeviceMemory VertexMemory = VK_NULL_HANDLE;
        std::string VertexEntry;
        std::string PixelEntry;
        bool HasVertices = false;
        bool UsesVertexNormal = false;
        bool AlphaBlend = false;
        bool DepthTest = false;
    };

}
