#pragma once

#include "RhiPipeline.h"
#include "RhiDeviceState.h"

#include <string>

namespace libe
{

    inline constexpr VkDescriptorSetLayoutBinding kGBufferBinding
    {
        0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
    };
    inline constexpr VkDescriptorSetLayoutBinding kSurfaceGBufferBindings[]
    {
        kGBufferBinding,
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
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
    inline constexpr VkDescriptorSetLayoutBinding kRayDispatchBindings[]
    {
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR, nullptr},
        {1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_ANY_HIT_BIT_KHR, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR, nullptr},
        {4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR, nullptr},
        {5, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR, nullptr},
        {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_RAYGEN_BIT_KHR, nullptr},
    };
    inline constexpr VkFormat kRayDispatchFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
    inline constexpr VkFormat kGBufferFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
    inline constexpr VkFormat kRayVisibilityFormat = VK_FORMAT_R16G16_SFLOAT;

    struct RhiPipeline::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        VkSampler TextureSampler = VK_NULL_HANDLE;
        VkDescriptorPool TexturePool = VK_NULL_HANDLE;
        VkDescriptorSet TextureSet = VK_NULL_HANDLE;
        VkDescriptorSetLayout TextureLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout GBufferLayout = VK_NULL_HANDLE;
        VkDescriptorSetLayout SceneInputLayout = VK_NULL_HANDLE;
        std::shared_ptr<VulkanRayAcceleration> RayGeometry;
        bool RayGeometryDirty = false;
        std::shared_ptr<const RhiPipeline> GeometrySource;
        std::unique_ptr<VulkanRayBuffer> SkinVertices;
        std::unique_ptr<VulkanRayBuffer> SkinSourceUpload;
        std::unique_ptr<VulkanRayBuffer> SkinPalette;
        std::unique_ptr<VulkanRayBuffer> SkinOutput;
        VkShaderModule SkinningShader = VK_NULL_HANDLE;
        VkPipelineLayout SkinningLayout = VK_NULL_HANDLE;
        VkPipeline SkinningPipeline = VK_NULL_HANDLE;
        VkDescriptorSetLayout SkinningSetLayout = VK_NULL_HANDLE;
        VkDescriptorPool SkinningPool = VK_NULL_HANDLE;
        VkDescriptorSet SkinningSet = VK_NULL_HANDLE;
        uint64_t SkinRevision = 0;
        // The pass kind is fixed by the pipeline description. Compatible passes reuse the same handle.
        void Prepare(VkFormat format, VkRenderPass renderPass);
        void InitializeRayDispatch(const RhiPipelineDesc& desc);
        void InitializeSkinning(const RhiSkinningDesc& desc);
        std::unique_ptr<VulkanRayBuffer> ShaderTable;
        std::array<VkStridedDeviceAddressRegionKHR, 3> ShaderTableRegions;
        uint32_t MaxRayDispatchInvocations = 0;

        VkFormat Format = VK_FORMAT_UNDEFINED;
        VkRenderPass PreparedPass = VK_NULL_HANDLE;

        ~State() noexcept
        {
            if (Device && Device->Device != VK_NULL_HANDLE)
            {
                vkDeviceWaitIdle(Device->Device);
                vkDestroyPipeline(Device->Device, Pipeline, nullptr);
                if (!GeometrySource && !SkinOutput)
                {
                    vkDestroyBuffer(Device->Device, VertexBuffer, nullptr);
                    vkFreeMemory(Device->Device, VertexMemory, nullptr);
                }
                vkDestroyShaderModule(Device->Device, VertexShader, nullptr);
                vkDestroyShaderModule(Device->Device, PixelShader, nullptr);
                vkDestroyDescriptorPool(Device->Device, TexturePool, nullptr);
                vkDestroySampler(Device->Device, TextureSampler, nullptr);
                vkDestroyPipelineLayout(Device->Device, Layout, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, TextureLayout, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, GBufferLayout, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, SceneInputLayout, nullptr);
                vkDestroyPipeline(Device->Device, SkinningPipeline, nullptr);
                vkDestroyPipelineLayout(Device->Device, SkinningLayout, nullptr);
                vkDestroyDescriptorPool(Device->Device, SkinningPool, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, SkinningSetLayout, nullptr);
                vkDestroyShaderModule(Device->Device, SkinningShader, nullptr);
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
        bool DepthOnly = false;
        bool HasVertices = false;
        bool UsesVertexNormal = false;
        bool AlphaBlend = false;
        bool DepthTest = false;
    };

}
