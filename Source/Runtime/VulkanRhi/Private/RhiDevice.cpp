#include "RhiFrame.h"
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

        if (surface.System != WindowSystem::Unknown)
        {
#if defined(VK_USE_PLATFORM_XLIB_KHR)
            if (surface.System != WindowSystem::Xlib || surface.DisplayHandle == nullptr || surface.WindowHandle == 0)
            {
                throw std::invalid_argument("Vulkan requires an Xlib window surface on this platform.");
            }

            constexpr auto kWindowExtension = VK_KHR_XLIB_SURFACE_EXTENSION_NAME;
#elif defined(VK_USE_PLATFORM_ANDROID_KHR)
            if (surface.System != WindowSystem::Android || surface.WindowHandle == 0)
            {
                throw std::invalid_argument("Vulkan requires an Android native window on this platform.");
            }

            constexpr auto kWindowExtension = VK_KHR_ANDROID_SURFACE_EXTENSION_NAME;
#else
            throw std::runtime_error("No Vulkan window-surface backend is implemented for this platform.");
#endif
#if defined(VK_USE_PLATFORM_XLIB_KHR) || defined(VK_USE_PLATFORM_ANDROID_KHR)
            constexpr const char* kSurfaceExtensions[]
            {
                VK_KHR_SURFACE_EXTENSION_NAME,
                kWindowExtension,
            };
            for (const auto* extension : kSurfaceExtensions)
            {
                if (!HasExtension(extensions, extension))
                {
                    throw std::runtime_error(std::string("Missing Vulkan instance extension: ") + extension);
                }

                instanceExtensions.push_back(extension);
            }
#endif
        }

        const VkApplicationInfo application
        {
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pNext = nullptr,
            .pApplicationName = "libeEngine",
            .applicationVersion = 0,
            .pEngineName = "libeEngine",
            .engineVersion = 0,
            .apiVersion = std::min(version, VK_API_VERSION_1_2),
        };
        const VkInstanceCreateInfo instanceDesc
        {
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pNext = nullptr,
            .flags = flags,
            .pApplicationInfo = &application,
            .enabledLayerCount = 0,
            .ppEnabledLayerNames = nullptr,
            .enabledExtensionCount = static_cast<uint32_t>(instanceExtensions.size()),
            .ppEnabledExtensionNames = instanceExtensions.data(),
        };
        auto state = std::make_unique<State>();
        Check(vkCreateInstance(&instanceDesc, nullptr, &state->Instance), "vkCreateInstance");
#if defined(VK_USE_PLATFORM_XLIB_KHR)
        if (surface.System == WindowSystem::Xlib)
        {
            const VkXlibSurfaceCreateInfoKHR desc
            {
                .sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR,
                .pNext = nullptr,
                .flags = 0,
                .dpy = static_cast<Display*>(surface.DisplayHandle),
                .window = static_cast<Window>(surface.WindowHandle),
            };
            Check(vkCreateXlibSurfaceKHR(state->Instance, &desc, nullptr, &state->Surface), "vkCreateXlibSurfaceKHR");
        }
#elif defined(VK_USE_PLATFORM_ANDROID_KHR)
        if (surface.System == WindowSystem::Android)
        {
            const VkAndroidSurfaceCreateInfoKHR desc
            {
                .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
                .pNext = nullptr,
                .flags = 0,
                .window = reinterpret_cast<ANativeWindow*>(surface.WindowHandle),
            };
            Check(vkCreateAndroidSurfaceKHR(state->Instance, &desc, nullptr, &state->Surface), "vkCreateAndroidSurfaceKHR");
        }
