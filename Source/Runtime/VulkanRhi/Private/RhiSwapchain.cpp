#include "RhiSwapchain.h"
#include "RhiOffscreenTarget.h"
#include "RhiDeviceState.h"
#include "RhiPipelineState.h"
#include "RhiTextureState.h"

#include <algorithm>
#include <cstring>
#include <limits>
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
        VkExtent2D Extent
        {
        };
        VkImage OffscreenColor = VK_NULL_HANDLE;
        VkDeviceMemory OffscreenMemory = VK_NULL_HANDLE;
        VkBuffer Readback = VK_NULL_HANDLE;
        VkDeviceMemory ReadbackMemory = VK_NULL_HANDLE;
        VkRenderPass RenderPass = VK_NULL_HANDLE;
        VkFormat Format = VK_FORMAT_UNDEFINED;
        VkImage DepthImage = VK_NULL_HANDLE;
        VkDeviceMemory DepthMemory = VK_NULL_HANDLE;
        VkImageView DepthView = VK_NULL_HANDLE;
        std::vector<VkImageView> Views;
        std::vector<VkFramebuffer> Framebuffers;

        void CreatePipeline(RhiPipeline::State& pipeline)
        {
            if (pipeline.VertexShader == VK_NULL_HANDLE)
            {
                return;
            }

            const VkPipelineShaderStageCreateInfo stages[]
            {
                {
                    VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                    VK_SHADER_STAGE_VERTEX_BIT, pipeline.VertexShader, pipeline.VertexEntry.c_str(), nullptr,
                },
                {
                    VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                    VK_SHADER_STAGE_FRAGMENT_BIT, pipeline.PixelShader, pipeline.PixelEntry.c_str(), nullptr,
                },
            };
            const VkVertexInputBindingDescription binding
            {
                0, sizeof(RhiVertex), VK_VERTEX_INPUT_RATE_VERTEX,
            };
            const VkVertexInputAttributeDescription attributes[]
            {
                {
                    0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0,
                },
                {
                    1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RhiVertex, Color),
                },
                {
                    2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RhiVertex, Normal),
                },
            };
            const VkPipelineVertexInputStateCreateInfo vertexInput
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .vertexBindingDescriptionCount = pipeline.HasVertices ? 1u : 0u,
                .pVertexBindingDescriptions = pipeline.HasVertices ? &binding : nullptr,
                .vertexAttributeDescriptionCount = pipeline.HasVertices ? (pipeline.UsesVertexNormal ? 3u : 2u) : 0u,
                .pVertexAttributeDescriptions = pipeline.HasVertices ? attributes : nullptr,
            };
            const VkPipelineInputAssemblyStateCreateInfo assembly
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                .primitiveRestartEnable = 0,
            };
            const VkPipelineViewportStateCreateInfo viewport
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .viewportCount = 1,
                .pViewports = nullptr,
                .scissorCount = 1,
                .pScissors = nullptr,
            };
            const VkPipelineRasterizationStateCreateInfo raster
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .depthClampEnable = 0,
                .rasterizerDiscardEnable = 0,
                .polygonMode = VK_POLYGON_MODE_FILL,
                .cullMode = VK_CULL_MODE_NONE,
                .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
                .depthBiasEnable = 0,
                .depthBiasConstantFactor = 0.0f,
                .depthBiasClamp = 0.0f,
                .depthBiasSlopeFactor = 0.0f,
                .lineWidth = 1.0f,
            };
            const VkPipelineMultisampleStateCreateInfo multisample
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
                .sampleShadingEnable = 0,
                .minSampleShading = 0.0f,
                .pSampleMask = nullptr,
                .alphaToCoverageEnable = 0,
                .alphaToOneEnable = 0,
            };
            const VkPipelineDepthStencilStateCreateInfo depth
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .depthTestEnable = pipeline.DepthTest,
                .depthWriteEnable = pipeline.DepthTest,
                .depthCompareOp = VK_COMPARE_OP_LESS,
                .depthBoundsTestEnable = VK_FALSE,
                .stencilTestEnable = VK_FALSE,
                .front =
                {
                },
                .back =
                {
                },
                .minDepthBounds = 0.0f,
                .maxDepthBounds = 1.0f,
            };
            const VkPipelineColorBlendAttachmentState attachment
            {
                .blendEnable = pipeline.AlphaBlend ? VK_TRUE : VK_FALSE,
                .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
                .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .colorBlendOp = VK_BLEND_OP_ADD,
                .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .alphaBlendOp = VK_BLEND_OP_ADD,
                .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                    VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
            };
            const VkPipelineColorBlendStateCreateInfo blend
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .logicOpEnable = 0,
                .logicOp = VK_LOGIC_OP_CLEAR,
                .attachmentCount = 1,
                .pAttachments = &attachment,
                .blendConstants =
                {
                },
            };
            const VkDynamicState dynamicStates[]
            {
                VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
            };
            const VkPipelineDynamicStateCreateInfo dynamic
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .dynamicStateCount = 2,
                .pDynamicStates = dynamicStates,
            };
            const VkGraphicsPipelineCreateInfo desc
            {
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stageCount = 2,
                .pStages = stages,
                .pVertexInputState = &vertexInput,
                .pInputAssemblyState = &assembly,
                .pTessellationState = nullptr,
                .pViewportState = &viewport,
                .pRasterizationState = &raster,
                .pMultisampleState = &multisample,
                .pDepthStencilState = &depth,
                .pColorBlendState = &blend,
                .pDynamicState = &dynamic,
                .layout = pipeline.Layout,
                .renderPass = RenderPass,
                .subpass = 0,
                .basePipelineHandle = VK_NULL_HANDLE,
                .basePipelineIndex = 0,
            };
            Check(vkCreateGraphicsPipelines(Device->Device, VK_NULL_HANDLE, 1, &desc, nullptr, &pipeline.Pipeline),
                "Create graphics pipeline");
        }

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

        void CreateDepthAttachment(VkFormat format)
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
                    .width = Extent.width,
                    .height = Extent.height,
                    .depth = 1,
                },
                .mipLevels = 1,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_1_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr,
                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            };
            Check(vkCreateImage(device, &image, nullptr, &DepthImage), "Create frame depth image");

            VkMemoryRequirements requirements;
            vkGetImageMemoryRequirements(device, DepthImage, &requirements);
            const VkMemoryAllocateInfo allocation
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .pNext = nullptr,
                .allocationSize = requirements.size,
                .memoryTypeIndex = FindMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
            };
            Check(vkAllocateMemory(device, &allocation, nullptr, &DepthMemory), "Allocate frame depth memory");
            Check(vkBindImageMemory(device, DepthImage, DepthMemory, 0), "Bind frame depth memory");

            const VkImageViewCreateInfo view
            {
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .image = DepthImage,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = format,
                .components =
                {
                },
                .subresourceRange =
                {
                    .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
            };
            Check(vkCreateImageView(device, &view, nullptr, &DepthView), "Create frame depth view");
        }

        void CreateAttachments(VkFormat format)
        {
            VkFormatProperties depthProperties;
            vkGetPhysicalDeviceFormatProperties(Device->PhysicalDevice, VK_FORMAT_D32_SFLOAT, &depthProperties);
            const auto depthFormat = (depthProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0
                ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_D16_UNORM;
            CreateDepthAttachment(depthFormat);

            const VkAttachmentDescription attachments[]
            {
                {
                    .flags = 0,
                    .format = format,
                    .samples = VK_SAMPLE_COUNT_1_BIT,
                    .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                    .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                    .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                    .initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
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
                .pDepthStencilAttachment = &depth,
                .preserveAttachmentCount = 0,
                .pPreserveAttachments = nullptr,
            };
            const VkRenderPassCreateInfo pass
            {
                .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .attachmentCount = 2,
                .pAttachments = attachments,
                .subpassCount = 1,
                .pSubpasses = &subpass,
                .dependencyCount = 0,
                .pDependencies = nullptr,
            };
            Check(vkCreateRenderPass(Device->Device, &pass, nullptr, &RenderPass), "Create render pass");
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

            if (extent.width == 0 || extent.height == 0)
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
                .preTransform = capabilities.currentTransform,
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
            NeedsRecreate = false;
            return true;
        }
        void Initialize();
        void PrepareDraws(std::span<const RhiDrawCommand> commands);
        void BeginCommands();
        void Record(uint32_t index, const std::array<float, 4>& clearColor, std::span<const RhiDrawCommand> commands);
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

    void VulkanFrameTarget::PrepareDraws(std::span<const RhiDrawCommand> commands)
    {
        for (const auto& draw : commands)
        {
            auto& pipeline = *draw.Pipeline->m_state;
            if (pipeline.Pipeline == VK_NULL_HANDLE || pipeline.Format != Format)
            {
                Check(vkDeviceWaitIdle(Device->Device), "Wait before pipeline update");
                vkDestroyPipeline(Device->Device, pipeline.Pipeline, nullptr);
                pipeline.Pipeline = VK_NULL_HANDLE;
                CreatePipeline(pipeline);
                pipeline.Format = Format;
            }
            if (!draw.Viewport.Fits(Extent.width, Extent.height))
            {
                throw std::invalid_argument("Draw viewport is outside the Vulkan frame extent.");
            }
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
        std::span<const RhiDrawCommand> commands)
    {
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
            .renderPass = RenderPass,
            .framebuffer = Framebuffers[index],
            .renderArea =
            {
                .offset =
                {
                },
                .extent = Extent,
            },
            .clearValueCount = 2,
            .pClearValues = clears,
        };
        vkCmdBeginRenderPass(Commands, &render, VK_SUBPASS_CONTENTS_INLINE);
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
            if (draw.Texture)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &draw.Texture->m_state->Set, 0, nullptr);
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

        vkCmdEndRenderPass(Commands);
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
        const std::array<float, 4>& clearColor, std::span<const RhiDrawCommand> commands)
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

            state.PrepareDraws(commands);

            // Reusing this bootstrap's single command buffer requires completion of its last submission.
            Check(vkWaitForFences(device, 1, &state.Fence, VK_TRUE, 10000000000ULL), "Wait frame fence");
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
            state.Record(index, clearColor, commands);
            barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = 0;
            vkCmdPipelineBarrier(state.Commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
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
            state.NeedsRecreate = acquired == VK_SUBOPTIMAL_KHR || result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR;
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

        throw std::runtime_error("Vulkan surface remained out of date after swapchain recreation.");
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        m_commands.clear();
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

        std::vector<uint8_t> Read(const std::array<float, 4>& clearColor, std::span<const RhiDrawCommand> commands)
        {
            auto device = Device->Device;
            PrepareDraws(commands);
            BeginCommands();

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
            Record(0, clearColor, commands);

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
            Check(vkWaitForFences(device, 1, &Fence, VK_TRUE, 10000000000ULL), "Wait for offscreen frame");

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

            auto pixels = m_state->Read(m_clearColor, m_commands);
            m_commands.clear();
            return pixels;
        }
        catch (...)
        {
            // A failed submission may have left commands in flight.
            vkDeviceWaitIdle(m_state->Device->Device);
            m_commands.clear();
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
