#include "RhiTextureState.h"
#include "RhiDeviceState.h"
#include <cstring>
#include <format>
#include <limits>
#include <stdexcept>

namespace libe
{
    namespace
    {
        void Check(VkResult result, const char* operation)
        {
            if (result != VK_SUCCESS)
            {
                throw std::runtime_error(std::format("{} failed (VkResult {}).", operation, static_cast<int>(result)));
            }
        }

        uint32_t FindMemoryType(VkPhysicalDevice physical, uint32_t mask, VkMemoryPropertyFlags flags)
        {
            VkPhysicalDeviceMemoryProperties properties{};
            vkGetPhysicalDeviceMemoryProperties(physical, &properties);
            for (uint32_t index = 0; index < properties.memoryTypeCount; ++index)
            {
                if ((mask & (1u << index)) != 0 && (properties.memoryTypes[index].propertyFlags & flags) == flags)
                {
                    return index;
                }
            }
            throw std::runtime_error("No compatible texture memory type is available.");
        }
    }

    RhiTexture::RhiTexture() noexcept = default;
    RhiTexture::~RhiTexture() noexcept = default;

    void RhiTexture::Initialize(RhiDevice& device, const RhiTextureDesc& desc)
    {
        if (m_state || !device.IsInitialized())
        {
            throw std::logic_error("A fresh texture and initialized device are required.");
        }
        const uint32_t pixelBytes = TexturePixelBytes(desc.Format);
        if (pixelBytes == 0)
        {
            throw std::invalid_argument("Unsupported texture format.");
        }
        if (desc.RenderTarget && desc.Format == RhiTextureFormat::Rgba32Float)
        {
            throw std::invalid_argument("Unsupported texture color attachment.");
        }
        if (desc.Width == 0 || desc.Height == 0 ||
            static_cast<uint64_t>(desc.Width) * desc.Height > std::numeric_limits<size_t>::max() / pixelBytes ||
            (desc.Pixels.size() != static_cast<size_t>(desc.Width) * desc.Height * pixelBytes &&
                !(desc.RenderTarget && desc.Pixels.empty())))
        {
            throw std::invalid_argument("Invalid texture data.");
        }

        auto result = std::make_unique<State>();
        result->Device = device.m_state;
        const auto native = result->Device->Device;
        const auto format = desc.Format == RhiTextureFormat::Rgba8Unorm
            ? VK_FORMAT_R8G8B8A8_UNORM
            : desc.Format == RhiTextureFormat::Rgba8Srgb ? VK_FORMAT_R8G8B8A8_SRGB
                : desc.Format == RhiTextureFormat::R32Float ? VK_FORMAT_R32_SFLOAT
                : desc.Format == RhiTextureFormat::R16Float ? VK_FORMAT_R16_SFLOAT
                : desc.Format == RhiTextureFormat::Rgba16Float ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R32G32B32A32_SFLOAT;
        VkFormatProperties properties;
        vkGetPhysicalDeviceFormatProperties(result->Device->PhysicalDevice, format, &properties);
        const auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
            (desc.RenderTarget ? VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT : 0u) |
            (desc.RenderTarget && desc.Format == RhiTextureFormat::Rgba16Float ? VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT : 0u);
        if ((properties.optimalTilingFeatures & required) != required)
        {
            throw std::runtime_error("The device cannot use this sampled texture format.");
        }
        const VkImageCreateInfo imageInfo
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = format,
            .extent =
            {
                .width = desc.Width,
                .height = desc.Height,
                .depth = 1,
            },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                (desc.RenderTarget ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0u),
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        Check(vkCreateImage(native, &imageInfo, nullptr, &result->Texture), "Create texture");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(native, result->Texture, &requirements);
        const VkMemoryAllocateInfo imageMemory
        {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .pNext = nullptr,
            .allocationSize = requirements.size,
            .memoryTypeIndex = FindMemoryType(result->Device->PhysicalDevice, requirements.memoryTypeBits,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
        };
        Check(vkAllocateMemory(native, &imageMemory, nullptr, &result->Memory), "Allocate texture memory");
        Check(vkBindImageMemory(native, result->Texture, result->Memory, 0), "Bind texture memory");

        result->Format = format;
        result->PixelBytes = pixelBytes;
        result->Width = desc.Width;
        result->Height = desc.Height;
        if (!desc.Pixels.empty())
        {
            result->Upload(RhiTextureRegion
            {
                .Width = desc.Width,
                .Height = desc.Height,
                .Pixels = desc.Pixels,
            }, true);
        }
        const VkDescriptorSetLayoutBinding bindings[]
        {
            {
                0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
            {
                1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
        };
        const VkDescriptorSetLayoutCreateInfo setInfo
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = 2,
            .pBindings = bindings,
        };
        Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &result->Layout), "Create texture layout");
        const VkDescriptorPoolSize sizes[]
        {
            {
                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
            },
            {
                VK_DESCRIPTOR_TYPE_SAMPLER, 1,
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
        Check(vkCreateDescriptorPool(native, &pool, nullptr, &result->Pool), "Create texture descriptor pool");
        const VkDescriptorSetAllocateInfo sets
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext = nullptr,
            .descriptorPool = result->Pool,
            .descriptorSetCount = 1,
            .pSetLayouts = &result->Layout,
        };
        Check(vkAllocateDescriptorSets(native, &sets, &result->Set), "Allocate texture descriptors");
        const VkImageViewCreateInfo view
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .image = result->Texture,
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
        Check(vkCreateImageView(native, &view, nullptr, &result->View), "Create texture view");
        if (desc.RenderTarget)
        {
            const VkAttachmentDescription attachment
            {
                .format = format,
                .samples = VK_SAMPLE_COUNT_1_BIT,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            };
            const VkAttachmentReference color
            {
                0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            };
            const VkSubpassDescription subpass
            {
                .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                .colorAttachmentCount = 1,
                .pColorAttachments = &color,
            };
            const VkPipelineStageFlags readers = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                (device.m_state->SupportsRayDispatch ? VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR : 0u);
            const VkSubpassDependency dependencies[]
            {
                {
                    .srcSubpass = VK_SUBPASS_EXTERNAL,
                    .dstSubpass = 0,
                    .srcStageMask = readers,
                    .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    .srcAccessMask = VK_ACCESS_SHADER_READ_BIT,
                    .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                },
                {
                    .srcSubpass = 0,
                    .dstSubpass = VK_SUBPASS_EXTERNAL,
                    .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    .dstStageMask = readers,
                    .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                },
            };
            const VkRenderPassCreateInfo pass
            {
                .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                .attachmentCount = 1,
                .pAttachments = &attachment,
                .subpassCount = 1,
                .pSubpasses = &subpass,
                .dependencyCount = 2,
                .pDependencies = dependencies,
            };
            Check(vkCreateRenderPass(native, &pass, nullptr, &result->Pass), "Create texture pass");
            const VkFramebufferCreateInfo framebuffer
            {
                .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                .renderPass = result->Pass,
                .attachmentCount = 1,
                .pAttachments = &result->View,
                .width = desc.Width,
                .height = desc.Height,
                .layers = 1,
            };
            Check(vkCreateFramebuffer(native, &framebuffer, nullptr, &result->Framebuffer), "Create texture framebuffer");
        }
        const VkSamplerCreateInfo sampler
        {
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .magFilter = VK_FILTER_NEAREST,
            .minFilter = VK_FILTER_NEAREST,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .mipLodBias = 0,
            .anisotropyEnable = VK_FALSE,
            .maxAnisotropy = 1,
            .compareEnable = VK_FALSE,
            .compareOp = VK_COMPARE_OP_ALWAYS,
            .minLod = 0,
            .maxLod = 0,
            .borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,
            .unnormalizedCoordinates = VK_FALSE,
        };
        Check(vkCreateSampler(native, &sampler, nullptr, &result->Sampler), "Create texture sampler");
        const VkDescriptorImageInfo imageDescriptor
        {
            .sampler = VK_NULL_HANDLE,
            .imageView = result->View,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        const VkDescriptorImageInfo samplerDescriptor
        {
            .sampler = result->Sampler,
            .imageView = VK_NULL_HANDLE,
            .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        const VkWriteDescriptorSet writes[]
        {
            {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, result->Set, 0, 0, 1,
                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imageDescriptor, nullptr, nullptr,
            },
            {
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, result->Set, 1, 0, 1,
                VK_DESCRIPTOR_TYPE_SAMPLER, &samplerDescriptor, nullptr, nullptr,
            },
        };
        vkUpdateDescriptorSets(native, 2, writes, 0, nullptr);
        m_width = desc.Width;
        m_format = desc.Format;
        m_height = desc.Height;
        m_renderTarget = desc.RenderTarget;
        m_deviceIdentity = device.m_state.get();
        m_state = std::move(result);
    }

    void RhiTexture::State::Upload(const RhiTextureRegion& region, bool initial)
    {
        const auto native = Device->Device;
        VkMemoryRequirements requirements{};
        struct Upload final
        {
            VkDevice Device = VK_NULL_HANDLE;
            VkBuffer Buffer = VK_NULL_HANDLE;
            VkDeviceMemory Memory = VK_NULL_HANDLE;
            VkCommandPool Pool = VK_NULL_HANDLE;

            ~Upload() noexcept
            {
                if (Device != VK_NULL_HANDLE)
                {
                    vkDeviceWaitIdle(Device);
                    vkDestroyCommandPool(Device, Pool, nullptr);
                    vkDestroyBuffer(Device, Buffer, nullptr);
                    vkFreeMemory(Device, Memory, nullptr);
                }
            }
        } upload
        {
            .Device = native,
        };
        const VkBufferCreateInfo bufferInfo
        {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .size = region.Pixels.size(),
            .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
        };
        Check(vkCreateBuffer(native, &bufferInfo, nullptr, &upload.Buffer), "Create texture upload buffer");
        vkGetBufferMemoryRequirements(native, upload.Buffer, &requirements);
        const VkMemoryAllocateInfo bufferMemory
        {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .pNext = nullptr,
            .allocationSize = requirements.size,
            .memoryTypeIndex = FindMemoryType(Device->PhysicalDevice, requirements.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
        };
        Check(vkAllocateMemory(native, &bufferMemory, nullptr, &upload.Memory), "Allocate texture upload memory");
        Check(vkBindBufferMemory(native, upload.Buffer, upload.Memory, 0), "Bind texture upload memory");
        void* mapped = nullptr;
        Check(vkMapMemory(native, upload.Memory, 0, region.Pixels.size(), 0, &mapped), "Map texture upload memory");
        std::memcpy(mapped, region.Pixels.data(), region.Pixels.size());
        vkUnmapMemory(native, upload.Memory);

        const VkCommandPoolCreateInfo poolInfo
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
            .queueFamilyIndex = Device->GraphicsFamily,
        };
        Check(vkCreateCommandPool(native, &poolInfo, nullptr, &upload.Pool), "Create texture command pool");
        const VkCommandBufferAllocateInfo commandInfo
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .pNext = nullptr,
            .commandPool = upload.Pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        VkCommandBuffer commands = VK_NULL_HANDLE;
        Check(vkAllocateCommandBuffers(native, &commandInfo, &commands), "Allocate texture command buffer");
        const VkCommandBufferBeginInfo begin
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .pNext = nullptr,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            .pInheritanceInfo = nullptr,
        };
        Check(vkBeginCommandBuffer(commands, &begin), "Begin texture command buffer");
        VkImageMemoryBarrier barrier
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext = nullptr,
            .srcAccessMask = initial ? VkAccessFlags(0) : VkAccessFlags(VK_ACCESS_SHADER_READ_BIT),
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = initial ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = Texture,
            .subresourceRange =
            {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };
        const VkPipelineStageFlags sampleStages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
            (Device->SupportsRayDispatch ? VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR : 0u);
        vkCmdPipelineBarrier(commands,
            initial ? VkPipelineStageFlags(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT) : sampleStages, VK_PIPELINE_STAGE_TRANSFER_BIT,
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
                .x = static_cast<int32_t>(region.X),
                .y = static_cast<int32_t>(region.Y),
                .z = 0,
            },
            .imageExtent =
            {
                .width = region.Width,
                .height = region.Height,
                .depth = 1,
            },
        };
        vkCmdCopyBufferToImage(commands, upload.Buffer, Texture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, sampleStages,
            0, 0, nullptr, 0, nullptr, 1, &barrier);
        Check(vkEndCommandBuffer(commands), "End texture command buffer");
        const VkSubmitInfo submit
        {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .pNext = nullptr,
            .waitSemaphoreCount = 0,
            .pWaitSemaphores = nullptr,
            .pWaitDstStageMask = nullptr,
            .commandBufferCount = 1,
            .pCommandBuffers = &commands,
            .signalSemaphoreCount = 0,
            .pSignalSemaphores = nullptr,
        };
        Check(vkQueueSubmit(Device->GraphicsQueue, 1, &submit, VK_NULL_HANDLE), "Submit texture upload");
        Check(vkQueueWaitIdle(Device->GraphicsQueue), "Wait for texture upload");
    }

    void RhiTexture::Update(const RhiTextureRegion& region)
    {
        if (!m_state || m_renderTarget)
        {
            throw std::logic_error("Texture update requires an initialized upload texture.");
        }
        if (region.Width == 0 || region.Height == 0 ||
            region.X >= m_state->Width || region.Y >= m_state->Height ||
            region.Width > m_state->Width - region.X || region.Height > m_state->Height - region.Y ||
            static_cast<uint64_t>(region.Width) * region.Height > std::numeric_limits<size_t>::max() / m_state->PixelBytes ||
            region.Pixels.size() != static_cast<size_t>(region.Width) * region.Height * m_state->PixelBytes)
        {
            throw std::invalid_argument("Invalid texture update region.");
        }

        m_state->Upload(region, false);
    }

}
