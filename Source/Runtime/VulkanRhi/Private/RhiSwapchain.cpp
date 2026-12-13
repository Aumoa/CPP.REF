#include "RhiSwapchain.h"
#include "RhiOffscreenTarget.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"
#include "VulkanGpuTimer.h"
#include "PlatformDefines.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>
#include <unordered_map>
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
    }

    struct VulkanFrameTarget
    {
        std::shared_ptr<RhiDevice::State> Device;
        VkSwapchainKHR Swapchain = VK_NULL_HANDLE;
        VkCommandPool Pool = VK_NULL_HANDLE;
        VkCommandBuffer Commands = VK_NULL_HANDLE;
        VkSemaphore Acquired = VK_NULL_HANDLE;
        VkFence Fence = VK_NULL_HANDLE;
        std::vector<VkImage> Images;
        std::vector<VkSemaphore> Finished;
        std::vector<bool> Initialized;
        uint32_t Width = 0;
        uint32_t Height = 0;
        bool NeedsRecreate = false;
        bool UsesCompositorRotation = false;
        VkExtent2D Extent
        {
        };
        VkImage OffscreenColor = VK_NULL_HANDLE;
        VkDeviceMemory OffscreenMemory = VK_NULL_HANDLE;
        VkBuffer Readback = VK_NULL_HANDLE;
        VkDeviceMemory ReadbackMemory = VK_NULL_HANDLE;
        VkRenderPass RenderPass = VK_NULL_HANDLE;
        VkRenderPass OverlayPass = VK_NULL_HANDLE;
        VulkanGpuTimer GpuTimer;
        VkFormat Format = VK_FORMAT_UNDEFINED;
        VkImage DepthImage = VK_NULL_HANDLE;
        VkDeviceMemory DepthMemory = VK_NULL_HANDLE;
        VkImageView DepthView = VK_NULL_HANDLE;
        std::vector<VkImageView> Views;
        std::vector<VkFramebuffer> Framebuffers;

        struct DepthMapState
        {
            VkDevice Device;
            VkFormat Format = VK_FORMAT_UNDEFINED;
            VkImage Image = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            VkImageView View = VK_NULL_HANDLE;
            VkRenderPass Pass = VK_NULL_HANDLE;
            VkFramebuffer Framebuffer = VK_NULL_HANDLE;
            VkDescriptorSetLayout Layout = VK_NULL_HANDLE;
            VkDescriptorPool Pool = VK_NULL_HANDLE;
            VkDescriptorSet Set = VK_NULL_HANDLE;

            ~DepthMapState() noexcept
            {
                vkDestroyDescriptorPool(Device, Pool, nullptr);
                vkDestroyDescriptorSetLayout(Device, Layout, nullptr);
                vkDestroyFramebuffer(Device, Framebuffer, nullptr);
                vkDestroyRenderPass(Device, Pass, nullptr);
                vkDestroyImageView(Device, View, nullptr);
                vkDestroyImage(Device, Image, nullptr);
                vkFreeMemory(Device, Memory, nullptr);
            }
        };
        std::unique_ptr<DepthMapState> DepthMap;

        struct SampledColorState
        {
            VkDevice Device;
            VkExtent2D Extent;
            VkFormat Format;
            bool Storage;
            VkImage Image = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            VkImageView View = VK_NULL_HANDLE;
            VkImage DepthImage = VK_NULL_HANDLE;
            VkDeviceMemory DepthMemory = VK_NULL_HANDLE;
            VkImageView DepthView = VK_NULL_HANDLE;
            VkRenderPass Pass = VK_NULL_HANDLE;
            VkFramebuffer Framebuffer = VK_NULL_HANDLE;
            VkDescriptorSetLayout Layout = VK_NULL_HANDLE;
            VkDescriptorPool Pool = VK_NULL_HANDLE;
            VkDescriptorSet Set = VK_NULL_HANDLE;

            ~SampledColorState() noexcept
            {
                vkDestroyDescriptorPool(Device, Pool, nullptr);
                vkDestroyDescriptorSetLayout(Device, Layout, nullptr);
                vkDestroyFramebuffer(Device, Framebuffer, nullptr);
                vkDestroyRenderPass(Device, Pass, nullptr);
                vkDestroyImageView(Device, DepthView, nullptr);
                vkDestroyImage(Device, DepthImage, nullptr);
                vkFreeMemory(Device, DepthMemory, nullptr);
                vkDestroyImageView(Device, View, nullptr);
                vkDestroyImage(Device, Image, nullptr);
                vkFreeMemory(Device, Memory, nullptr);
            }
        };
        std::unique_ptr<SampledColorState> GBuffer;
        std::unique_ptr<VulkanRayBuffer> SurfaceMaterials;
        VkDeviceSize SurfaceMaterialCapacity = 0;
        std::array<std::unique_ptr<SampledColorState>, kLightingEffectCount> EffectOutputs;

        struct RayDispatchDescriptors
        {
            VkDevice Device;
            VkDescriptorPool Pool = VK_NULL_HANDLE;
            VkDescriptorSet Set = VK_NULL_HANDLE;

            ~RayDispatchDescriptors() noexcept
            {
                vkDestroyDescriptorPool(Device, Pool, nullptr);
            }
        };
        std::array<std::unique_ptr<RayDispatchDescriptors>, kLightingEffectCount> DispatchDescriptors;
        VkFormat DepthFormat = VK_FORMAT_UNDEFINED;

        struct RaySceneState
        {
            VkDevice Device;
            VkDescriptorSetLayout Layout = VK_NULL_HANDLE;
            VkDescriptorPool Pool = VK_NULL_HANDLE;
            VkDescriptorSet Set = VK_NULL_HANDLE;
            std::shared_ptr<VulkanRayAcceleration> Acceleration;
            std::unique_ptr<VulkanRayBuffer> Surfaces;
            std::vector<RhiRayInstance> Instances;
            std::vector<std::unique_ptr<VulkanRayBuffer>> Temporary;
            std::unordered_map<RhiPipeline::State*, std::shared_ptr<VulkanRayAcceleration>> PendingMeshes;

            ~RaySceneState() noexcept
            {
                vkDestroyDescriptorPool(Device, Pool, nullptr);
                vkDestroyDescriptorSetLayout(Device, Layout, nullptr);
            }
        };
        std::shared_ptr<RaySceneState> RayCache;
        std::shared_ptr<RaySceneState> ActiveRays;

        uint32_t FindMemoryType(uint32_t allowedTypes, VkMemoryPropertyFlags flags) const
        {
            VkPhysicalDeviceMemoryProperties properties;
            vkGetPhysicalDeviceMemoryProperties(Device->PhysicalDevice, &properties);
            for (uint32_t index = 0; index < properties.memoryTypeCount; ++index)
            {
                if ((allowedTypes & (1u << index)) != 0 &&
                    (properties.memoryTypes[index].propertyFlags & flags) == flags)
                {
                    return index;
                }
            }

            throw std::runtime_error("No compatible Vulkan frame memory type is available.");
        }

        void CreateImageAttachment(VkFormat format, VkExtent2D extent, VkImageUsageFlags usage,
            VkImageAspectFlags aspect,
            VkImage& depthImage, VkDeviceMemory& depthMemory, VkImageView& depthView)
        {
            const auto device = Device->Device;
            const VkImageCreateInfo image
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .imageType = VK_IMAGE_TYPE_2D,
                .format = format,
                .extent =
                {
                    .width = extent.width,
                    .height = extent.height,
                    .depth = 1,
                },
                .mipLevels = 1,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = usage,
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr,
                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            };
            Check(vkCreateImage(device, &image, nullptr, &depthImage), "Create frame attachment image");

            VkMemoryRequirements requirements;
            vkGetImageMemoryRequirements(device, depthImage, &requirements);
            const VkMemoryAllocateInfo allocation
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .pNext = nullptr,
                .allocationSize = requirements.size,
                .memoryTypeIndex = FindMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
            };
            Check(vkAllocateMemory(device, &allocation, nullptr, &depthMemory), "Allocate frame attachment memory");
            Check(vkBindImageMemory(device, depthImage, depthMemory, 0), "Bind frame attachment memory");

            const VkImageViewCreateInfo view
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .image = depthImage,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = format,
                .components =
                {
                },
                .subresourceRange =
                {
                    .aspectMask = aspect,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
            };
            Check(vkCreateImageView(device, &view, nullptr, &depthView), "Create frame attachment view");
        }

        void CreateDepthAttachment(VkFormat format, VkExtent2D extent, VkImageUsageFlags extraUsage,
            VkImage& depthImage, VkDeviceMemory& depthMemory, VkImageView& depthView)
        {
            CreateImageAttachment(format, extent, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | extraUsage,
                VK_IMAGE_ASPECT_DEPTH_BIT, depthImage, depthMemory, depthView);
        }

        VkRenderPass CreateColorPass(VkFormat format, VkFormat depthFormat, bool sampleable, bool loadColor = false)
        {
            const bool hasDepth = depthFormat != VK_FORMAT_UNDEFINED;
            const VkAttachmentDescription attachments[]
            {
                {
                    .flags = 0,
                    .format = format,
                    .samples = VK_SAMPLE_COUNT_1_BIT,
                    .loadOp = loadColor ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR,
                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                    .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                    .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                    .initialLayout = sampleable ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    .finalLayout = sampleable ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                },
                {
                    .flags = 0,
                    .format = depthFormat,
                    .samples = VK_SAMPLE_COUNT_1_BIT,
                    .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                    .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                    .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                    .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                    .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                    .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                },
            };
            const VkAttachmentReference reference
            {
                0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            };
            const VkAttachmentReference depth
            {
                1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            };
            const VkSubpassDescription subpass
            {
                .flags = 0,
                .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                .inputAttachmentCount = 0,
                .pInputAttachments = nullptr,
                .colorAttachmentCount = 1,
                .pColorAttachments = &reference,
                .pResolveAttachments = nullptr,
                .pDepthStencilAttachment = hasDepth ? &depth : nullptr,
                .preserveAttachmentCount = 0,
                .pPreserveAttachments = nullptr,
            };
            const VkSubpassDependency read
            {
                .srcSubpass = 0,
                .dstSubpass = VK_SUBPASS_EXTERNAL,
                .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                    (sampleable && hasDepth && Device->SupportsRayDispatch ? VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR : 0u),
                .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                .dependencyFlags = 0,
            };
            const VkSubpassDependency load
            {
                .srcSubpass = VK_SUBPASS_EXTERNAL,
                .dstSubpass = 0,
                .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT,
            };
            const VkRenderPassCreateInfo pass
            {
                .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .attachmentCount = hasDepth ? 2u : 1u,
                .pAttachments = attachments,
                .subpassCount = 1,
                .pSubpasses = &subpass,
                .dependencyCount = 1,
                .pDependencies = sampleable ? &read : &load,
            };
            VkRenderPass result = VK_NULL_HANDLE;
            Check(vkCreateRenderPass(Device->Device, &pass, nullptr, &result), "Create render pass");
            return result;
        }

        void CreateAttachments(VkFormat format)
        {
            VkFormatProperties depthProperties;
            vkGetPhysicalDeviceFormatProperties(Device->PhysicalDevice, VK_FORMAT_D32_SFLOAT, &depthProperties);
            const auto depthFormat = (depthProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0
                ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_D16_UNORM;
            DepthFormat = depthFormat;
            CreateDepthAttachment(depthFormat, Extent, 0, DepthImage, DepthMemory, DepthView);

            RenderPass = CreateColorPass(format, depthFormat, false);
            OverlayPass = CreateColorPass(format, depthFormat, false, true);
            Views.reserve(Images.size());
            Framebuffers.reserve(Images.size());
            for (auto image : Images)
            {
                const VkImageViewCreateInfo viewDesc
                {
                    .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .image = image,
                    .viewType = VK_IMAGE_VIEW_TYPE_2D,
                    .format = format,
                    .components =
                    {
                    },
                    .subresourceRange =
                    {
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .baseMipLevel = 0,
                        .levelCount = 1,
                        .baseArrayLayer = 0,
                        .layerCount = 1,
                    },
                };
                VkImageView view = VK_NULL_HANDLE;
                Check(vkCreateImageView(Device->Device, &viewDesc, nullptr, &view), "Create frame color view");
                Views.push_back(view);
                const VkImageView frameViews[]
                {
                    view, DepthView,
                };
                const VkFramebufferCreateInfo frameDesc
                {
                    .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .renderPass = RenderPass,
                    .attachmentCount = 2,
                    .pAttachments = frameViews,
                    .width = Extent.width,
                    .height = Extent.height,
                    .layers = 1,
                };
                VkFramebuffer frame = VK_NULL_HANDLE;
                Check(vkCreateFramebuffer(Device->Device, &frameDesc, nullptr, &frame), "Create framebuffer");
                Framebuffers.push_back(frame);
            }

            Format = format;
        }

        void DestroySwapchain() noexcept
        {
            GBuffer.reset();
            for (std::size_t index = 0; index < kLightingEffectCount; ++index)
            {
                DispatchDescriptors[index].reset();
                EffectOutputs[index].reset();
            }
            for (auto frame : Framebuffers)
            {
                vkDestroyFramebuffer(Device->Device, frame, nullptr);
            }

            Framebuffers.clear();
            for (auto view : Views)
            {
                vkDestroyImageView(Device->Device, view, nullptr);
            }

            Views.clear();
            vkDestroyImageView(Device->Device, std::exchange(DepthView, VK_NULL_HANDLE), nullptr);
            vkDestroyImage(Device->Device, std::exchange(DepthImage, VK_NULL_HANDLE), nullptr);
            vkFreeMemory(Device->Device, std::exchange(DepthMemory, VK_NULL_HANDLE), nullptr);
            vkDestroyRenderPass(Device->Device, OverlayPass, nullptr);
            OverlayPass = VK_NULL_HANDLE;
            vkDestroyRenderPass(Device->Device, RenderPass, nullptr);
            RenderPass = VK_NULL_HANDLE;
            for (auto semaphore : Finished)
            {
                vkDestroySemaphore(Device->Device, semaphore, nullptr);
            }

            Finished.clear();
            Images.clear();
            Initialized.clear();
            if (Swapchain != VK_NULL_HANDLE)
            {
                vkDestroySwapchainKHR(Device->Device, Swapchain, nullptr);
                Swapchain = VK_NULL_HANDLE;
            }
        }

        ~VulkanFrameTarget() noexcept
        {
            vkDeviceWaitIdle(Device->Device);
            DestroySwapchain();
            vkDestroyImage(Device->Device, OffscreenColor, nullptr);
            vkFreeMemory(Device->Device, OffscreenMemory, nullptr);
            vkDestroyBuffer(Device->Device, Readback, nullptr);
            vkFreeMemory(Device->Device, ReadbackMemory, nullptr);
            vkDestroyFence(Device->Device, Fence, nullptr);
            vkDestroySemaphore(Device->Device, Acquired, nullptr);
            vkDestroyCommandPool(Device->Device, Pool, nullptr);
        }

        bool Recreate(uint32_t width, uint32_t height)
        {
            VkSurfaceCapabilitiesKHR capabilities;
            Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(Device->PhysicalDevice, Device->Surface,
                &capabilities), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
            if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0)
            {
                throw std::runtime_error("The Vulkan surface does not support color-attachment swapchain images.");
            }

            auto extent = capabilities.currentExtent;
            if (extent.width == std::numeric_limits<uint32_t>::max())
            {
                extent.width = std::clamp(width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
                extent.height = std::clamp(height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
            }

            // A queued frame can still describe the window before a resize.
            // Its viewports and screen-space sampling require the captured extent.
            if (extent.width != width || extent.height != height)
            {
                return false;
            }

            uint32_t count = 0;
            std::vector<VkSurfaceFormatKHR> formats;
            VkResult result;
            do
            {
                Check(vkGetPhysicalDeviceSurfaceFormatsKHR(Device->PhysicalDevice, Device->Surface,
                    &count, nullptr), "Get surface format count");
                formats.resize(count);
                result = vkGetPhysicalDeviceSurfaceFormatsKHR(Device->PhysicalDevice, Device->Surface,
                    &count, formats.data());
            }
            while (result == VK_INCOMPLETE);
            Check(result, "Get surface formats");
            formats.resize(count);
            if (formats.empty())
            {
                throw std::runtime_error("No Vulkan surface formats are available.");
            }

            auto format = formats.front();
            if (formats.size() == 1 && format.format == VK_FORMAT_UNDEFINED)
            {
                format.format = VK_FORMAT_B8G8R8A8_SRGB;
            }

            for (const auto& candidate : formats)
            {
                if ((candidate.format == VK_FORMAT_B8G8R8A8_SRGB || candidate.format == VK_FORMAT_R8G8B8A8_SRGB) &&
                    candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                {
                    format = candidate;
                    break;
                }
            }

            if ((format.format != VK_FORMAT_B8G8R8A8_SRGB && format.format != VK_FORMAT_R8G8B8A8_SRGB) ||
                format.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            {
                throw std::runtime_error("An sRGB Vulkan surface format is required for linear-light blending.");
            }

            std::vector<VkPresentModeKHR> presentModes;
            do
            {
                Check(vkGetPhysicalDeviceSurfacePresentModesKHR(Device->PhysicalDevice, Device->Surface,
                    &count, nullptr), "Get surface present mode count");
                presentModes.resize(count);
                result = vkGetPhysicalDeviceSurfacePresentModesKHR(Device->PhysicalDevice, Device->Surface,
                    &count, presentModes.data());
            }
            while (result == VK_INCOMPLETE);
            Check(result, "Get surface present modes");
            presentModes.resize(count);
            if (presentModes.empty())
            {
                throw std::runtime_error("No Vulkan surface present modes are available.");
            }

            // Prefer VSync-off, then replaceable queued frames; FIFO is the guaranteed fallback.
            auto presentMode = VK_PRESENT_MODE_FIFO_KHR;
            for (const auto candidate :
            {
                VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR,
            })
            {
                if (std::ranges::find(presentModes, candidate) != presentModes.end())
                {
                    presentMode = candidate;
                    break;
                }
            }

            uint32_t images = capabilities.minImageCount + 1;
            if (capabilities.maxImageCount != 0)
            {
                images = std::min(images, capabilities.maxImageCount);
            }

            VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
            constexpr VkCompositeAlphaFlagBitsKHR kAlphaModes[]
            {
                VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
                VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
            };
            for (auto candidate : kAlphaModes)
            {
                if ((capabilities.supportedCompositeAlpha & candidate) != 0)
                {
                    alpha = candidate;
                    break;
                }
            }

            Check(vkDeviceWaitIdle(Device->Device), "Wait before swapchain recreation");
            DestroySwapchain();
            // Android reports the window in display coordinates. Our draws have no
            // pre-rotation, so let the compositor rotate the buffer for the panel.
            const auto transform = PLATFORM_ANDROID &&
                (capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : capabilities.currentTransform;
            const VkSwapchainCreateInfoKHR desc
            {
                .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                .pNext = nullptr,
                .flags = 0,
                .surface = Device->Surface,
                .minImageCount = images,
                .imageFormat = format.format,
                .imageColorSpace = format.colorSpace,
                .imageExtent = extent,
                .imageArrayLayers = 1,
                .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
                .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr,
                .preTransform = transform,
                .compositeAlpha = alpha,
                .presentMode = presentMode,
                .clipped = VK_TRUE,
                .oldSwapchain = VK_NULL_HANDLE,
            };
            Check(vkCreateSwapchainKHR(Device->Device, &desc, nullptr, &Swapchain), "vkCreateSwapchainKHR");
            do
            {
                Check(vkGetSwapchainImagesKHR(Device->Device, Swapchain, &count, nullptr), "Get swapchain image count");
                Images.resize(count);
                result = vkGetSwapchainImagesKHR(Device->Device, Swapchain, &count, Images.data());
            }
            while (result == VK_INCOMPLETE);
            Check(result, "vkGetSwapchainImagesKHR");
            Images.resize(count);
            Initialized.assign(count, false);
            Finished.assign(count, VK_NULL_HANDLE);
            const VkSemaphoreCreateInfo semaphore
            {
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
            };
            for (auto& finished : Finished)
            {
                Check(vkCreateSemaphore(Device->Device, &semaphore, nullptr, &finished), "Create per-image present semaphore");
            }

            Extent = extent;
            CreateAttachments(format.format);
            Width = width;
            Height = height;
            UsesCompositorRotation = transform != capabilities.currentTransform;
            NeedsRecreate = false;
            return true;
        }
        void Initialize();
        void CreateDepthMap();
        void RecordDepthMap(const RhiDepthMapPass& pass);
        void PrepareEffectLayouts(const RhiFramePasses& scene);
        void PrepareFrame(std::span<const RhiDrawCommand> commands, const RhiFramePasses& scene);
        std::unique_ptr<SampledColorState> CreateSampledColor(VkFormat format, bool hasDepth, VkExtent2D extent,
            bool storage = false);
        void CreateRayDispatchDescriptors(VkDescriptorSetLayout layout, std::size_t effect);
        void RecordSceneEffects(uint32_t index, const std::array<float, 4>& clearColor, const RhiFramePasses& scene);
        void RecordLightingEffects(std::span<const RhiDrawCommand> draws, const RhiDepthMapPass& depthMap);
        void UpdateRayDispatchDescriptors(std::size_t effect, const RhiDrawCommand& draw);
        void RecordRayDispatch(std::span<const RhiDrawCommand> draws);
        void RecordSampledColor(std::span<const RhiDrawCommand> draws, const SampledColorState* target);
        void RecordRayScene(std::span<const RhiRayInstance> instances);
        void RecordSkinning(std::span<const RhiSkinningJob> jobs);
        void PublishSkinning(std::span<const RhiSkinningJob> jobs);
        void PublishRayScene();
        void PrepareDraws(std::span<const RhiDrawCommand> commands, VkFormat format, VkRenderPass pass, VkExtent2D extent);
        void EncodeDraws(std::span<const RhiDrawCommand> commands);
        void RecordPostProcess(uint32_t index, const std::array<float, 4>& clearColor, const RhiFramePasses& scene);
        void RecordTexturePasses(const RhiFramePasses& scene);
        void BeginCommands();
        void Record(uint32_t index, const std::array<float, 4>& clearColor, std::span<const RhiDrawCommand> commands,
            bool loadColor = false, RhiTexture* output = nullptr, bool profile = true);
    };

    void VulkanFrameTarget::Initialize()
    {
        const VkCommandPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
            .queueFamilyIndex = Device->GraphicsFamily,
        };
        Check(vkCreateCommandPool(Device->Device, &pool, nullptr, &Pool), "vkCreateCommandPool");
        const VkCommandBufferAllocateInfo commands
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .pNext = nullptr,
            .commandPool = Pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        Check(vkAllocateCommandBuffers(Device->Device, &commands, &Commands), "vkAllocateCommandBuffers");
        if (Device->Surface != VK_NULL_HANDLE)
        {
            const VkSemaphoreCreateInfo semaphore
            {
                .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
            };
            Check(vkCreateSemaphore(Device->Device, &semaphore, nullptr, &Acquired), "Create acquire semaphore");
        }

        const VkFenceCreateInfo fence
        {
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .pNext = nullptr,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT,
        };
        Check(vkCreateFence(Device->Device, &fence, nullptr, &Fence), "vkCreateFence");
    }

    void VulkanFrameTarget::RecordRayScene(std::span<const RhiRayInstance> instances)
    {
        if (instances.empty())
        {
            ActiveRays.reset();
            return;
        }
        if (RayCache && std::ranges::equal(RayCache->Instances, instances))
        {
            ActiveRays = RayCache;
            return;
        }

        auto result = std::make_shared<RaySceneState>(Device->Device);
        const auto device = Device->Device;
        const auto physicalDevice = Device->PhysicalDevice;
        struct MeshBuildInput
        {
            VkAccelerationStructureGeometryKHR Geometry;
            VkAccelerationStructureBuildRangeInfoKHR Range;
        };
        std::vector<MeshBuildInput> meshInputs;
        std::vector<VkAccelerationStructureBuildGeometryInfoKHR> meshBuilds;
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> meshRanges;
        std::vector<VkAccelerationStructureInstanceKHR> nativeInstances;
        nativeInstances.reserve(instances.size());
        for (const auto& instance : instances)
        {
            auto& mesh = *instance.Geometry->m_state;
            auto acceleration = mesh.RayGeometry;
            if (!acceleration || mesh.RayGeometryDirty)
            {
                auto& pending = result->PendingMeshes[&mesh];
                if (!pending)
                {
                    if (meshInputs.empty())
                    {
                        // A build keeps pointers to its input records until the batch is encoded.
                        meshInputs.reserve(instances.size());
                    }
                    const VkAccelerationStructureGeometryKHR geometry
                    {
                        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
                        .pNext = nullptr,
                        .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
                        .geometry =
                        {
                            .triangles =
                            {
                                .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                                .pNext = nullptr,
                                .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                                .vertexData =
                                {
                                    .deviceAddress = GetVulkanBufferAddress(device, mesh.VertexBuffer),
                                },
                                .vertexStride = sizeof(RhiVertex),
                                .maxVertex = instance.Geometry->m_vertexCount - 1,
                                .indexType = VK_INDEX_TYPE_NONE_KHR,
                                .indexData =
                                {
                                },
                                .transformData =
                                {
                                },
                            },
                        },
                        .flags = VK_GEOMETRY_OPAQUE_BIT_KHR,
                    };
                    const auto& input = meshInputs.emplace_back(MeshBuildInput
                    {
                        .Geometry = geometry,
                        .Range =
                        {
                            .primitiveCount = instance.Geometry->m_vertexCount / 3u,
                        },
                    });
                    result->Temporary.emplace_back();
                    const bool allowUpdate = instance.Geometry->m_skinPaletteBytes != 0;
                    pending = PrepareVulkanAcceleration(Device->Ray, device, physicalDevice,
                        VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, input.Geometry,
                        input.Range.primitiveCount, meshBuilds.emplace_back(), result->Temporary.back(),
                        allowUpdate, allowUpdate ? acceleration : nullptr);
                    meshRanges.push_back(&input.Range);
                }
                acceleration = pending;
            }
            VkAccelerationStructureInstanceKHR native
            {
                .transform =
                {
                },
                .instanceCustomIndex = static_cast<uint32_t>(nativeInstances.size()),
                .mask = instance.Mask,
                .instanceShaderBindingTableRecordOffset = 0,
                .flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR,
                .accelerationStructureReference = acceleration->Address,
            };
            std::memcpy(native.transform.matrix, instance.Transform.data(), sizeof(native.transform.matrix));
            nativeInstances.push_back(native);
        }

        const VkMemoryBarrier built
        {
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
            .dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR,
        };
        if (!meshBuilds.empty())
        {
            // Each BLAS has its own storage and scratch. The TLAS consumes the batch after the barrier.
            Device->Ray.Build(Commands, static_cast<uint32_t>(meshBuilds.size()), meshBuilds.data(), meshRanges.data());
            vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &built, 0, nullptr, 0, nullptr);
        }

        const auto bytes = nativeInstances.size() * sizeof(nativeInstances.front());
        auto upload = CreateVulkanRayBuffer(device, physicalDevice, bytes,
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        void* mapped = nullptr;
        Check(vkMapMemory(device, upload->Memory, 0, bytes, 0, &mapped), "Map ray scene instances");
        std::memcpy(mapped, nativeInstances.data(), bytes);
        vkUnmapMemory(device, upload->Memory);

        const VkAccelerationStructureGeometryKHR geometry
        {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
            .pNext = nullptr,
            .geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR,
            .geometry =
            {
                .instances =
                {
                    .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
                    .pNext = nullptr,
                    .arrayOfPointers = VK_FALSE,
                    .data =
                    {
                        .deviceAddress = upload->Address,
                    },
                },
            },
            .flags = 0,
        };
        result->Temporary.push_back(std::move(upload));
        result->Temporary.emplace_back();
        const VkAccelerationStructureBuildRangeInfoKHR range
        {
            .primitiveCount = static_cast<uint32_t>(instances.size()),
        };
        VkAccelerationStructureBuildGeometryInfoKHR build;
        result->Acceleration = PrepareVulkanAcceleration(Device->Ray, device, physicalDevice,
            VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, geometry, range.primitiveCount, build, result->Temporary.back());
        const auto* ranges = &range;
        Device->Ray.Build(Commands, 1, &build, &ranges);
        const VkPipelineStageFlags traceStages =
            (Device->SupportsRayQuery ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : 0u) |
            (Device->SupportsRayDispatch ? VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR : 0u);
        vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            traceStages, 0, 1, &built, 0, nullptr, 0, nullptr);

        const VkDescriptorSetLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = static_cast<uint32_t>(std::size(kRaySceneBindings)),
            .pBindings = kRaySceneBindings,
        };
        Check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &result->Layout), "Create ray scene set layout");
        const VkDescriptorPoolSize capacity[]
        {
            {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = 1,
            .poolSizeCount = static_cast<uint32_t>(std::size(capacity)),
            .pPoolSizes = capacity,
        };
        Check(vkCreateDescriptorPool(device, &pool, nullptr, &result->Pool), "Create ray scene descriptor pool");
        const VkDescriptorSetAllocateInfo allocation
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext = nullptr,
            .descriptorPool = result->Pool,
            .descriptorSetCount = 1,
            .pSetLayouts = &result->Layout,
        };
        Check(vkAllocateDescriptorSets(device, &allocation, &result->Set), "Allocate ray scene descriptor set");
        const VkWriteDescriptorSetAccelerationStructureKHR acceleration
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .pNext = nullptr,
            .accelerationStructureCount = 1,
            .pAccelerationStructures = &result->Acceleration->Handle,
        };
        const auto surfaces = BuildRaySurfaceTable(instances);
        const auto surfaceBytes = surfaces.RowCount * sizeof(RhiRaySurfaceRow);
        const auto uploadBytes = surfaces.Rows.size() * sizeof(RhiRaySurfaceRow);
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(physicalDevice, &properties);
        if (surfaceBytes > properties.limits.maxStorageBufferRange)
        {
            throw std::length_error("Ray surface table exceeds the Vulkan device's storage buffer range.");
        }
        result->Surfaces = CreateVulkanRayBuffer(device, physicalDevice, surfaceBytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        Check(vkMapMemory(device, result->Surfaces->Memory, 0, uploadBytes, 0, &mapped), "Map ray surface table");
        std::memcpy(mapped, surfaces.Rows.data(), uploadBytes);
        vkUnmapMemory(device, result->Surfaces->Memory);
        for (const auto& copy : surfaces.SkinNormals)
        {
            const VkBufferCopy range
            {
                .srcOffset = copy.VertexCount * sizeof(RhiVertex),
                .dstOffset = copy.DestinationRow * sizeof(RhiRaySurfaceRow),
                .size = copy.VertexCount * sizeof(RhiRaySurfaceRow),
            };
            vkCmdCopyBuffer(Commands, copy.Geometry->m_state->VertexBuffer, result->Surfaces->Buffer, 1, &range);
        }
        if (!surfaces.SkinNormals.empty())
        {
            const VkMemoryBarrier normals
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            };
            vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_TRANSFER_BIT, traceStages, 0, 1, &normals, 0, nullptr, 0, nullptr);
        }

        const VkDescriptorBufferInfo surfaceInfo
        {
            .buffer = result->Surfaces->Buffer,
            .offset = 0,
            .range = surfaceBytes,
        };
        const VkWriteDescriptorSet writes[]
        {
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = &acceleration,
                .dstSet = result->Set,
                .dstBinding = kRaySceneBindings[0].binding,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
                .pImageInfo = nullptr,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = result->Set,
                .dstBinding = kRaySceneBindings[1].binding,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pImageInfo = nullptr,
                .pBufferInfo = &surfaceInfo,
                .pTexelBufferView = nullptr,
            },
        };
        vkUpdateDescriptorSets(device, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);

        result->Instances.assign(instances.begin(), instances.end());
        ActiveRays = std::move(result);
    }

    void VulkanFrameTarget::RecordSkinning(std::span<const RhiSkinningJob> jobs)
    {
        bool dispatched = false;
        for (const auto& job : jobs)
        {
            auto& skin = *job.Geometry->m_state;
            // Previous submissions have completed at this point, including the one-time source upload.
            if (skin.SkinRevision != 0)
            {
                skin.SkinSourceUpload.reset();
            }
            if (skin.SkinRevision == job.Revision)
            {
                continue;
            }

            if (skin.SkinSourceUpload)
            {
                const VkBufferCopy upload
                {
                    .size = job.Geometry->m_vertexCount * sizeof(RhiSkinVertex),
                };
                vkCmdCopyBuffer(Commands, skin.SkinSourceUpload->Buffer, skin.SkinVertices->Buffer, 1, &upload);
                const VkBufferMemoryBarrier ready
                {
                    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                    .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .buffer = skin.SkinVertices->Buffer,
                    .size = VK_WHOLE_SIZE,
                };
                vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    0, 0, nullptr, 1, &ready, 0, nullptr);
            }

            const auto device = Device->Device;
            void* mapped = nullptr;
            Check(vkMapMemory(device, skin.SkinPalette->Memory, 0, job.Palette.size_bytes(), 0, &mapped),
                "Map skinning palette");
            std::memcpy(mapped, job.Palette.data(), job.Palette.size_bytes());
            vkUnmapMemory(device, skin.SkinPalette->Memory);
            const RhiSkinningConstants constants
            {
                .VertexCount = job.Geometry->m_vertexCount,
                .MaterialRow = job.MaterialRow,
                .HasPose = static_cast<uint32_t>(job.HasPose),
            };
            if (job.Geometry->m_usesSurfaceMaterials)
            {
                const VkDescriptorBufferInfo materials{SurfaceMaterials->Buffer, 0, VK_WHOLE_SIZE};
                const VkWriteDescriptorSet write
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = skin.SkinningSet,
                    .dstBinding = 4,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                    .pBufferInfo = &materials,
                };
                vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            }
            vkCmdBindPipeline(Commands, VK_PIPELINE_BIND_POINT_COMPUTE, skin.SkinningPipeline);
            vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_COMPUTE, skin.SkinningLayout,
                0, 1, &skin.SkinningSet, 0, nullptr);
            vkCmdPushConstants(Commands, skin.SkinningLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
            const auto groups = (constants.VertexCount + kSkinningGroupSize - 1) / kSkinningGroupSize;
            vkCmdDispatch(Commands, std::min(groups, kSkinningMaxGroupsX),
                (groups + kSkinningMaxGroupsX - 1) / kSkinningMaxGroupsX, 1);
            skin.RayGeometryDirty = true;
            dispatched = true;
        }
        if (dispatched)
        {
            const bool rays = Device->SupportsRayQuery || Device->SupportsRayDispatch;
            const VkMemoryBarrier vertices
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT |
                    (rays ? VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR : 0u),
            };
            vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                    (rays ? VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR : 0u),
                0, 1, &vertices, 0, nullptr, 0, nullptr);
        }
    }

    void VulkanFrameTarget::PublishSkinning(std::span<const RhiSkinningJob> jobs)
    {
        for (const auto& job : jobs)
        {
            job.Geometry->m_state->SkinRevision = job.Revision;
        }
    }

    void VulkanFrameTarget::PublishRayScene()
    {
        if (ActiveRays)
        {
            for (auto& [mesh, acceleration] : ActiveRays->PendingMeshes)
            {
                mesh->RayGeometry = std::move(acceleration);
                mesh->RayGeometryDirty = false;
            }
            ActiveRays->PendingMeshes.clear();
        }
        RayCache = std::move(ActiveRays);
    }

    std::unique_ptr<VulkanFrameTarget::SampledColorState> VulkanFrameTarget::CreateSampledColor(
        VkFormat format, bool hasDepth, VkExtent2D extent, bool storage)
    {
        const auto device = Device->Device;
        auto result = std::make_unique<SampledColorState>(device);
        result->Extent = extent;
        result->Format = format;
        result->Storage = storage;
        const auto writeUsage = storage ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        CreateImageAttachment(format, extent, writeUsage | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT, result->Image, result->Memory, result->View);
        if (!storage)
        {
            if (hasDepth)
            {
                CreateDepthAttachment(DepthFormat, extent, 0, result->DepthImage, result->DepthMemory, result->DepthView);
            }
            result->Pass = CreateColorPass(format, hasDepth ? DepthFormat : VK_FORMAT_UNDEFINED, true);
            const VkImageView views[]
            {
                result->View, result->DepthView,
            };
            const VkFramebufferCreateInfo framebuffer
            {
                .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .renderPass = result->Pass,
                .attachmentCount = hasDepth ? 2u : 1u,
                .pAttachments = views,
                .width = extent.width,
                .height = extent.height,
                .layers = 1,
            };
            Check(vkCreateFramebuffer(device, &framebuffer, nullptr, &result->Framebuffer), "Create sampled color framebuffer");
        }

        const VkDescriptorSetLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = hasDepth ? static_cast<uint32_t>(std::size(kSurfaceGBufferBindings)) : 1u,
            .pBindings = hasDepth ? kSurfaceGBufferBindings : &kGBufferBinding,
        };
        Check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &result->Layout), "Create sampled color set layout");
        const VkDescriptorPoolSize capacity[]
        {
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1},
            {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = 1,
            .poolSizeCount = hasDepth ? static_cast<uint32_t>(std::size(capacity)) : 1u,
            .pPoolSizes = capacity,
        };
        Check(vkCreateDescriptorPool(device, &pool, nullptr, &result->Pool), "Create sampled color descriptor pool");
        const VkDescriptorSetAllocateInfo allocation
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext = nullptr,
            .descriptorPool = result->Pool,
            .descriptorSetCount = 1,
            .pSetLayouts = &result->Layout,
        };
        Check(vkAllocateDescriptorSets(device, &allocation, &result->Set), "Allocate sampled color descriptor set");
        const VkDescriptorImageInfo image
        {
            .sampler = VK_NULL_HANDLE,
            .imageView = result->View,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        const VkWriteDescriptorSet write
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = nullptr,
            .dstSet = result->Set,
            .dstBinding = kGBufferBinding.binding,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .pImageInfo = &image,
            .pBufferInfo = nullptr,
            .pTexelBufferView = nullptr,
        };
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        return result;
    }

    void VulkanFrameTarget::CreateRayDispatchDescriptors(VkDescriptorSetLayout layout, std::size_t effect)
    {
        const auto device = Device->Device;
        auto descriptors = std::make_unique<RayDispatchDescriptors>(device);
        const VkDescriptorPoolSize sizes[]
        {
            {
                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3,
            },
            {
                VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1,
            },
            {
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2,
            },
            {
                VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
            },
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = 1,
            .poolSizeCount = static_cast<uint32_t>(std::size(sizes)),
            .pPoolSizes = sizes,
        };
        Check(vkCreateDescriptorPool(device, &pool, nullptr, &descriptors->Pool), "Create Vulkan ray dispatch pool");
        const VkDescriptorSetAllocateInfo allocation
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext = nullptr,
            .descriptorPool = descriptors->Pool,
            .descriptorSetCount = 1,
            .pSetLayouts = &layout,
        };
        Check(vkAllocateDescriptorSets(device, &allocation, &descriptors->Set), "Allocate Vulkan ray dispatch set");
        DispatchDescriptors[effect] = std::move(descriptors);
    }

    void VulkanFrameTarget::UpdateRayDispatchDescriptors(std::size_t effect, const RhiDrawCommand& draw)
    {
        const VkDescriptorImageInfo geometry
        {
            .sampler = VK_NULL_HANDLE,
            .imageView = GBuffer->View,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        const VkDescriptorImageInfo visibility
        {
            .sampler = VK_NULL_HANDLE,
            .imageView = EffectOutputs[effect]->View,
            .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
        };
        const VkDescriptorImageInfo baseColor
        {
            .sampler = VK_NULL_HANDLE,
            .imageView = draw.Texture ? draw.Texture->m_state->View : GBuffer->View,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        const VkDescriptorImageInfo sceneColor
        {
            .sampler = VK_NULL_HANDLE,
            .imageView = draw.RayTransparency ? draw.RayTransparency->SceneColor->m_state->View : GBuffer->View,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        const VkWriteDescriptorSetAccelerationStructureKHR acceleration
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
            .pNext = nullptr,
            .accelerationStructureCount = 1,
            .pAccelerationStructures = &ActiveRays->Acceleration->Handle,
        };
        const VkDescriptorBufferInfo surfaces
        {
            .buffer = ActiveRays->Surfaces->Buffer,
            .offset = 0,
            .range = VK_WHOLE_SIZE,
        };
        const VkDescriptorBufferInfo materials{SurfaceMaterials->Buffer, 0, VK_WHOLE_SIZE};
        std::array<VkWriteDescriptorSet, std::size(kRayDispatchBindings)> writes;
        for (std::size_t index = 0; index < writes.size(); ++index)
        {
            writes[index] = VkWriteDescriptorSet
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = DispatchDescriptors[effect]->Set,
                .dstBinding = kRayDispatchBindings[index].binding,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = kRayDispatchBindings[index].descriptorType,
                .pImageInfo = nullptr,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            };
        }
        writes[0].pImageInfo = &geometry;
        writes[1].pNext = &acceleration;
        writes[2].pBufferInfo = &surfaces;
        writes[3].pImageInfo = &visibility;
        writes[4].pImageInfo = &baseColor;
        writes[5].pImageInfo = &sceneColor;
        writes[6].pBufferInfo = &materials;
        vkUpdateDescriptorSets(Device->Device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }

    void VulkanFrameTarget::RecordSceneEffects(uint32_t index, const std::array<float, 4>& clearColor,
        const RhiFramePasses& scene)
    {
        const auto opaqueScenePasses = scene.GetOpaqueScenePasses();
        for (const auto kind : RhiFramePasses::EffectOrder)
        {
            if (kind == RhiLightingEffect::Transparency && !opaqueScenePasses.empty())
            {
                GpuTimer.Start(Commands, RhiGpuPass::SceneColor);
                for (const auto& pass : opaqueScenePasses)
                {
                    Record(index, clearColor, pass.Commands, false, pass.Target.get(), false);
                }
            }
            RecordLightingEffects(scene.LightingEffects[LightingEffectIndex(kind)], scene.DepthMap);
        }
        if (opaqueScenePasses.empty())
        {
            GpuTimer.Start(Commands, RhiGpuPass::SceneColor);
        }
    }

    void VulkanFrameTarget::RecordLightingEffects(std::span<const RhiDrawCommand> draws, const RhiDepthMapPass& depthMap)
    {
        if (draws.empty())
        {
            return;
        }
        const auto pass = kLightingGpuPasses[LightingEffectIndex(draws.front().Pipeline->m_lightingEffect)];
        GpuTimer.Start(Commands, pass);
        if (pass == RhiGpuPass::Shadow && !depthMap.Commands.empty())
        {
            RecordDepthMap(depthMap);
        }
        if (draws.front().Pipeline->m_dispatchesRays)
        {
            RecordRayDispatch(draws);
        }
        else
        {
            RecordSampledColor(draws, EffectOutputs[LightingEffectIndex(draws.front().Pipeline->m_lightingEffect)].get());
        }
        GpuTimer.End(Commands, pass);
    }

    void VulkanFrameTarget::RecordRayDispatch(std::span<const RhiDrawCommand> draws)
    {
        const auto effect = LightingEffectIndex(draws.front().Pipeline->m_lightingEffect);
        UpdateRayDispatchDescriptors(effect, draws.front());
        const auto makeBarrier = [](VkImage image)
        {
            return VkImageMemoryBarrier
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image,
                .subresourceRange =
                {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
            };
        };
        VkImageMemoryBarrier outputs[]
        {
            makeBarrier(EffectOutputs[effect]->Image),
        };
        constexpr auto kRayStage = VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR;
        vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kRayStage,
            0, 0, nullptr, 0, nullptr, static_cast<uint32_t>(std::size(outputs)), outputs);

        const VkStridedDeviceAddressRegionKHR noCallable
        {
        };
        for (const auto& draw : draws)
        {
            const auto& pipeline = *draw.Pipeline->m_state;
            vkCmdBindPipeline(Commands, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pipeline.Pipeline);
            vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, pipeline.Layout,
                0, 1, &DispatchDescriptors[effect]->Set, 0, nullptr);

            const auto rowsPerDispatch = pipeline.MaxRayDispatchInvocations / draw.Viewport.Width;
            if (rowsPerDispatch == 0)
            {
                throw std::length_error("Viewport width exceeds Vulkan ray dispatch capacity.");
            }

            const auto& tables = pipeline.ShaderTableRegions;
            auto constants = draw.Constants;
            for (uint32_t row = 0; row < draw.Viewport.Height;)
            {
                const auto rows = std::min(rowsPerDispatch, draw.Viewport.Height - row);
                // The raygen shader reads the stripe's Y offset from CameraPosition.w.
                constants.back() = static_cast<float>(row);
                vkCmdPushConstants(Commands, pipeline.Layout, VK_SHADER_STAGE_RAYGEN_BIT_KHR,
                    0, sizeof(constants), constants.data());
                Device->TraceRays(Commands, &tables[0], &tables[1], &tables[2], &noCallable,
                    draw.Viewport.Width, rows, 1);
                row += rows;
            }
        }

        for (auto& output : outputs)
        {
            output.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            output.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            output.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            output.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        }
        vkCmdPipelineBarrier(Commands, kRayStage, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0, 0, nullptr, 0, nullptr, static_cast<uint32_t>(std::size(outputs)), outputs);
    }

    void VulkanFrameTarget::RecordSampledColor(std::span<const RhiDrawCommand> draws, const SampledColorState* target)
    {
        if (target == GBuffer.get())
        {
            GpuTimer.Start(Commands, RhiGpuPass::GBuffer);
        }
        const VkClearValue clears[]
        {
            {
                .color =
                {
                    .float32 =
                    {
                        0.0f, 0.0f, 0.0f, -1.0f,
                    },
                },
            },
            {
                .depthStencil =
                {
                    .depth = 1.0f,
                    .stencil = 0,
                },
            },
        };
        const VkRenderPassBeginInfo render
        {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .pNext = nullptr,
            .renderPass = target->Pass,
            .framebuffer = target->Framebuffer,
            .renderArea =
            {
                .offset =
                {
                },
                .extent = target->Extent,
            },
            .clearValueCount = target->DepthView ? 2u : 1u,
            .pClearValues = clears,
        };
        vkCmdBeginRenderPass(Commands, &render, VK_SUBPASS_CONTENTS_INLINE);
        EncodeDraws(draws);
        vkCmdEndRenderPass(Commands);
        if (target == GBuffer.get())
        {
            GpuTimer.End(Commands, RhiGpuPass::GBuffer);
        }
    }

    void VulkanFrameTarget::CreateDepthMap()
    {
        const auto device = Device->Device;
        auto result = std::make_unique<DepthMapState>();
        result->Device = device;
        constexpr auto kRequired = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        for (const auto format : { VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM })
        {
            VkFormatProperties properties;
            vkGetPhysicalDeviceFormatProperties(Device->PhysicalDevice, format, &properties);
            if ((properties.optimalTilingFeatures & kRequired) == kRequired)
            {
                result->Format = format;
                break;
            }
        }
        if (result->Format == VK_FORMAT_UNDEFINED)
        {
            throw std::runtime_error("No sampleable Vulkan depth attachment format is available.");
        }

        constexpr auto size = RhiDepthMapPass::kResolution;
        CreateDepthAttachment(result->Format, VkExtent2D(size, size), VK_IMAGE_USAGE_SAMPLED_BIT,
            result->Image, result->Memory, result->View);
        const VkAttachmentDescription attachment
        {
            .flags = 0,
            .format = result->Format,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
        };
        const VkAttachmentReference depth
        {
            .attachment = 0,
            .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        };
        const VkSubpassDescription subpass
        {
            .flags = 0,
            .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
            .inputAttachmentCount = 0,
            .pInputAttachments = nullptr,
            .colorAttachmentCount = 0,
            .pColorAttachments = nullptr,
            .pResolveAttachments = nullptr,
            .pDepthStencilAttachment = &depth,
            .preserveAttachmentCount = 0,
            .pPreserveAttachments = nullptr,
        };
        const VkSubpassDependency dependency
        {
            .srcSubpass = 0,
            .dstSubpass = VK_SUBPASS_EXTERNAL,
            .srcStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .dependencyFlags = 0,
        };
        const VkRenderPassCreateInfo pass
        {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .attachmentCount = 1,
            .pAttachments = &attachment,
            .subpassCount = 1,
            .pSubpasses = &subpass,
            .dependencyCount = 1,
            .pDependencies = &dependency,
        };
        Check(vkCreateRenderPass(device, &pass, nullptr, &result->Pass), "Create depth map pass");
        const VkFramebufferCreateInfo framebuffer
        {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .renderPass = result->Pass,
            .attachmentCount = 1,
            .pAttachments = &result->View,
            .width = size,
            .height = size,
            .layers = 1,
        };
        Check(vkCreateFramebuffer(device, &framebuffer, nullptr, &result->Framebuffer), "Create depth map framebuffer");

        const VkDescriptorSetLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = 1,
            .pBindings = &kGBufferBinding,
        };
        Check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &result->Layout), "Create depth map layout");
        const VkDescriptorPoolSize sizes[]
        {
            {
                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
            },
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = 1,
            .poolSizeCount = 1,
            .pPoolSizes = sizes,
        };
        Check(vkCreateDescriptorPool(device, &pool, nullptr, &result->Pool), "Create depth map descriptor pool");
        const VkDescriptorSetAllocateInfo set
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext = nullptr,
            .descriptorPool = result->Pool,
            .descriptorSetCount = 1,
            .pSetLayouts = &result->Layout,
        };
        Check(vkAllocateDescriptorSets(device, &set, &result->Set), "Allocate depth map descriptors");
        const VkDescriptorImageInfo imageInfo
        {
            .sampler = VK_NULL_HANDLE,
            .imageView = result->View,
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
        };
        const VkWriteDescriptorSet writes[]
        {
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = result->Set,
                .dstBinding = 0,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .pImageInfo = &imageInfo,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
        };
        vkUpdateDescriptorSets(device, 1, writes, 0, nullptr);
        DepthMap = std::move(result);
    }

    void VulkanFrameTarget::RecordDepthMap(const RhiDepthMapPass& depthMap)
    {
        const VkClearValue clear
        {
            .depthStencil =
            {
                .depth = 1.0f,
                .stencil = 0,
            },
        };
        constexpr auto size = RhiDepthMapPass::kResolution;
        const VkRenderPassBeginInfo pass
        {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .pNext = nullptr,
            .renderPass = DepthMap->Pass,
            .framebuffer = DepthMap->Framebuffer,
            .renderArea =
            {
                .offset =
                {
                },
                .extent =
                {
                    size, size,
                },
            },
            .clearValueCount = 1,
            .pClearValues = &clear,
        };
        vkCmdBeginRenderPass(Commands, &pass, VK_SUBPASS_CONTENTS_INLINE);
        EncodeDraws(depthMap.Commands);
        vkCmdEndRenderPass(Commands);
    }

    void VulkanFrameTarget::PrepareEffectLayouts(const RhiFramePasses& scene)
    {
        for (std::size_t index = 0; index < kLightingEffectCount; ++index)
        {
            if (!scene.LightingEffects[index].empty() || !EffectOutputs[index])
            {
                continue;
            }
            const VkImageMemoryBarrier barrier
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = EffectOutputs[index]->Image,
                .subresourceRange =
                {
                    VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1,
                },
            };
            vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
    }

    void VulkanFrameTarget::PrepareFrame(std::span<const RhiDrawCommand> commands, const RhiFramePasses& scene)
    {
        if (RayCache)
        {
            RayCache->Temporary.clear();
        }
        if (!scene.DepthMap.Commands.empty())
        {
            if (!DepthMap)
            {
                CreateDepthMap();
            }
            constexpr auto size = RhiDepthMapPass::kResolution;
            PrepareDraws(scene.DepthMap.Commands, DepthMap->Format, DepthMap->Pass, VkExtent2D(size, size));
        }
        if (!scene.SurfaceMaterials.empty())
        {
            const auto bytes = scene.SurfaceMaterials.size() * sizeof(RhiRaySurfaceRow);
            const auto device = Device->Device;
            if (bytes > SurfaceMaterialCapacity)
            {
                VkPhysicalDeviceProperties properties;
                vkGetPhysicalDeviceProperties(Device->PhysicalDevice, &properties);
                if (bytes > properties.limits.maxStorageBufferRange)
                {
                    throw std::length_error("Surface material buffer exceeds Vulkan storage buffer limits.");
                }
                SurfaceMaterials = CreateVulkanRayBuffer(device, Device->PhysicalDevice, bytes,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, false);
                SurfaceMaterialCapacity = bytes;
            }
            void* mapped = nullptr;
            Check(vkMapMemory(device, SurfaceMaterials->Memory, 0, bytes, 0, &mapped), "Map surface materials");
            std::memcpy(mapped, scene.SurfaceMaterials.data(), bytes);
            vkUnmapMemory(device, SurfaceMaterials->Memory);
        }
        if (scene.UsesGBuffer)
        {
            if (!GBuffer)
            {
                GBuffer = CreateSampledColor(kGBufferFormat, true, Extent);
            }
            if (SurfaceMaterials)
            {
                const VkDescriptorBufferInfo materials{SurfaceMaterials->Buffer, 0, VK_WHOLE_SIZE};
                const VkWriteDescriptorSet write
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstSet = GBuffer->Set,
                    .dstBinding = kSurfaceGBufferBindings[1].binding,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                    .pBufferInfo = &materials,
                };
                vkUpdateDescriptorSets(Device->Device, 1, &write, 0, nullptr);
            }
            PrepareDraws(scene.GBuffer, kGBufferFormat, GBuffer->Pass, Extent);
        }
        for (std::size_t effect = 0; effect < kLightingEffectCount; ++effect)
        {
            const auto& draws = scene.LightingEffects[effect];
            if (effect >= LightingEffectIndex(RhiLightingEffect::Transparency) && draws.empty())
            {
                continue;
            }
            const bool dispatch = !draws.empty() && draws.front().Pipeline->m_dispatchesRays;
            const auto format = dispatch ? kRayDispatchFormat :
                (effect >= LightingEffectIndex(RhiLightingEffect::Reflection) ? VK_FORMAT_R16G16B16A16_SFLOAT : kRayVisibilityFormat);
            if (scene.UsesGBuffer && (!EffectOutputs[effect] || EffectOutputs[effect]->Format != format ||
                EffectOutputs[effect]->Storage != dispatch))
            {
                auto replacement = CreateSampledColor(format, false, Extent, dispatch);
                DispatchDescriptors[effect].reset();
                EffectOutputs[effect] = std::move(replacement);
            }
            if (draws.empty())
            {
                continue;
            }
            const auto& pipeline = *draws.front().Pipeline;
            if (dispatch)
            {
                if (!DispatchDescriptors[effect])
                {
                    CreateRayDispatchDescriptors(pipeline.m_state->SceneInputLayout, effect);
                }
            }
            else
            {
                PrepareDraws(draws, format, EffectOutputs[effect]->Pass, Extent);
            }
        }
        for (const auto& pass : scene.TexturePasses)
        {
            const auto& texture = *pass.Target->m_state;
            PrepareDraws(pass.Commands, texture.Format, texture.Pass,
                VkExtent2D(texture.Width, texture.Height));
        }
        for (const auto& pass : scene.GetOpaqueScenePasses())
        {
            const auto& texture = *pass.Target->m_state;
            PrepareDraws(pass.Commands, texture.Format, texture.Pass, Extent);
        }
        if (scene.SceneColorTarget)
        {
            const auto& texture = *scene.SceneColorTarget->m_state;
            PrepareDraws(commands, texture.Format, texture.Pass, Extent);
            for (const auto& post : scene.PostProcess)
            {
                const auto* output = post.Target ? post.Target->m_state.get() : nullptr;
                PrepareDraws(post.Commands, output ? output->Format : Format,
                    output ? output->Pass : RenderPass, output ? VkExtent2D(output->Width, output->Height) : Extent);
            }
        }
        else
        {
            PrepareDraws(commands, Format, RenderPass, Extent);
        }
        PrepareDraws(scene.Overlay, Format, OverlayPass, Extent);
    }

    void VulkanFrameTarget::PrepareDraws(std::span<const RhiDrawCommand> commands, VkFormat format,
        VkRenderPass pass, VkExtent2D extent)
    {
        for (const auto& draw : commands)
        {
            if (!draw.Viewport.Fits(extent.width, extent.height))
            {
                throw std::invalid_argument("Draw viewport is outside the Vulkan frame extent.");
            }
            draw.Pipeline->m_state->Prepare(format, pass);
        }
    }

    void VulkanFrameTarget::BeginCommands()
    {
        Check(vkResetCommandBuffer(Commands, 0), "vkResetCommandBuffer");
        const VkCommandBufferBeginInfo begin
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            .pInheritanceInfo = nullptr,
        };
        Check(vkBeginCommandBuffer(Commands, &begin), "vkBeginCommandBuffer");
    }

    void VulkanFrameTarget::Record(uint32_t index, const std::array<float, 4>& clearColor,
        std::span<const RhiDrawCommand> commands, bool loadColor, RhiTexture* output, bool profile)
    {
        const auto pass = loadColor ? RhiGpuPass::Overlay : RhiGpuPass::SceneColor;
        const VkClearValue clears[]
        {
            {
                .color =
                {
                    .float32 =
                    {
                        clearColor[0], clearColor[1], clearColor[2], clearColor[3],
                    },
                },
            },
            {
                .depthStencil =
                {
                    .depth = 1.0f,
                    .stencil = 0,
                },
            },
        };
        const VkRenderPassBeginInfo render
        {
            .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .pNext = nullptr,
            .renderPass = output ? output->m_state->Pass : (loadColor ? OverlayPass : RenderPass),
            .framebuffer = output ? output->m_state->Framebuffer : Framebuffers[index],
            .renderArea =
            {
                .offset =
                {
                },
                .extent = output ? VkExtent2D(output->m_state->Width, output->m_state->Height) : Extent,
            },
            .clearValueCount = 2,
            .pClearValues = clears,
        };
        vkCmdBeginRenderPass(Commands, &render, VK_SUBPASS_CONTENTS_INLINE);
        EncodeDraws(commands);
        vkCmdEndRenderPass(Commands);
        if (profile)
        {
            GpuTimer.End(Commands, pass);
        }
    }

    void VulkanFrameTarget::RecordPostProcess(uint32_t index, const std::array<float, 4>& clearColor, const RhiFramePasses& scene)
    {
        constexpr std::array<float, 4> transparent
        {
        };
        for (std::size_t passIndex = 0; passIndex < scene.PostProcess.size(); ++passIndex)
        {
            const auto& pass = scene.PostProcess[passIndex];
            if (scene.StartsPostProcessTiming(passIndex))
            {
                GpuTimer.Start(Commands, *pass.Timing);
            }
            Record(index, pass.Target ? transparent : clearColor, pass.Commands, false, pass.Target.get(), false);
            if (scene.EndsPostProcessTiming(passIndex))
            {
                GpuTimer.End(Commands, *pass.Timing);
            }
        }
    }

    void VulkanFrameTarget::RecordTexturePasses(const RhiFramePasses& scene)
    {
        GpuTimer.Start(Commands, RhiGpuPass::Overlay);
        for (const auto& pass : scene.TexturePasses)
        {
            const auto& texture = *pass.Target->m_state;
            const VkClearValue clear
            {
                .color =
                {
                    .float32 =
                    {
                        0, 0, 0, 0,
                    },
                },
            };
            const VkRenderPassBeginInfo begin
            {
                .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                .renderPass = texture.Pass,
                .framebuffer = texture.Framebuffer,
                .renderArea =
                {
                    .extent =
                    {
                        texture.Width, texture.Height,
                    },
                },
                .clearValueCount = 1,
                .pClearValues = &clear,
            };
            vkCmdBeginRenderPass(Commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
            EncodeDraws(pass.Commands);
            vkCmdEndRenderPass(Commands);
        }
    }

    void VulkanFrameTarget::EncodeDraws(std::span<const RhiDrawCommand> commands)
    {
        for (const auto& draw : commands)
        {
            const auto& pipeline = *draw.Pipeline->m_state;
            const VkViewport viewport
            {
                static_cast<float>(draw.Viewport.X), static_cast<float>(draw.Viewport.Y),
                static_cast<float>(draw.Viewport.Width), static_cast<float>(draw.Viewport.Height), 0.0f, 1.0f,
            };
            const VkRect2D scissor
            {
                {
                    static_cast<int32_t>(draw.Viewport.X), static_cast<int32_t>(draw.Viewport.Y),
                },
                {
                    draw.Viewport.Width, draw.Viewport.Height,
                },
            };
            vkCmdBindPipeline(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Pipeline);
            if (pipeline.TextureSet)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &pipeline.TextureSet, 0, nullptr);
            }
            if (draw.Texture)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &draw.Texture->m_state->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesDepthMap)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &DepthMap->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesGBuffer || draw.Pipeline->m_usesSurfaceMaterials)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    1, 1, &GBuffer->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_colorSource)
            {
                const auto& source = EffectOutputs[LightingEffectIndex(*draw.Pipeline->m_colorSource)];
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &source->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesVisibility)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &EffectOutputs[0]->Set, 0, nullptr);
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    3, 1, &EffectOutputs[1]->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesReflections)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    2, 1, &EffectOutputs[2]->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesRayScene)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    2, 1, &ActiveRays->Set, 0, nullptr);
                if (draw.RayTransparency)
                {
                    vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                        3, 1, &draw.RayTransparency->SceneColor->m_state->Set, 0, nullptr);
                    if (draw.Pipeline->m_writesHdrSceneColor)
                    {
                        const auto& extra = draw.RayTransparency->SurfaceConstants;
                        vkCmdPushConstants(Commands, pipeline.Layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                            sizeof(draw.Constants), sizeof(extra), extra.data());
                    }
                }
            }
            vkCmdSetViewport(Commands, 0, 1, &viewport);
            vkCmdSetScissor(Commands, 0, 1, &scissor);
            if (pipeline.HasVertices)
            {
                const VkDeviceSize offset = 0;
                vkCmdBindVertexBuffers(Commands, 0, 1, &pipeline.VertexBuffer, &offset);
            }
            if (draw.ConstantCount != 0)
            {
                vkCmdPushConstants(Commands, pipeline.Layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                    0, draw.ConstantCount * sizeof(float), draw.Constants.data());
            }
            vkCmdDraw(Commands, draw.VertexCount, 1, draw.FirstVertex, 0);
        }

    }

    struct RhiSwapchain::State final : VulkanFrameTarget
    {
    };

    RhiSwapchain::RhiSwapchain() noexcept = default;
    RhiSwapchain::~RhiSwapchain() noexcept = default;

    void RhiSwapchain::Initialize(RhiDevice& device)
    {
        if (m_state || !device.IsInitialized() || device.m_state->Surface == VK_NULL_HANDLE)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        auto state = std::make_unique<State>();
        state->Device = device.m_state;
        state->Initialize();
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(state);
    }

    void RhiSwapchain::PresentNative(uint32_t width, uint32_t height,
        const std::array<float, 4>& clearColor, std::span<const RhiDrawCommand> commands,
        const RhiFramePasses& scene)
    {
        check(m_state);

        if (width == 0 || height == 0)
        {
            return;
        }

        auto& state = *m_state;
        const auto device = state.Device->Device;
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            if (state.Swapchain == VK_NULL_HANDLE || state.NeedsRecreate || state.Width != width || state.Height != height)
            {
                if (!state.Recreate(width, height))
                {
                    return;
                }
            }

            // Wait before reusing the command buffer or growing the depth-map transform storage.
            Check(vkWaitForFences(device, 1, &state.Fence, VK_TRUE, 10000000000ULL), "Wait frame fence");
            state.PrepareFrame(commands, scene);
            uint32_t index = 0;
            const auto acquired = vkAcquireNextImageKHR(device, state.Swapchain, std::numeric_limits<uint64_t>::max(),
                state.Acquired, VK_NULL_HANDLE, &index);
            if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
            {
                state.NeedsRecreate = true;
                continue;
            }

            if (acquired != VK_SUBOPTIMAL_KHR)
            {
                Check(acquired, "vkAcquireNextImageKHR");
            }

            state.BeginCommands();
            state.GpuTimer.Begin(state.Device->PhysicalDevice, device, state.Device->GraphicsFamily, state.Commands, scene.Profiler);
            state.GpuTimer.Start(state.Commands, RhiGpuPass::Total);
            state.RecordSkinning(scene.Skinning);
            state.RecordRayScene(scene.RayInstances);
            VkImageMemoryBarrier barrier
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                .oldLayout = state.Initialized[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = state.Images[index],
                .subresourceRange =
                {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
            };
            // Match the acquire semaphore's wait stage so the layout transition cannot run before acquisition.
            vkCmdPipelineBarrier(state.Commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
            state.PrepareEffectLayouts(scene);
            if (scene.UsesGBuffer)
            {
                state.RecordSampledColor(scene.GBuffer, state.GBuffer.get());
            }
            state.RecordSceneEffects(index, clearColor, scene);
            state.Record(index, clearColor, commands, false, scene.SceneColorTarget.get());
            state.RecordPostProcess(index, clearColor, scene);
            if (!scene.Overlay.empty() || !scene.TexturePasses.empty())
            {
                state.RecordTexturePasses(scene);
                state.Record(index, clearColor, scene.Overlay, true);
            }
            barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = 0;
            vkCmdPipelineBarrier(state.Commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
            state.GpuTimer.End(state.Commands, RhiGpuPass::Total);
            Check(vkEndCommandBuffer(state.Commands), "vkEndCommandBuffer");
            Check(vkResetFences(device, 1, &state.Fence), "vkResetFences");
            const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            const VkSubmitInfo submit
            {
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                .pNext = nullptr,
                .waitSemaphoreCount = 1,
                .pWaitSemaphores = &state.Acquired,
                .pWaitDstStageMask = &waitStage,
                .commandBufferCount = 1,
                .pCommandBuffers = &state.Commands,
                .signalSemaphoreCount = 1,
                .pSignalSemaphores = &state.Finished[index],
            };
            Check(vkQueueSubmit(state.Device->GraphicsQueue, 1, &submit, state.Fence), "vkQueueSubmit");
            state.GpuTimer.MarkSubmitted();
            state.PublishSkinning(scene.Skinning);
            state.PublishRayScene();
            state.Initialized[index] = true;
            const VkPresentInfoKHR present
            {
                .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                .pNext = nullptr,
                .waitSemaphoreCount = 1,
                .pWaitSemaphores = &state.Finished[index],
                .swapchainCount = 1,
                .pSwapchains = &state.Swapchain,
                .pImageIndices = &index,
                .pResults = nullptr,
            };
            const auto result = vkQueuePresentKHR(state.Device->GraphicsQueue, &present);
            // Android can report SUBOPTIMAL on every frame for a deliberate transform
            // mismatch. Resize and OUT_OF_DATE still force swapchain recreation.
            state.NeedsRecreate = result == VK_ERROR_OUT_OF_DATE_KHR ||
                (!state.UsesCompositorRotation && (acquired == VK_SUBOPTIMAL_KHR || result == VK_SUBOPTIMAL_KHR));
            if (result == VK_ERROR_OUT_OF_DATE_KHR)
            {
                continue;
            }

            if (result != VK_SUBOPTIMAL_KHR)
            {
                Check(result, "vkQueuePresentKHR");
            }

            return;
        }

        // A resize can invalidate each attempt. The next frame retries with a fresh extent.
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        CancelFrame();
        m_state.reset();
        m_deviceIdentity = nullptr;
        m_recording = false;
    }

    struct RhiOffscreenTarget::State final : VulkanFrameTarget
    {
        void Allocate(uint32_t width, uint32_t height)
        {
            constexpr auto kColorFormat = VK_FORMAT_R8G8B8A8_SRGB;
            const auto device = Device->Device;
            const VkImageCreateInfo image
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .imageType = VK_IMAGE_TYPE_2D,
                .format = kColorFormat,
                .extent =
                {
                    .width = width,
                    .height = height,
                    .depth = 1,
                },
                .mipLevels = 1,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr,
                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            };
            Check(vkCreateImage(device, &image, nullptr, &OffscreenColor), "Create offscreen color image");
            VkMemoryRequirements imageRequirements;
            vkGetImageMemoryRequirements(device, OffscreenColor, &imageRequirements);
            const VkMemoryAllocateInfo imageAllocation
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .pNext = nullptr,
                .allocationSize = imageRequirements.size,
                .memoryTypeIndex = FindMemoryType(imageRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
            };
            Check(vkAllocateMemory(device, &imageAllocation, nullptr, &OffscreenMemory), "Allocate offscreen color memory");
            Check(vkBindImageMemory(device, OffscreenColor, OffscreenMemory, 0), "Bind offscreen color memory");

            const VkBufferCreateInfo buffer
            {
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .size = static_cast<VkDeviceSize>(width) * height * 4,
                .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr,
            };
            Check(vkCreateBuffer(device, &buffer, nullptr, &Readback), "Create offscreen readback buffer");
            VkMemoryRequirements bufferRequirements;
            vkGetBufferMemoryRequirements(device, Readback, &bufferRequirements);
            const VkMemoryAllocateInfo bufferAllocation
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .pNext = nullptr,
                .allocationSize = bufferRequirements.size,
                .memoryTypeIndex = FindMemoryType(bufferRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT),
            };
            Check(vkAllocateMemory(device, &bufferAllocation, nullptr, &ReadbackMemory), "Allocate readback memory");
            Check(vkBindBufferMemory(device, Readback, ReadbackMemory, 0), "Bind readback memory");

            Extent = VkExtent2D
            {
                .width = width,
                .height = height,
            };
            Images.push_back(OffscreenColor);
            CreateAttachments(kColorFormat);
        }

        std::vector<uint8_t> Read(const std::array<float, 4>& clearColor, std::span<const RhiDrawCommand> commands,
            const RhiFramePasses& scene)
        {
            auto device = Device->Device;
            PrepareFrame(commands, scene);
            BeginCommands();
            GpuTimer.Begin(Device->PhysicalDevice, device, Device->GraphicsFamily, Commands, scene.Profiler);
            GpuTimer.Start(Commands, RhiGpuPass::Total);
            RecordSkinning(scene.Skinning);
            RecordRayScene(scene.RayInstances);

            VkImageMemoryBarrier barrier
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = OffscreenColor,
                .subresourceRange =
                {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
            };
            // Each read waits for its submission. The next frame discards the previous color.
            vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
            PrepareEffectLayouts(scene);
            if (scene.UsesGBuffer)
            {
                RecordSampledColor(scene.GBuffer, GBuffer.get());
            }
            RecordSceneEffects(0, clearColor, scene);
            Record(0, clearColor, commands, false, scene.SceneColorTarget.get());
            RecordPostProcess(0, clearColor, scene);
            if (!scene.Overlay.empty() || !scene.TexturePasses.empty())
            {
                RecordTexturePasses(scene);
                Record(0, clearColor, scene.Overlay, true);
            }

            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);

            const VkBufferImageCopy copy
            {
                .bufferOffset = 0,
                .bufferRowLength = 0,
                .bufferImageHeight = 0,
                .imageSubresource =
                {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .mipLevel = 0,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
                .imageOffset =
                {
                },
                .imageExtent =
                {
                    .width = Extent.width,
                    .height = Extent.height,
                    .depth = 1,
                },
            };
            vkCmdCopyImageToBuffer(Commands, OffscreenColor, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, Readback, 1, &copy);

            const VkBufferMemoryBarrier hostBarrier
            {
                .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                .pNext = nullptr,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .buffer = Readback,
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            };
            vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                0, 0, nullptr, 1, &hostBarrier, 0, nullptr);
            GpuTimer.End(Commands, RhiGpuPass::Total);
            Check(vkEndCommandBuffer(Commands), "End offscreen frame");
            Check(vkResetFences(device, 1, &Fence), "Reset offscreen fence");
            const VkSubmitInfo submit
            {
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                .pNext = nullptr,
                .waitSemaphoreCount = 0,
                .pWaitSemaphores = nullptr,
                .pWaitDstStageMask = nullptr,
                .commandBufferCount = 1,
                .pCommandBuffers = &Commands,
                .signalSemaphoreCount = 0,
                .pSignalSemaphores = nullptr,
            };
            Check(vkQueueSubmit(Device->GraphicsQueue, 1, &submit, Fence), "Submit offscreen frame");
            GpuTimer.MarkSubmitted();
            PublishSkinning(scene.Skinning);
            PublishRayScene();
            Check(vkWaitForFences(device, 1, &Fence, VK_TRUE, 10000000000ULL), "Wait for offscreen frame");
            GpuTimer.Publish();

            std::vector<uint8_t> pixels(static_cast<size_t>(Extent.width) * Extent.height * 4);
            void* mapped = nullptr;
            Check(vkMapMemory(device, ReadbackMemory, 0, VK_WHOLE_SIZE, 0, &mapped), "Map offscreen pixels");
            const VkMappedMemoryRange range
            {
                .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .pNext = nullptr,
                .memory = ReadbackMemory,
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            };
            const auto invalidated = vkInvalidateMappedMemoryRanges(device, 1, &range);
            if (invalidated == VK_SUCCESS)
            {
                std::memcpy(pixels.data(), mapped, pixels.size());
            }
            vkUnmapMemory(device, ReadbackMemory);
            Check(invalidated, "Invalidate offscreen pixels");
            return pixels;
        }
    };

    RhiOffscreenTarget::RhiOffscreenTarget() noexcept = default;
    RhiOffscreenTarget::~RhiOffscreenTarget() noexcept = default;

    void RhiOffscreenTarget::Initialize(RhiDevice& device)
    {
        if (m_state || !device.IsInitialized() || device.m_state->Surface != VK_NULL_HANDLE)
        {
            throw std::logic_error("A fresh offscreen target and a headless device are required.");
        }

        auto state = std::make_unique<State>();
        state->Device = device.m_state;
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(state);
    }

    std::vector<uint8_t> RhiOffscreenTarget::ReadPixels()
    {
        EndRecording();
        try
        {
            if (m_state->Extent.width != m_width || m_state->Extent.height != m_height)
            {
                auto resized = std::make_unique<State>();
                resized->Device = m_state->Device;
                resized->Initialize();
                resized->Allocate(m_width, m_height);
                m_state = std::move(resized);
            }

            auto pixels = m_state->Read(m_clearColor, m_framePasses.SceneColor, m_framePasses);
            CancelFrame();
            return pixels;
        }
        catch (...)
        {
            // A failed submission may have left commands in flight.
            vkDeviceWaitIdle(m_state->Device->Device);
            CancelFrame();
            throw;
        }
    }

    void RhiOffscreenTarget::Shutdown() noexcept
    {
        CancelFrame();
        m_state.reset();
        m_deviceIdentity = nullptr;
    }
}
