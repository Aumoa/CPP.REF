#pragma once

#include <vulkan/vulkan.h>
#include <memory>

namespace libe
{
    struct VulkanRayFunctions
    {
        PFN_vkGetPhysicalDeviceProperties2 GetProperties = nullptr;
        PFN_vkGetAccelerationStructureBuildSizesKHR GetSizes = nullptr;
        PFN_vkCreateAccelerationStructureKHR Create = nullptr;
        PFN_vkDestroyAccelerationStructureKHR Destroy = nullptr;
        PFN_vkCmdBuildAccelerationStructuresKHR Build = nullptr;
        PFN_vkGetAccelerationStructureDeviceAddressKHR GetAddress = nullptr;
        VkDeviceSize ScratchAlignment = 1;

        void Initialize(VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device);
    };

    struct VulkanRayBuffer
    {
        VkDevice Device = VK_NULL_HANDLE;
        VkBuffer Buffer = VK_NULL_HANDLE;
        VkDeviceMemory Memory = VK_NULL_HANDLE;
        VkDeviceAddress Address = 0;
        ~VulkanRayBuffer() noexcept;
    };

    struct VulkanRayAcceleration
    {
        std::unique_ptr<VulkanRayBuffer> Storage;
        std::unique_ptr<VulkanRayBuffer> UpdateScratch;
        PFN_vkDestroyAccelerationStructureKHR Destroy = nullptr;
        VkAccelerationStructureKHR Handle = VK_NULL_HANDLE;
        VkDeviceAddress Address = 0;
        ~VulkanRayAcceleration() noexcept;
    };

    VkDeviceAddress GetVulkanBufferAddress(VkDevice device, VkBuffer buffer);
    std::unique_ptr<VulkanRayBuffer> CreateVulkanRayBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
        VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, bool requiresAddress = true);

    std::shared_ptr<VulkanRayAcceleration> PrepareVulkanAcceleration(const VulkanRayFunctions& ray, VkDevice device,
        VkPhysicalDevice physicalDevice, VkAccelerationStructureTypeKHR type,
        const VkAccelerationStructureGeometryKHR& geometry, uint32_t primitiveCount,
        VkAccelerationStructureBuildGeometryInfoKHR& build, std::unique_ptr<VulkanRayBuffer>& scratch,
        bool allowUpdate = false,
        const std::shared_ptr<VulkanRayAcceleration>& previous = nullptr);
}