#endif

        const auto devices = EnumerateValues<VkPhysicalDevice>([&state](auto count, auto data)
        {
            return vkEnumeratePhysicalDevices(state->Instance, count, data);
        }, "vkEnumeratePhysicalDevices");
        int bestScore = -1;
        VkPhysicalDeviceProperties selectedProperties
        {
        };
        bool graphicsQueueSupportsCompute = false;
        for (auto device : devices)
        {
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(device, &properties);
            if (properties.apiVersion < VK_API_VERSION_1_1)
            {
                continue;
            }

            if (state->Surface != VK_NULL_HANDLE)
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
                constexpr auto queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                if (families[index].queueCount == 0 || (families[index].queueFlags & queueFlags) != queueFlags)
                {
                    continue;
                }

                if (state->Surface != VK_NULL_HANDLE)
                {
                    VkBool32 supported = VK_FALSE;
                    Check(vkGetPhysicalDeviceSurfaceSupportKHR(device, index, state->Surface, &supported), "vkGetPhysicalDeviceSurfaceSupportKHR");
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
                    state->PhysicalDevice = device;
                    state->GraphicsFamily = index;
                    selectedProperties = properties;
                    graphicsQueueSupportsCompute = (families[index].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
                }

                break;
            }
        }

        if (state->PhysicalDevice == VK_NULL_HANDLE)
        {
            throw std::runtime_error("No Vulkan 1.1 device with a compatible graphics/presentation queue is available.");
        }

        const auto deviceExtensions = EnumerateValues<VkExtensionProperties>([&state](auto count, auto data)
        {
            return vkEnumerateDeviceExtensionProperties(state->PhysicalDevice, nullptr, count, data);
        }, "vkEnumerateDeviceExtensionProperties");
        std::vector<const char*> enabledExtensions;
        if (HasExtension(deviceExtensions, "VK_KHR_portability_subset"))
        {
            enabledExtensions.push_back("VK_KHR_portability_subset");
        }

        if (state->Surface != VK_NULL_HANDLE)
        {
            enabledExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        }

        constexpr const char* kRayExtensions[]
        {
            VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
            VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
        };
        const bool hasQuery = HasExtension(deviceExtensions, VK_KHR_RAY_QUERY_EXTENSION_NAME);
        const bool hasDispatch = HasExtension(deviceExtensions, VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR dispatch
        {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR,
            .pNext = nullptr,
            .rayTracingPipeline = VK_FALSE,
            .rayTracingPipelineShaderGroupHandleCaptureReplay = VK_FALSE,
            .rayTracingPipelineShaderGroupHandleCaptureReplayMixed = VK_FALSE,
            .rayTracingPipelineTraceRaysIndirect = VK_FALSE,
            .rayTraversalPrimitiveCulling = VK_FALSE,
        };
        VkPhysicalDeviceRayQueryFeaturesKHR query
        {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
            .pNext = hasDispatch ? &dispatch : nullptr,
            .rayQuery = VK_FALSE,
        };
        VkPhysicalDeviceAccelerationStructureFeaturesKHR acceleration
        {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
            .pNext = hasQuery ? static_cast<void*>(&query) : (hasDispatch ? &dispatch : nullptr),
            .accelerationStructure = VK_FALSE,
            .accelerationStructureCaptureReplay = VK_FALSE,
            .accelerationStructureIndirectBuild = VK_FALSE,
            .accelerationStructureHostCommands = VK_FALSE,
            .descriptorBindingAccelerationStructureUpdateAfterBind = VK_FALSE,
        };
        VkPhysicalDeviceBufferDeviceAddressFeatures address
        {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
            .pNext = &acceleration,
            .bufferDeviceAddress = VK_FALSE,
            .bufferDeviceAddressCaptureReplay = VK_FALSE,
            .bufferDeviceAddressMultiDevice = VK_FALSE,
        };
        const bool hasRayExtensions = application.apiVersion >= VK_API_VERSION_1_2 &&
            selectedProperties.apiVersion >= VK_API_VERSION_1_2 && graphicsQueueSupportsCompute &&
            (hasQuery || hasDispatch) &&
            std::ranges::all_of(kRayExtensions, [&](const char* extension)
            {
                return HasExtension(deviceExtensions, extension);
            });
        if (hasRayExtensions)
        {
            VkPhysicalDeviceFeatures2 features
            {
                .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
                .pNext = &address,
                .features =
                {
                },
            };
            // API 26's Android loader exports Vulkan 1.0. Resolve newer commands only on capable devices.
            const auto getFeatures = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
                vkGetInstanceProcAddr(state->Instance, "vkGetPhysicalDeviceFeatures2"));
            getFeatures(state->PhysicalDevice, &features);
            VkFormatProperties format;
            vkGetPhysicalDeviceFormatProperties(state->PhysicalDevice, VK_FORMAT_R32G32B32_SFLOAT, &format);
            const bool supportsAcceleration = acceleration.accelerationStructure && address.bufferDeviceAddress &&
                (format.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR) != 0;
            vkGetPhysicalDeviceFormatProperties(state->PhysicalDevice, VK_FORMAT_R32G32B32A32_SFLOAT, &format);
            state->SupportsRayQuery = supportsAcceleration && query.rayQuery;
            state->SupportsRayDispatch = supportsAcceleration && dispatch.rayTracingPipeline &&
                (format.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
        }
        const bool supportsRays = state->SupportsRayQuery || state->SupportsRayDispatch;
        if (supportsRays)
        {
            enabledExtensions.insert(enabledExtensions.end(), std::begin(kRayExtensions), std::end(kRayExtensions));
            if (state->SupportsRayQuery)
            {
                enabledExtensions.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
            }
            if (state->SupportsRayDispatch)
            {
                enabledExtensions.push_back(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
            }
            dispatch.rayTracingPipelineShaderGroupHandleCaptureReplay = VK_FALSE;
            dispatch.rayTracingPipelineShaderGroupHandleCaptureReplayMixed = VK_FALSE;
            dispatch.rayTracingPipelineTraceRaysIndirect = VK_FALSE;
            dispatch.rayTraversalPrimitiveCulling = VK_FALSE;
            query.pNext = state->SupportsRayDispatch ? &dispatch : nullptr;
            acceleration.pNext = state->SupportsRayQuery ? static_cast<void*>(&query) :
                (state->SupportsRayDispatch ? &dispatch : nullptr);
            address.bufferDeviceAddressCaptureReplay = VK_FALSE;
            address.bufferDeviceAddressMultiDevice = VK_FALSE;
            acceleration.accelerationStructureCaptureReplay = VK_FALSE;
            acceleration.accelerationStructureIndirectBuild = VK_FALSE;
            acceleration.accelerationStructureHostCommands = VK_FALSE;
            acceleration.descriptorBindingAccelerationStructureUpdateAfterBind = VK_FALSE;
        }

        const float priority = 1.0f;
        const VkDeviceQueueCreateInfo queueDesc
        {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .queueFamilyIndex = state->GraphicsFamily,
            .queueCount = 1,
            .pQueuePriorities = &priority,
        };
        const VkDeviceCreateInfo deviceDesc
        {
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = supportsRays ? &address : nullptr,
            .flags = 0,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queueDesc,
            .enabledLayerCount = 0,
            .ppEnabledLayerNames = nullptr,
            .enabledExtensionCount = static_cast<uint32_t>(enabledExtensions.size()),
            .ppEnabledExtensionNames = enabledExtensions.data(),
            .pEnabledFeatures = nullptr,
        };
        Check(vkCreateDevice(state->PhysicalDevice, &deviceDesc, nullptr, &state->Device), "vkCreateDevice");
        vkGetDeviceQueue(state->Device, state->GraphicsFamily, 0, &state->GraphicsQueue);
        if (supportsRays)
        {
            state->Ray.Initialize(state->Instance, state->PhysicalDevice, state->Device);
        }
        if (state->SupportsRayDispatch)
        {
            state->CreateRayPipelines = reinterpret_cast<PFN_vkCreateRayTracingPipelinesKHR>(
                vkGetDeviceProcAddr(state->Device, "vkCreateRayTracingPipelinesKHR"));
            state->GetRayShaderGroupHandles = reinterpret_cast<PFN_vkGetRayTracingShaderGroupHandlesKHR>(
                vkGetDeviceProcAddr(state->Device, "vkGetRayTracingShaderGroupHandlesKHR"));
            state->TraceRays = reinterpret_cast<PFN_vkCmdTraceRaysKHR>(
                vkGetDeviceProcAddr(state->Device, "vkCmdTraceRaysKHR"));
            if (!state->CreateRayPipelines || !state->GetRayShaderGroupHandles || !state->TraceRays)
            {
                throw std::runtime_error("Vulkan ray pipeline extension entry points are unavailable.");
            }
        }
        m_info = RhiDeviceInfo
        {
            .Api = GraphicsApi::Vulkan,
            .AdapterName = selectedProperties.deviceName,
            .IsSoftwareAdapter = selectedProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU,
            .SupportsRayQuery = state->SupportsRayQuery,
            .SupportsRayDispatch = state->SupportsRayDispatch,
            .MaxTextureDimension = selectedProperties.limits.maxImageDimension2D,
            .SupportsRaySurfaceConstants = selectedProperties.limits.maxPushConstantsSize >= kRaySurfaceConstantBytes,
        };
        m_state = std::move(state);
    }

    void RhiDevice::Shutdown() noexcept
    {
        m_state.reset();
    }
}
