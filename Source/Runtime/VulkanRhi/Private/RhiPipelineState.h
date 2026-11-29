#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

#include <string>

namespace libe
{
    inline constexpr VkDescriptorSetLayoutBinding kDepthMapBindings[]
    {
        {
            0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
        },
        {
            2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
        },
    };

    inline constexpr VkDescriptorSetLayoutBinding kGBufferBinding
    {
        0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
    };
    inline constexpr VkDescriptorSetLayoutBinding kRaySceneBindings[]
    {
        {
            0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
        },
        {
            1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
        },
    };
    inline constexpr VkFormat kGBufferFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
    inline constexpr VkFormat kSceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    inline constexpr VkFormat kDepthHierarchyFormat = VK_FORMAT_R32G32_SFLOAT;
    inline constexpr VkFormat kRayVisibilityFormat = VK_FORMAT_R16G16_SFLOAT;

    struct RhiPipeline::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        VkDescriptorSetLayout TextureLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout GBufferLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout SceneInputLayout = VK_NULL_HANDLE;
        std::shared_ptr<VulkanRayAcceleration> RayGeometry;
        std::shared_ptr<const RhiPipeline> GeometrySource;
        // The pass kind is fixed by the pipeline description. Compatible passes reuse the same handle.
        void Prepare(VkFormat format, VkRenderPass renderPass);

        VkFormat Format = VK_FORMAT_UNDEFINED;

        ~State() noexcept
        {
            if (Device && Device->Device != VK_NULL_HANDLE)
            {
                vkDeviceWaitIdle(Device->Device);
                vkDestroyPipeline(Device->Device, Pipeline, nullptr);
                if (!GeometrySource)
                {
                    vkDestroyBuffer(Device->Device, VertexBuffer, nullptr);
                    vkFreeMemory(Device->Device, VertexMemory, nullptr);
                }
                vkDestroyShaderModule(Device->Device, VertexShader, nullptr);
                vkDestroyShaderModule(Device->Device, PixelShader, nullptr);
                vkDestroyPipelineLayout(Device->Device, Layout, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, TextureLayout, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, GBufferLayout, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, SceneInputLayout, nullptr);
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
        bool DepthOnly = false;
    };

}
