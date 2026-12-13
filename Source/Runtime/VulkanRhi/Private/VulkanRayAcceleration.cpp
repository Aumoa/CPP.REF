#include "VulkanRayAcceleration.h"
#include "PlatformDefines.h"
#include <stdexcept>
#include <string>

namespace libe
{
    namespace
    {
        void Check(VkResult result, const char* operation)
        {
            if (result != VK_SUCCESS)
            {
                throw std::runtime_error(std::string(operation) + " failed (VkResult " + std::to_string(result) + ").");
            }
        }

        template<typename Function>
        Function Load(VkDevice device, const char* name)
        {
            const auto function = reinterpret_cast<Function>(vkGetDeviceProcAddr(device, name));
            if (!function)
            {
                throw std::runtime_error(std::string("Missing Vulkan ray tracing entry point: ") + name);
            }
            return function;
        }
    }

    void VulkanRayFunctions::Initialize(VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device)
    {
        GetProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
            vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties2"));
        GetSizes = Load<PFN_vkGetAccelerationStructureBuildSizesKHR>(device, "vkGetAccelerationStructureBuildSizesKHR");
        Create = Load<PFN_vkCreateAccelerationStructureKHR>(device, "vkCreateAccelerationStructureKHR");
        Destroy = Load<PFN_vkDestroyAccelerationStructureKHR>(device, "vkDestroyAccelerationStructureKHR");
        Build = Load<PFN_vkCmdBuildAccelerationStructuresKHR>(device, "vkCmdBuildAccelerationStructuresKHR");
        GetAddress = Load<PFN_vkGetAccelerationStructureDeviceAddressKHR>(device, "vkGetAccelerationStructureDeviceAddressKHR");
        VkPhysicalDeviceAccelerationStructurePropertiesKHR acceleration
        {
        };
        acceleration.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
        VkPhysicalDeviceProperties2 properties
        {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
            .pNext = &acceleration,
            .properties =
            {
            },
        };
        GetProperties(physicalDevice, &properties);
        ScratchAlignment = acceleration.minAccelerationStructureScratchOffsetAlignment;
    }

    VulkanRayBuffer::~VulkanRayBuffer() noexcept
    {
        vkDestroyBuffer(Device, Buffer, nullptr);
        vkFreeMemory(Device, Memory, nullptr);
    }

    VulkanRayAcceleration::~VulkanRayAcceleration() noexcept
    {
        if (Handle != VK_NULL_HANDLE)
        {
            Destroy(Storage->Device, Handle, nullptr);
        }
    }

    VkDeviceAddress GetVulkanBufferAddress(VkDevice device, VkBuffer buffer)
    {
        const VkBufferDeviceAddressInfo address
        {
            .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
            .pNext = nullptr,
            .buffer = buffer,
        };
#if PLATFORM_ANDROID
        return Load<PFN_vkGetBufferDeviceAddress>(device, "vkGetBufferDeviceAddress")(device, &address);
#else
        return vkGetBufferDeviceAddress(device, &address);
#endif
    }

    std::unique_ptr<VulkanRayBuffer> CreateVulkanRayBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
        VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, bool requiresAddress)
    {
        auto result = std::make_unique<VulkanRayBuffer>(device);
        const VkBufferCreateInfo buffer
        {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .size = size,
            .usage = usage | (requiresAddress ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u),
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
        };
        Check(vkCreateBuffer(device, &buffer, nullptr, &result->Buffer), "Create ray buffer");
        VkMemoryRequirements requirements;
        vkGetBufferMemoryRequirements(device, result->Buffer, &requirements);
        VkPhysicalDeviceMemoryProperties memory;
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memory);
        uint32_t type = 0;
        while (type < memory.memoryTypeCount &&
            ((requirements.memoryTypeBits & (1u << type)) == 0 ||
                (memory.memoryTypes[type].propertyFlags & properties) != properties))
        {
            ++type;
        }
        if (type == memory.memoryTypeCount)
        {
            throw std::runtime_error("No compatible Vulkan ray buffer memory type.");
        }
        const VkMemoryAllocateFlagsInfo flags
        {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
            .pNext = nullptr,
            .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
            .deviceMask = 0,
        };
        const VkMemoryAllocateInfo allocation
        {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .pNext = requiresAddress ? &flags : nullptr,
            .allocationSize = requirements.size,
            .memoryTypeIndex = type,
        };
        Check(vkAllocateMemory(device, &allocation, nullptr, &result->Memory), "Allocate ray buffer memory");
        Check(vkBindBufferMemory(device, result->Buffer, result->Memory, 0), "Bind ray buffer memory");
        if (requiresAddress)
        {
            result->Address = GetVulkanBufferAddress(device, result->Buffer);
        }
        return result;
    }

    std::shared_ptr<VulkanRayAcceleration> PrepareVulkanAcceleration(const VulkanRayFunctions& ray, VkDevice device,
        VkPhysicalDevice physicalDevice, VkAccelerationStructureTypeKHR type,
        const VkAccelerationStructureGeometryKHR& geometry, uint32_t primitiveCount,
        VkAccelerationStructureBuildGeometryInfoKHR& build, std::unique_ptr<VulkanRayBuffer>& scratch, bool allowUpdate,
        const std::shared_ptr<VulkanRayAcceleration>& previous)
    {
        build = VkAccelerationStructureBuildGeometryInfoKHR
        {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
            .pNext = nullptr,
            .type = type,
            .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
                (allowUpdate ? VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR : 0u),
            .mode = previous ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
            .srcAccelerationStructure = previous ? previous->Handle : VK_NULL_HANDLE,
            .dstAccelerationStructure = VK_NULL_HANDLE,
            .geometryCount = 1,
            .pGeometries = &geometry,
            .ppGeometries = nullptr,
            .scratchData =
            {
            },
        };
        const auto padding = ray.ScratchAlignment - 1;
        auto result = previous;
        if (!result)
        {
            VkAccelerationStructureBuildSizesInfoKHR sizes
            {
                .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR,
                .pNext = nullptr,
                .accelerationStructureSize = 0,
                .updateScratchSize = 0,
                .buildScratchSize = 0,
            };
            ray.GetSizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, &primitiveCount, &sizes);

            result = std::make_shared<VulkanRayAcceleration>();
            result->Storage = CreateVulkanRayBuffer(device, physicalDevice, sizes.accelerationStructureSize,
                VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            result->Destroy = ray.Destroy;
            const VkAccelerationStructureCreateInfoKHR desc
            {
                .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
                .pNext = nullptr,
                .createFlags = 0,
                .buffer = result->Storage->Buffer,
                .offset = 0,
                .size = sizes.accelerationStructureSize,
                .type = type,
                .deviceAddress = 0,
            };
            Check(ray.Create(device, &desc, nullptr, &result->Handle), "Create acceleration structure");
            const VkAccelerationStructureDeviceAddressInfoKHR address
            {
                .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
                .pNext = nullptr,
                .accelerationStructure = result->Handle,
            };
            result->Address = ray.GetAddress(device, &address);
            scratch = CreateVulkanRayBuffer(device, physicalDevice, sizes.buildScratchSize + padding,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            build.scratchData.deviceAddress = (scratch->Address + padding) & ~padding;
            if (allowUpdate && sizes.updateScratchSize != 0)
            {
                result->UpdateScratch = CreateVulkanRayBuffer(device, physicalDevice, sizes.updateScratchSize + padding,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            }
        }
        else if (result->UpdateScratch)
        {
            build.scratchData.deviceAddress = (result->UpdateScratch->Address + padding) & ~padding;
        }

        build.dstAccelerationStructure = result->Handle;
        return result;
    }
}
