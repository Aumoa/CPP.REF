#include <RhiSwapchain.h>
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
        VkPipeline Pipeline = VK_NULL_HANDLE;
        VkPipelineLayout Layout = VK_NULL_HANDLE;
        VkShaderModule VertexShader = VK_NULL_HANDLE;
        VkShaderModule PixelShader = VK_NULL_HANDLE;
        VkBuffer VertexBuffer = VK_NULL_HANDLE;
        VkDeviceMemory VertexMemory = VK_NULL_HANDLE;
        std::vector<VkImageView> Views;
        std::vector<VkFramebuffer> Framebuffers;
        std::string VertexEntry;
        std::string PixelEntry;

        void DestroyGraphics() noexcept
        {
            vkDestroyBuffer(Device->Device, VertexBuffer, nullptr);
            vkFreeMemory(Device->Device, VertexMemory, nullptr);
            vkDestroyShaderModule(Device->Device, VertexShader, nullptr);
            vkDestroyShaderModule(Device->Device, PixelShader, nullptr);
            vkDestroyPipelineLayout(Device->Device, Layout, nullptr);
            VertexBuffer = VK_NULL_HANDLE;
            VertexMemory = VK_NULL_HANDLE;
            VertexShader = VK_NULL_HANDLE;
            PixelShader = VK_NULL_HANDLE;
            Layout = VK_NULL_HANDLE;
        }

        void CreatePipeline()
        {
            if (VertexShader == VK_NULL_HANDLE)
            {
                return;
            }

            const VkPipelineShaderStageCreateInfo stages[]
            {
                {
                    VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                    VK_SHADER_STAGE_VERTEX_BIT, VertexShader, VertexEntry.c_str(), nullptr,
                },
                {
                    VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                    VK_SHADER_STAGE_FRAGMENT_BIT, PixelShader, PixelEntry.c_str(), nullptr,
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
            VkPipelineVertexInputStateCreateInfo vertexInput
            {
            };
            vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            vertexInput.vertexBindingDescriptionCount = 1;
            vertexInput.pVertexBindingDescriptions = &binding;
            vertexInput.vertexAttributeDescriptionCount = 2;
            vertexInput.pVertexAttributeDescriptions = attributes;
            VkPipelineInputAssemblyStateCreateInfo assembly
            {
            };
            assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport
            {
            };
            viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
            viewport.viewportCount = 1;
            viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster
            {
            };
            raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.cullMode = VK_CULL_MODE_NONE;
            raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            raster.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo multisample
            {
            };
            multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
            multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState attachment
            {
            };
            attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo blend
            {
            };
            blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            blend.attachmentCount = 1;
            blend.pAttachments = &attachment;
            const VkDynamicState dynamicStates[]
            {
                VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
            };
            VkPipelineDynamicStateCreateInfo dynamic
            {
            };
            dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
            dynamic.dynamicStateCount = 2;
            dynamic.pDynamicStates = dynamicStates;
            VkGraphicsPipelineCreateInfo desc
            {
            };
            desc.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            desc.stageCount = 2;
            desc.pStages = stages;
            desc.pVertexInputState = &vertexInput;
            desc.pInputAssemblyState = &assembly;
            desc.pViewportState = &viewport;
            desc.pRasterizationState = &raster;
            desc.pMultisampleState = &multisample;
            desc.pColorBlendState = &blend;
            desc.pDynamicState = &dynamic;
            desc.layout = Layout;
            desc.renderPass = RenderPass;
            Check(vkCreateGraphicsPipelines(Device->Device, VK_NULL_HANDLE, 1, &desc, nullptr, &Pipeline),
                "Create graphics pipeline");
        }

        void CreateAttachments(VkFormat format)
        {
            VkAttachmentDescription attachment
            {
            };
            attachment.format = format;
            attachment.samples = VK_SAMPLE_COUNT_1_BIT;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            const VkAttachmentReference reference
            {
                0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            };
            VkSubpassDescription subpass
            {
            };
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount = 1;
            subpass.pColorAttachments = &reference;
            VkRenderPassCreateInfo pass
            {
            };
            pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
            pass.attachmentCount = 1;
            pass.pAttachments = &attachment;
            pass.subpassCount = 1;
            pass.pSubpasses = &subpass;
            Check(vkCreateRenderPass(Device->Device, &pass, nullptr, &RenderPass), "Create render pass");
            Views.reserve(Images.size());
            Framebuffers.reserve(Images.size());
            for (auto image : Images)
            {
                VkImageViewCreateInfo viewDesc
                {
                };
                viewDesc.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                viewDesc.image = image;
                viewDesc.viewType = VK_IMAGE_VIEW_TYPE_2D;
                viewDesc.format = format;
                viewDesc.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                viewDesc.subresourceRange.levelCount = 1;
                viewDesc.subresourceRange.layerCount = 1;
                VkImageView view = VK_NULL_HANDLE;
                Check(vkCreateImageView(Device->Device, &viewDesc, nullptr, &view), "Create swapchain view");
                Views.push_back(view);
                VkFramebufferCreateInfo frameDesc
                {
                };
                frameDesc.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
                frameDesc.renderPass = RenderPass;
                frameDesc.attachmentCount = 1;
                frameDesc.pAttachments = &view;
                frameDesc.width = Extent.width;
                frameDesc.height = Extent.height;
                frameDesc.layers = 1;
                VkFramebuffer frame = VK_NULL_HANDLE;
                Check(vkCreateFramebuffer(Device->Device, &frameDesc, nullptr, &frame), "Create framebuffer");
                Framebuffers.push_back(frame);
            }

            CreatePipeline();
        }

        void DestroySwapchain() noexcept
        {
            vkDestroyPipeline(Device->Device, Pipeline, nullptr);
            Pipeline = VK_NULL_HANDLE;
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
            DestroyGraphics();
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
            VkSwapchainCreateInfoKHR desc
            {
            };
            desc.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
            desc.surface = Device->Surface;
            desc.minImageCount = images;
            desc.imageFormat = format.format;
            desc.imageColorSpace = format.colorSpace;
            desc.imageExtent = extent;
            desc.imageArrayLayers = 1;
            desc.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            desc.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
            desc.preTransform = capabilities.currentTransform;
            desc.compositeAlpha = alpha;
            desc.presentMode = VK_PRESENT_MODE_FIFO_KHR;
            desc.clipped = VK_TRUE;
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
            VkSemaphoreCreateInfo semaphore
            {
            };
            semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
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
        if (m_state || !device.IsInitialized() || device.m_state->Surface == VK_NULL_HANDLE)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        auto state = std::make_unique<State>();
        state->Device = device.m_state.get();
        VkCommandPoolCreateInfo pool
        {
        };
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = state->Device->GraphicsFamily;
        Check(vkCreateCommandPool(state->Device->Device, &pool, nullptr, &state->Pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo commands
        {
        };
        commands.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        commands.commandPool = state->Pool;
        commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commands.commandBufferCount = 1;
        Check(vkAllocateCommandBuffers(state->Device->Device, &commands, &state->Commands), "vkAllocateCommandBuffers");
        VkSemaphoreCreateInfo semaphore
        {
        };
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        Check(vkCreateSemaphore(state->Device->Device, &semaphore, nullptr, &state->Acquired), "Create acquire semaphore");
        VkFenceCreateInfo fence
        {
        };
        fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        Check(vkCreateFence(state->Device->Device, &fence, nullptr, &state->Fence), "vkCreateFence");
        m_state = std::move(state);
    }

    void RhiSwapchain::CreateGraphics(const RhiGraphicsDesc& desc)
    {
        if (!m_state)
        {
            throw std::logic_error("Swapchain is not initialized.");
        }

        auto& state = *m_state;
        const auto device = state.Device->Device;
        Check(vkDeviceWaitIdle(device), "Wait before graphics initialization");
        try
        {
            VkBufferCreateInfo buffer
            {
            };
            buffer.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            buffer.size = desc.Vertices.size_bytes();
            buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
            buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            Check(vkCreateBuffer(device, &buffer, nullptr, &state.VertexBuffer), "Create vertex buffer");
            VkMemoryRequirements requirements;
            vkGetBufferMemoryRequirements(device, state.VertexBuffer, &requirements);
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

            VkMemoryAllocateInfo allocation
            {
            };
            allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = type;
            Check(vkAllocateMemory(device, &allocation, nullptr, &state.VertexMemory), "Allocate vertex memory");
            Check(vkBindBufferMemory(device, state.VertexBuffer, state.VertexMemory, 0), "Bind vertex memory");
            void* mapped = nullptr;
            Check(vkMapMemory(device, state.VertexMemory, 0, buffer.size, 0, &mapped), "Map vertex memory");
            std::memcpy(mapped, desc.Vertices.data(), desc.Vertices.size_bytes());
            vkUnmapMemory(device, state.VertexMemory);

            auto createShader = [&](std::span<const std::byte> code, VkShaderModule& shader)
            {
                std::vector<uint32_t> words(code.size_bytes() / sizeof(uint32_t));
                std::memcpy(words.data(), code.data(), code.size_bytes());
                VkShaderModuleCreateInfo info
                {
                };
                info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
                info.codeSize = code.size_bytes();
                info.pCode = words.data();
                Check(vkCreateShaderModule(device, &info, nullptr, &shader), "Create shader module");
            };
            createShader(desc.VertexShader, state.VertexShader);
            createShader(desc.PixelShader, state.PixelShader);
            state.VertexEntry = desc.VertexEntryPoint;
            state.PixelEntry = desc.PixelEntryPoint;
            const VkPushConstantRange constants
            {
                VK_SHADER_STAGE_VERTEX_BIT, 0, 64,
            };
            VkPipelineLayoutCreateInfo layout
            {
            };
            layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            layout.pushConstantRangeCount = 1;
            layout.pPushConstantRanges = &constants;
            Check(vkCreatePipelineLayout(device, &layout, nullptr, &state.Layout), "Create pipeline layout");
            if (state.RenderPass != VK_NULL_HANDLE)
            {
                state.CreatePipeline();
            }
        }
        catch (...)
        {
            vkDestroyPipeline(device, state.Pipeline, nullptr);
            state.Pipeline = VK_NULL_HANDLE;
            state.DestroyGraphics();
            throw;
        }
    }

    void RhiSwapchain::Present(uint32_t width, uint32_t height,
        const std::array<float, 4>& clearColor, const RhiDrawCommand* draw)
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
            VkCommandBufferBeginInfo begin
            {
            };
            begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(vkBeginCommandBuffer(state.Commands, &begin), "vkBeginCommandBuffer");
            VkImageMemoryBarrier barrier
            {
            };
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.oldLayout = state.Initialized[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barrier.image = state.Images[index];
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = 1;
            // Match the acquire semaphore's wait stage so the layout transition cannot run before acquisition.
            vkCmdPipelineBarrier(state.Commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
            VkClearValue color
            {
            };
            std::copy(clearColor.begin(), clearColor.end(), color.color.float32);
            VkRenderPassBeginInfo render
            {
            };
            render.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            render.renderPass = state.RenderPass;
            render.framebuffer = state.Framebuffers[index];
            render.renderArea.extent = state.Extent;
            render.clearValueCount = 1;
            render.pClearValues = &color;
            vkCmdBeginRenderPass(state.Commands, &render, VK_SUBPASS_CONTENTS_INLINE);
            if (draw != nullptr)
            {
                const VkViewport viewport
                {
                    0.0f, 0.0f, static_cast<float>(state.Extent.width), static_cast<float>(state.Extent.height), 0.0f, 1.0f,
                };
                const VkRect2D scissor
                {
                    {
                        0, 0,
                    },
                    state.Extent,
                };
                const VkDeviceSize offset = 0;
                vkCmdBindPipeline(state.Commands, VK_PIPELINE_BIND_POINT_GRAPHICS, state.Pipeline);
                vkCmdSetViewport(state.Commands, 0, 1, &viewport);
                vkCmdSetScissor(state.Commands, 0, 1, &scissor);
                vkCmdBindVertexBuffers(state.Commands, 0, 1, &state.VertexBuffer, &offset);
                vkCmdPushConstants(state.Commands, state.Layout, VK_SHADER_STAGE_VERTEX_BIT,
                    0, sizeof(draw->LocalToClip), draw->LocalToClip.data());
                vkCmdDraw(state.Commands, draw->VertexCount, 1, draw->FirstVertex, 0);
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
            VkSubmitInfo submit
            {
            };
            submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submit.waitSemaphoreCount = 1;
            submit.pWaitSemaphores = &state.Acquired;
            submit.pWaitDstStageMask = &waitStage;
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &state.Commands;
            submit.signalSemaphoreCount = 1;
            submit.pSignalSemaphores = &state.Finished[index];
            Check(vkQueueSubmit(state.Device->GraphicsQueue, 1, &submit, state.Fence), "vkQueueSubmit");
            state.Initialized[index] = true;
            VkPresentInfoKHR present
            {
            };
            present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &state.Finished[index];
            present.swapchainCount = 1;
            present.pSwapchains = &state.Swapchain;
            present.pImageIndices = &index;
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
        m_state.reset();
        m_vertexCount = 0;
    }
}
