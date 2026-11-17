#include "RhiSwapchain.h"
#include "RhiDeviceState.h"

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

    struct RhiSwapchain::State
    {
        RhiDevice::State* Device = nullptr;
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
        VkRenderPass RenderPass = VK_NULL_HANDLE;
        struct PipelineData
        {
            VkPipeline Pipeline = VK_NULL_HANDLE;
            VkPipelineLayout Layout = VK_NULL_HANDLE;
            VkShaderModule VertexShader = VK_NULL_HANDLE;
            VkShaderModule PixelShader = VK_NULL_HANDLE;
            VkBuffer VertexBuffer = VK_NULL_HANDLE;
            VkDeviceMemory VertexMemory = VK_NULL_HANDLE;
            std::string VertexEntry;
            std::string PixelEntry;
            bool HasVertices = false;
            bool AlphaBlend = false;
        };
        std::vector<PipelineData> Pipelines;
        std::vector<VkImageView> Views;
        std::vector<VkFramebuffer> Framebuffers;

        void DestroyGraphics(PipelineData& pipeline) noexcept
        {
            vkDestroyPipeline(Device->Device, pipeline.Pipeline, nullptr);
            vkDestroyBuffer(Device->Device, pipeline.VertexBuffer, nullptr);
            vkFreeMemory(Device->Device, pipeline.VertexMemory, nullptr);
            vkDestroyShaderModule(Device->Device, pipeline.VertexShader, nullptr);
            vkDestroyShaderModule(Device->Device, pipeline.PixelShader, nullptr);
            vkDestroyPipelineLayout(Device->Device, pipeline.Layout, nullptr);
        }

        void CreatePipeline(PipelineData& pipeline)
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
                    1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12,
                },
            };
            static_assert(sizeof(RhiVertex) == 24 && offsetof(RhiVertex, Color) == 12);
            const VkPipelineVertexInputStateCreateInfo vertexInput
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .vertexBindingDescriptionCount = pipeline.HasVertices ? 1u : 0u,
                .pVertexBindingDescriptions = pipeline.HasVertices ? &binding : nullptr,
                .vertexAttributeDescriptionCount = pipeline.HasVertices ? 2u : 0u,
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
                .pDepthStencilState = nullptr,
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

        void CreateAttachments(VkFormat format)
        {
            const VkAttachmentDescription attachment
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
            };
            const VkAttachmentReference reference
            {
                0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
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
                .pDepthStencilAttachment = nullptr,
                .preserveAttachmentCount = 0,
                .pPreserveAttachments = nullptr,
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
                Check(vkCreateImageView(Device->Device, &viewDesc, nullptr, &view), "Create swapchain view");
                Views.push_back(view);
                const VkFramebufferCreateInfo frameDesc
                {
                    .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .renderPass = RenderPass,
                    .attachmentCount = 1,
                    .pAttachments = &view,
                    .width = Extent.width,
                    .height = Extent.height,
                    .layers = 1,
                };
                VkFramebuffer frame = VK_NULL_HANDLE;
                Check(vkCreateFramebuffer(Device->Device, &frameDesc, nullptr, &frame), "Create framebuffer");
                Framebuffers.push_back(frame);
            }

            for (auto& pipeline : Pipelines)
            {
                CreatePipeline(pipeline);
            }
        }

        void DestroySwapchain() noexcept
        {
            for (auto& pipeline : Pipelines)
            {
                vkDestroyPipeline(Device->Device, pipeline.Pipeline, nullptr);
                pipeline.Pipeline = VK_NULL_HANDLE;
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

        ~State() noexcept
        {
            vkDeviceWaitIdle(Device->Device);
            DestroySwapchain();
            for (auto& pipeline : Pipelines)
            {
                DestroyGraphics(pipeline);
            }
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
                format.format = VK_FORMAT_B8G8R8A8_UNORM;
            }

            for (const auto& candidate : formats)
            {
                if ((candidate.format == VK_FORMAT_B8G8R8A8_UNORM || candidate.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                    candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                {
                    format = candidate;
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
                .presentMode = VK_PRESENT_MODE_FIFO_KHR,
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
    };

    RhiSwapchain::RhiSwapchain() noexcept = default;
    RhiSwapchain::~RhiSwapchain() noexcept = default;

    void RhiSwapchain::Initialize(RhiDevice& device)
    {
        if (m_retired || m_state || !device.IsInitialized() || device.m_state->Surface == VK_NULL_HANDLE)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        auto state = std::make_unique<State>();
        state->Device = device.m_state.get();
        const VkCommandPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
            .queueFamilyIndex = state->Device->GraphicsFamily,
        };
        Check(vkCreateCommandPool(state->Device->Device, &pool, nullptr, &state->Pool), "vkCreateCommandPool");
        const VkCommandBufferAllocateInfo commands
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .pNext = nullptr,
            .commandPool = state->Pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        Check(vkAllocateCommandBuffers(state->Device->Device, &commands, &state->Commands), "vkAllocateCommandBuffers");
        const VkSemaphoreCreateInfo semaphore
        {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
        };
        Check(vkCreateSemaphore(state->Device->Device, &semaphore, nullptr, &state->Acquired), "Create acquire semaphore");
        const VkFenceCreateInfo fence
        {
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .pNext = nullptr,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT,
        };
        Check(vkCreateFence(state->Device->Device, &fence, nullptr, &state->Fence), "vkCreateFence");
        m_state = std::move(state);
    }

    void RhiSwapchain::CreateNativePipeline(const RhiPipelineDesc& desc)
    {
        if (!m_state)
        {
            throw std::logic_error("Swapchain is not initialized.");
        }

        auto& state = *m_state;
        const auto device = state.Device->Device;
        Check(vkDeviceWaitIdle(device), "Wait before graphics initialization");
        state.Pipelines.emplace_back();
        auto& pipeline = state.Pipelines.back();
        pipeline.HasVertices = !desc.Vertices.empty();
        pipeline.AlphaBlend = desc.AlphaBlend;
        try
        {
            if (pipeline.HasVertices)
            {
                const VkBufferCreateInfo buffer
                {
                    .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .size = desc.Vertices.size_bytes(),
                    .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                    .queueFamilyIndexCount = 0,
                    .pQueueFamilyIndices = nullptr,
                };
                Check(vkCreateBuffer(device, &buffer, nullptr, &pipeline.VertexBuffer), "Create vertex buffer");
                VkMemoryRequirements requirements;
                vkGetBufferMemoryRequirements(device, pipeline.VertexBuffer, &requirements);
                VkPhysicalDeviceMemoryProperties memory;
                vkGetPhysicalDeviceMemoryProperties(state.Device->PhysicalDevice, &memory);
                uint32_t type = memory.memoryTypeCount;
                const auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
                for (uint32_t index = 0; index < memory.memoryTypeCount; ++index)
                {
                    if ((requirements.memoryTypeBits & (1u << index)) != 0 &&
                        (memory.memoryTypes[index].propertyFlags & flags) == flags)
                    {
                        type = index;
                        break;
                    }
                }

                if (type == memory.memoryTypeCount)
                {
                    throw std::runtime_error("No coherent host-visible vertex memory is available.");
                }

                const VkMemoryAllocateInfo allocation
                {
                    .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                    .pNext = nullptr,
                    .allocationSize = requirements.size,
                    .memoryTypeIndex = type,
                };
                Check(vkAllocateMemory(device, &allocation, nullptr, &pipeline.VertexMemory), "Allocate vertex memory");
                Check(vkBindBufferMemory(device, pipeline.VertexBuffer, pipeline.VertexMemory, 0), "Bind vertex memory");
                void* mapped = nullptr;
                Check(vkMapMemory(device, pipeline.VertexMemory, 0, buffer.size, 0, &mapped), "Map vertex memory");
                std::memcpy(mapped, desc.Vertices.data(), desc.Vertices.size_bytes());
                vkUnmapMemory(device, pipeline.VertexMemory);
            }

            auto createShader = [&](std::span<const std::byte> code, VkShaderModule& shader)
            {
                std::vector<uint32_t> words(code.size_bytes() / sizeof(uint32_t));
                std::memcpy(words.data(), code.data(), code.size_bytes());
                const VkShaderModuleCreateInfo info
                {
                    .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .codeSize = code.size_bytes(),
                    .pCode = words.data(),
                };
                Check(vkCreateShaderModule(device, &info, nullptr, &shader), "Create shader module");
            };
            createShader(desc.VertexShader, pipeline.VertexShader);
            createShader(desc.PixelShader, pipeline.PixelShader);
            pipeline.VertexEntry = desc.VertexEntryPoint;
            pipeline.PixelEntry = desc.PixelEntryPoint;
            const VkPushConstantRange constants
            {
                VK_SHADER_STAGE_VERTEX_BIT, 0, 64,
            };
            const VkPipelineLayoutCreateInfo layout
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .setLayoutCount = 0,
                .pSetLayouts = nullptr,
                .pushConstantRangeCount = 1,
                .pPushConstantRanges = &constants,
            };
            Check(vkCreatePipelineLayout(device, &layout, nullptr, &pipeline.Layout), "Create pipeline layout");
            if (state.RenderPass != VK_NULL_HANDLE)
            {
                state.CreatePipeline(pipeline);
            }
        }
        catch (...)
        {
            state.DestroyGraphics(pipeline);
            state.Pipelines.pop_back();
            throw;
        }
    }

    void RhiSwapchain::PresentNative(uint32_t width, uint32_t height,
        const std::array<float, 4>& clearColor, std::span<const RhiDrawCommand> commands)
    {
        if (!m_state)
        {
            throw std::logic_error("Swapchain is not initialized.");
        }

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

            for (const auto& draw : commands)
            {
                if (!draw.Viewport.Fits(state.Extent.width, state.Extent.height))
                {
                    throw std::invalid_argument("Draw viewport is outside the Vulkan surface extent.");
                }
            }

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

            Check(vkResetCommandBuffer(state.Commands, 0), "vkResetCommandBuffer");
            const VkCommandBufferBeginInfo begin
            {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .pNext = nullptr,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
                .pInheritanceInfo = nullptr,
            };
            Check(vkBeginCommandBuffer(state.Commands, &begin), "vkBeginCommandBuffer");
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
            const VkClearValue color
            {
                .color =
                {
                    .float32 =
                    {
                        clearColor[0], clearColor[1], clearColor[2], clearColor[3],
                    },
                },
            };
            const VkRenderPassBeginInfo render
            {
                .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                .pNext = nullptr,
                .renderPass = state.RenderPass,
                .framebuffer = state.Framebuffers[index],
                .renderArea =
                {
                    .offset =
                    {
                    },
                    .extent = state.Extent,
                },
                .clearValueCount = 1,
                .pClearValues = &color,
            };
            vkCmdBeginRenderPass(state.Commands, &render, VK_SUBPASS_CONTENTS_INLINE);
            for (const auto& draw : commands)
            {
                const auto& pipeline = state.Pipelines[draw.Pipeline.Index];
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
                vkCmdBindPipeline(state.Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.Pipeline);
                vkCmdSetViewport(state.Commands, 0, 1, &viewport);
                vkCmdSetScissor(state.Commands, 0, 1, &scissor);
                if (pipeline.HasVertices)
                {
                    const VkDeviceSize offset = 0;
                    vkCmdBindVertexBuffers(state.Commands, 0, 1, &pipeline.VertexBuffer, &offset);
                }
                if (draw.ConstantCount != 0)
                {
                    vkCmdPushConstants(state.Commands, pipeline.Layout, VK_SHADER_STAGE_VERTEX_BIT,
                        0, draw.ConstantCount * sizeof(float), draw.Constants.data());
                }
                vkCmdDraw(state.Commands, draw.VertexCount, 1, draw.FirstVertex, 0);
            }

            vkCmdEndRenderPass(state.Commands);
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

    void RhiSwapchain::DestroyNativePipeline(uint32_t index)
    {
        auto& state = *m_state;
        Check(vkDeviceWaitIdle(state.Device->Device), "Wait before pipeline destruction");
        auto& pipeline = state.Pipelines[index];
        state.DestroyGraphics(pipeline);
        pipeline = State::PipelineData();
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        if (m_state)
        {
            if (m_generation == std::numeric_limits<uint64_t>::max())
            {
                m_retired = true;
            }
            else
            {
                ++m_generation;
            }
        }
        m_state.reset();
        m_vertexCounts.clear();
        m_commands.clear();
        m_recording = false;
    }
}
