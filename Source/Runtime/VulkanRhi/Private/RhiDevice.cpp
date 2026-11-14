#include "RhiDeviceState.h"

#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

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

        template<typename Element, typename Enumerate>
        std::vector<Element> EnumerateValues(Enumerate enumerate, const char* operation)
        {
            for (;;)
            {
                uint32_t count = 0;
                Check(enumerate(&count, nullptr), operation);
                std::vector<Element> values(count);
                auto result = enumerate(&count, values.data());
                if (result == VK_INCOMPLETE)
                {
                    continue;
                }

                Check(result, operation);
                values.resize(count);
                return values;
            }
        }

        bool HasExtension(const std::vector<VkExtensionProperties>& extensions, const char* name)
        {
            return std::ranges::any_of(extensions, [name](const auto& extension)
            {
                return std::strcmp(extension.extensionName, name) == 0;
            });
        }
    }

    RhiDevice::RhiDevice() noexcept = default;
    RhiDevice::~RhiDevice() noexcept = default;

    void RhiDevice::Initialize(const WindowSurface& surface)
    {
        if (IsInitialized())
        {
            throw std::logic_error("RHI device is already initialized.");
        }

        uint32_t version = VK_API_VERSION_1_0;
        auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
        if (enumerateVersion != nullptr)
        {
            Check(enumerateVersion(&version), "vkEnumerateInstanceVersion");
        }

        if (version < VK_API_VERSION_1_1)
        {
            throw std::runtime_error("RHI requires a Vulkan 1.1 or newer loader.");
        }

        const auto extensions = EnumerateValues<VkExtensionProperties>([](auto count, auto data)
        {
            return vkEnumerateInstanceExtensionProperties(nullptr, count, data);
        }, "vkEnumerateInstanceExtensionProperties");
        std::vector<const char*> instanceExtensions;
        VkInstanceCreateFlags flags = 0;
        if (HasExtension(extensions, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
        {
            instanceExtensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }

        if (surface.m_system != WindowSystem::Unknown)
        {
#if defined(VK_USE_PLATFORM_XLIB_KHR)
            if (surface.m_system != WindowSystem::Xlib || surface.m_display == nullptr || surface.m_window == 0)
            {
                throw std::invalid_argument("Vulkan requires an Xlib window surface on this platform.");
            }

            constexpr const char* kSurfaceExtensions[]
            {
                VK_KHR_SURFACE_EXTENSION_NAME,
                VK_KHR_XLIB_SURFACE_EXTENSION_NAME,
            };
            for (const auto* extension : kSurfaceExtensions)
            {
                if (!HasExtension(extensions, extension))
                {
                    throw std::runtime_error(std::string("Missing Vulkan instance extension: ") + extension);
                }

                instanceExtensions.push_back(extension);
            }
#else
            throw std::runtime_error("No Vulkan window-surface backend is implemented for this platform.");
#endif
        }

        VkApplicationInfo application
        {
        };
        application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        application.pApplicationName = "libeEngine";
        application.pEngineName = "libeEngine";
        application.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo instanceDesc
        {
        };
        instanceDesc.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        instanceDesc.pApplicationInfo = &application;
        instanceDesc.flags = flags;
        instanceDesc.enabledExtensionCount = static_cast<uint32_t>(instanceExtensions.size());
        instanceDesc.ppEnabledExtensionNames = instanceExtensions.data();
        auto state = std::make_unique<State>();
        Check(vkCreateInstance(&instanceDesc, nullptr, &state->m_instance), "vkCreateInstance");
#if defined(VK_USE_PLATFORM_XLIB_KHR)
        if (surface.m_system == WindowSystem::Xlib)
        {
            VkXlibSurfaceCreateInfoKHR desc
            {
            };
            desc.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
            desc.dpy = static_cast<Display*>(surface.m_display);
            desc.window = static_cast<Window>(surface.m_window);
            Check(vkCreateXlibSurfaceKHR(state->m_instance, &desc, nullptr, &state->m_surface), "vkCreateXlibSurfaceKHR");
        }
#endif

        const auto devices = EnumerateValues<VkPhysicalDevice>([&state](auto count, auto data)
        {
            return vkEnumeratePhysicalDevices(state->m_instance, count, data);
        }, "vkEnumeratePhysicalDevices");
        int bestScore = -1;
        VkPhysicalDeviceProperties selectedProperties
        {
        };
        for (auto device : devices)
        {
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(device, &properties);
            if (properties.apiVersion < VK_API_VERSION_1_1)
            {
                continue;
            }

            if (state->m_surface != VK_NULL_HANDLE)
            {
                const auto supported = EnumerateValues<VkExtensionProperties>([device](auto count, auto data)
                {
                    return vkEnumerateDeviceExtensionProperties(device, nullptr, count, data);
                }, "vkEnumerateDeviceExtensionProperties");
                if (!HasExtension(supported, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
                {
                    continue;
                }
            }

            uint32_t count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
            std::vector<VkQueueFamilyProperties> families(count);
            vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
            families.resize(count);
            for (uint32_t index = 0; index < count; ++index)
            {
                if (families[index].queueCount == 0 || (families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0)
                {
                    continue;
                }

                if (state->m_surface != VK_NULL_HANDLE)
                {
                    VkBool32 supported = VK_FALSE;
                    Check(vkGetPhysicalDeviceSurfaceSupportKHR(device, index, state->m_surface, &supported), "vkGetPhysicalDeviceSurfaceSupportKHR");
                    if (!supported)
                    {
                        continue;
                    }
                }

                const int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
                    : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                    : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
                if (score > bestScore)
                {
                    bestScore = score;
                    state->m_physicalDevice = device;
                    state->m_graphicsFamily = index;
                    selectedProperties = properties;
                }

                break;
            }
        }

        if (state->m_physicalDevice == VK_NULL_HANDLE)
        {
            throw std::runtime_error("No Vulkan 1.1 device with a compatible graphics/presentation queue is available.");
        }

        const auto deviceExtensions = EnumerateValues<VkExtensionProperties>([&state](auto count, auto data)
        {
            return vkEnumerateDeviceExtensionProperties(state->m_physicalDevice, nullptr, count, data);
        }, "vkEnumerateDeviceExtensionProperties");
        std::vector<const char*> enabledExtensions;
        if (HasExtension(deviceExtensions, "VK_KHR_portability_subset"))
        {
            enabledExtensions.push_back("VK_KHR_portability_subset");
        }

        if (state->m_surface != VK_NULL_HANDLE)
        {
            enabledExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        }

        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queueDesc
        {
        };
        queueDesc.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueDesc.queueFamilyIndex = state->m_graphicsFamily;
        queueDesc.queueCount = 1;
        queueDesc.pQueuePriorities = &priority;
        VkDeviceCreateInfo deviceDesc
        {
        };
        deviceDesc.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        deviceDesc.queueCreateInfoCount = 1;
        deviceDesc.pQueueCreateInfos = &queueDesc;
        deviceDesc.enabledExtensionCount = static_cast<uint32_t>(enabledExtensions.size());
        deviceDesc.ppEnabledExtensionNames = enabledExtensions.data();
        Check(vkCreateDevice(state->m_physicalDevice, &deviceDesc, nullptr, &state->m_device), "vkCreateDevice");
        vkGetDeviceQueue(state->m_device, state->m_graphicsFamily, 0, &state->m_graphicsQueue);
        m_info = RhiDeviceInfo
        {
            .m_api = GraphicsApi::Vulkan,
            .m_adapterName = selectedProperties.deviceName,
            .m_isSoftwareAdapter = selectedProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU,
        };
        m_state = std::move(state);
    }

    void RhiDevice::Shutdown() noexcept
    {
        m_state.reset();
    }
}
