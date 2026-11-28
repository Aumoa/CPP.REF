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

        struct DepthMapState
        {
            VkDevice Device;
            VkFormat Format = VK_FORMAT_UNDEFINED;
            VkImage Image = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            VkImageView View = VK_NULL_HANDLE;
            VkRenderPass Pass = VK_NULL_HANDLE;
            VkFramebuffer Framebuffer = VK_NULL_HANDLE;
            uint32_t TransformStride = 0;
            std::size_t TransformCapacity = 0;
            VkBuffer TransformBuffer = VK_NULL_HANDLE;
            VkDeviceMemory TransformMemory = VK_NULL_HANDLE;
            VkDescriptorSetLayout Layout = VK_NULL_HANDLE;
            VkDescriptorPool Pool = VK_NULL_HANDLE;
            VkDescriptorSet Set = VK_NULL_HANDLE;

            ~DepthMapState() noexcept
            {
                vkDestroyDescriptorPool(Device, Pool, nullptr);
                vkDestroyDescriptorSetLayout(Device, Layout, nullptr);
                vkDestroyBuffer(Device, TransformBuffer, nullptr);
                vkFreeMemory(Device, TransformMemory, nullptr);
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
        std::unique_ptr<SampledColorState> RayVisibility;
        VkFormat DepthFormat = VK_FORMAT_UNDEFINED;

        struct RaySceneState
        {
            VkDevice Device;
            VkDescriptorSetLayout Layout = VK_NULL_HANDLE;
            VkDescriptorPool Pool = VK_NULL_HANDLE;
            VkDescriptorSet Set = VK_NULL_HANDLE;
            std::shared_ptr<VulkanRayAcceleration> Acceleration;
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

        void CreatePipeline(RhiPipeline::State& pipeline, VkRenderPass renderPass)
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
                .vertexAttributeDescriptionCount = pipeline.HasVertices ? (pipeline.DepthOnly ? 1u : (pipeline.UsesVertexNormal ? 3u : 2u)) : 0u,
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
                .attachmentCount = pipeline.DepthOnly ? 0u : 1u,
                .pAttachments = pipeline.DepthOnly ? nullptr : &attachment,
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
                .stageCount = pipeline.DepthOnly ? 1u : 2u,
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
                .renderPass = renderPass,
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

        VkRenderPass CreateColorPass(VkFormat format, VkFormat depthFormat, bool sampleable)
        {
            const bool hasDepth = depthFormat != VK_FORMAT_UNDEFINED;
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
                .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                .dependencyFlags = 0,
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
                .dependencyCount = sampleable ? 1u : 0u,
                .pDependencies = sampleable ? &read : nullptr,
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
            RayVisibility.reset();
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
        void CreateDepthMap(std::size_t transformCount);
        void PrepareFrame(std::span<const RhiDrawCommand> commands, const RhiScenePasses& scene);
        std::unique_ptr<SampledColorState> CreateSampledColor(VkFormat format, bool hasDepth);
        void RecordSampledColor(std::span<const RhiDrawCommand> draws, const SampledColorState* target);
        void RecordRayScene(std::span<const RhiRayInstance> instances);
        void PublishRayScene();
        void PrepareDraws(std::span<const RhiDrawCommand> commands, VkFormat format, VkRenderPass pass, VkExtent2D extent);
        void RecordDepthMap(const RhiDepthMapPass& depthMap);
        void EncodeDraws(std::span<const RhiDrawCommand> commands);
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

    void VulkanFrameTarget::CreateDepthMap(std::size_t transformCount)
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

        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(Device->PhysicalDevice, &properties);
        const auto alignment = properties.limits.minUniformBufferOffsetAlignment;
        const auto stride = (sizeof(RhiDepthMapTransform) + alignment - 1) & ~(alignment - 1);
        if (transformCount > std::numeric_limits<uint32_t>::max() / stride)
        {
            throw std::length_error("Too many depth map transforms for Vulkan dynamic offsets.");
        }
        result->TransformStride = static_cast<uint32_t>(stride);
        result->TransformCapacity = transformCount;
        const VkBufferCreateInfo buffer
        {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .size = transformCount * stride,
            .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
        };
        Check(vkCreateBuffer(device, &buffer, nullptr, &result->TransformBuffer), "Create depth map transform buffer");
        VkMemoryRequirements requirements;
        vkGetBufferMemoryRequirements(device, result->TransformBuffer, &requirements);
        const VkMemoryAllocateInfo memory
        {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .pNext = nullptr,
            .allocationSize = requirements.size,
            .memoryTypeIndex = FindMemoryType(requirements.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
        };
        Check(vkAllocateMemory(device, &memory, nullptr, &result->TransformMemory), "Allocate depth map transform memory");
        Check(vkBindBufferMemory(device, result->TransformBuffer, result->TransformMemory, 0), "Bind depth map transform memory");

        const VkDescriptorSetLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = 2,
            .pBindings = kDepthMapBindings,
        };
        Check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &result->Layout), "Create depth map layout");
        const VkDescriptorPoolSize sizes[]
        {
            {
                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
            },
            {
                VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
            },
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = 1,
            .poolSizeCount = 2,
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
        const VkDescriptorBufferInfo transformInfo
        {
            .buffer = result->TransformBuffer,
            .offset = 0,
            .range = sizeof(RhiDepthMapTransform),
        };
        const VkWriteDescriptorSet writes[]
        {
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = result->Set,
                .dstBinding = kDepthMapBindings[0].binding,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .pImageInfo = &imageInfo,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = result->Set,
                .dstBinding = kDepthMapBindings[1].binding,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                .pImageInfo = nullptr,
                .pBufferInfo = &transformInfo,
                .pTexelBufferView = nullptr,
            },
        };
        vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
        DepthMap = std::move(result);
    }

    void VulkanFrameTarget::RecordDepthMap(const RhiDepthMapPass& depthMap)
    {
        if (!depthMap.IsEnabled())
        {
            return;
        }

        void* mapped = nullptr;
        const auto stride = DepthMap->TransformStride;
        const auto sizeBytes = depthMap.SampleTransforms.size() * stride;
        Check(vkMapMemory(Device->Device, DepthMap->TransformMemory, 0, sizeBytes, 0, &mapped),
            "Map depth map transform memory");
        auto* destination = static_cast<std::byte*>(mapped);
        for (const auto& transform : depthMap.SampleTransforms)
        {
            std::memcpy(destination, transform.data(), sizeof(transform));
            destination += stride;
        }
        vkUnmapMemory(Device->Device, DepthMap->TransformMemory);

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
        std::vector<VkAccelerationStructureInstanceKHR> nativeInstances;
        nativeInstances.reserve(instances.size());
        for (const auto& instance : instances)
        {
            auto& mesh = *instance.Geometry->m_state;
            auto acceleration = mesh.RayGeometry;
            if (!acceleration)
            {
                auto& pending = result->PendingMeshes[&mesh];
                if (!pending)
                {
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
                    result->Temporary.emplace_back();
                    pending = BuildVulkanAcceleration(Device->Ray, device, physicalDevice, Commands,
                        VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, geometry,
                        instance.Geometry->m_vertexCount / 3u, result->Temporary.back());
                }
                acceleration = pending;
            }
            VkAccelerationStructureInstanceKHR native
            {
                .transform =
                {
                },
                .instanceCustomIndex = 0,
                .mask = 0xff,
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
        if (!result->PendingMeshes.empty())
        {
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
        result->Acceleration = BuildVulkanAcceleration(Device->Ray, device, physicalDevice, Commands,
            VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, geometry, static_cast<uint32_t>(instances.size()),
            result->Temporary.back());
        vkCmdPipelineBarrier(Commands, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &built, 0, nullptr, 0, nullptr);

        const VkDescriptorSetLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = 1,
            .pBindings = &kRaySceneBinding,
        };
        Check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &result->Layout), "Create ray scene set layout");
        const VkDescriptorPoolSize capacity
        {
            VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1,
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = 1,
            .poolSizeCount = 1,
            .pPoolSizes = &capacity,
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
        const VkWriteDescriptorSet write
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext = &acceleration,
            .dstSet = result->Set,
            .dstBinding = kRaySceneBinding.binding,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
            .pImageInfo = nullptr,
            .pBufferInfo = nullptr,
            .pTexelBufferView = nullptr,
        };
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

        result->Instances.assign(instances.begin(), instances.end());
        ActiveRays = std::move(result);
    }

    void VulkanFrameTarget::PublishRayScene()
    {
        if (ActiveRays)
        {
            for (auto& [mesh, acceleration] : ActiveRays->PendingMeshes)
            {
                mesh->RayGeometry = std::move(acceleration);
            }
            ActiveRays->PendingMeshes.clear();
        }
        RayCache = std::move(ActiveRays);
    }

    std::unique_ptr<VulkanFrameTarget::SampledColorState> VulkanFrameTarget::CreateSampledColor(
        VkFormat format, bool hasDepth)
    {
        const auto device = Device->Device;
        auto result = std::make_unique<SampledColorState>(device);
        CreateImageAttachment(format, Extent, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT, result->Image, result->Memory, result->View);
        if (hasDepth)
        {
            CreateDepthAttachment(DepthFormat, Extent, 0, result->DepthImage, result->DepthMemory, result->DepthView);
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
            .width = Extent.width,
            .height = Extent.height,
            .layers = 1,
        };
        Check(vkCreateFramebuffer(device, &framebuffer, nullptr, &result->Framebuffer), "Create sampled color framebuffer");

        const VkDescriptorSetLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = 1,
            .pBindings = &kGBufferBinding,
        };
        Check(vkCreateDescriptorSetLayout(device, &layout, nullptr, &result->Layout), "Create sampled color set layout");
        const VkDescriptorPoolSize capacity
        {
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .maxSets = 1,
            .poolSizeCount = 1,
            .pPoolSizes = &capacity,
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

    void VulkanFrameTarget::RecordSampledColor(std::span<const RhiDrawCommand> draws, const SampledColorState* target)
    {
        if (draws.empty())
        {
            return;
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
                .extent = Extent,
            },
            .clearValueCount = target->DepthView ? 2u : 1u,
            .pClearValues = clears,
        };
        vkCmdBeginRenderPass(Commands, &render, VK_SUBPASS_CONTENTS_INLINE);
        EncodeDraws(draws);
        vkCmdEndRenderPass(Commands);
    }

    void VulkanFrameTarget::PrepareFrame(std::span<const RhiDrawCommand> commands, const RhiScenePasses& scene)
    {
        if (RayCache)
        {
            RayCache->Temporary.clear();
        }
        const auto& depthMap = scene.DepthMap;
        if (depthMap.IsEnabled())
        {
            const auto transformCount = depthMap.SampleTransforms.size();
            if (!DepthMap || DepthMap->TransformCapacity < transformCount)
            {
                CreateDepthMap(transformCount);
            }
            constexpr auto size = RhiDepthMapPass::kResolution;
            PrepareDraws(depthMap.Commands, DepthMap->Format, DepthMap->Pass, VkExtent2D(size, size));
        }
        if (!scene.Geometry.empty())
        {
            if (!GBuffer)
            {
                GBuffer = CreateSampledColor(kGBufferFormat, true);
            }
            PrepareDraws(scene.Geometry, kGBufferFormat, GBuffer->Pass, Extent);
        }
        if (!scene.RayVisibility.empty())
        {
            if (!RayVisibility)
            {
                RayVisibility = CreateSampledColor(kRayVisibilityFormat, false);
            }
            PrepareDraws(scene.RayVisibility, kRayVisibilityFormat, RayVisibility->Pass, Extent);
        }
        PrepareDraws(commands, Format, RenderPass, Extent);
    }

    void VulkanFrameTarget::PrepareDraws(std::span<const RhiDrawCommand> commands, VkFormat format,
        VkRenderPass pass, VkExtent2D extent)
    {
        for (const auto& draw : commands)
        {
            auto& pipeline = *draw.Pipeline->m_state;
            if (pipeline.Pipeline == VK_NULL_HANDLE || pipeline.Format != format)
            {
                Check(vkDeviceWaitIdle(Device->Device), "Wait before pipeline update");
                vkDestroyPipeline(Device->Device, pipeline.Pipeline, nullptr);
                pipeline.Pipeline = VK_NULL_HANDLE;
                CreatePipeline(pipeline, pass);
                pipeline.Format = format;
            }
            if (!draw.Viewport.Fits(extent.width, extent.height))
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
        EncodeDraws(commands);
        vkCmdEndRenderPass(Commands);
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
            if (draw.Texture)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &draw.Texture->m_state->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesDepthMap)
            {
                const uint32_t offset = draw.DepthMapTransformIndex * DepthMap->TransformStride;
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &DepthMap->Set, 1, &offset);
            }
            if (draw.Pipeline->m_samplesGBuffer)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    1, 1, &GBuffer->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesRayVisibility)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    0, 1, &RayVisibility->Set, 0, nullptr);
            }
            if (draw.Pipeline->m_samplesRayScene)
            {
                vkCmdBindDescriptorSets(Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Layout,
                    2, 1, &ActiveRays->Set, 0, nullptr);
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
        const RhiScenePasses& scene)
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
            state.RecordDepthMap(scene.DepthMap);
            state.RecordSampledColor(scene.Geometry, state.GBuffer.get());
            state.RecordSampledColor(scene.RayVisibility, state.RayVisibility.get());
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
            const RhiScenePasses& scene)
        {
            auto device = Device->Device;
            PrepareFrame(commands, scene);
            BeginCommands();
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
            RecordDepthMap(scene.DepthMap);
            RecordSampledColor(scene.Geometry, GBuffer.get());
            RecordSampledColor(scene.RayVisibility, RayVisibility.get());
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
            PublishRayScene();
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

            auto pixels = m_state->Read(m_clearColor, m_commands, m_scenePasses);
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
