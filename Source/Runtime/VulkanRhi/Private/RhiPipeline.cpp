#include "RhiPipelineState.h"
#include "RhiFrame.h"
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

    RhiPipeline::RhiPipeline() noexcept = default;
    RhiPipeline::~RhiPipeline() noexcept = default;

    void RhiPipeline::Initialize(RhiDevice& device, const RhiPipelineDesc& desc)
    {
        if (m_state || !device.IsInitialized())
        {
            throw std::logic_error("A fresh pipeline and initialized device are required.");
        }
        const auto& geometry = desc.GeometrySource;
        if (geometry && (!desc.Vertices.empty() || geometry->m_deviceIdentity != device.m_state.get() ||
            geometry->m_vertexCount == 0 || (desc.WritesGBuffer && !geometry->m_writesGBuffer)))
        {
            throw std::invalid_argument("Invalid source for shared pipeline geometry.");
        }
        const bool hasVertices = geometry || !desc.Vertices.empty();
        if (desc.Vertices.size_bytes() > std::numeric_limits<uint32_t>::max() ||
            desc.VertexShader.empty() || desc.PixelShader.empty() != desc.DepthOnly ||
            (desc.DepthOnly && (!desc.DepthTest || desc.AlphaBlend || desc.SamplesTexture || desc.SamplesDepthMap)) ||
            (desc.SamplesTexture && (desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
            (desc.WritesRayVisibility && (!desc.SamplesRayScene || desc.AlphaBlend)) ||
            (desc.SamplesRayVisibility && (!desc.SamplesGBuffer || desc.SamplesDepthMap || desc.SamplesRayScene)) ||
            (desc.WritesGBuffer && (!desc.DepthTest || desc.DepthOnly || desc.AlphaBlend ||
                desc.SamplesTexture || desc.SamplesDepthMap || desc.SamplesGBuffer)) ||
            (desc.SamplesGBuffer && (desc.DepthOnly || desc.DepthTest || hasVertices)) ||
            (desc.SamplesRayScene && (!desc.SamplesGBuffer || desc.SamplesDepthMap || !device.m_state->SupportsRayQuery)) ||
            desc.VertexShader.size_bytes() % 4 != 0 || desc.PixelShader.size_bytes() % 4 != 0 ||
            desc.VertexEntryPoint.empty() || (!desc.DepthOnly && desc.PixelEntryPoint.empty()) ||
            desc.VertexEntryPoint.find('\0') != std::string_view::npos ||
            desc.PixelEntryPoint.find('\0') != std::string_view::npos)
        {
            throw std::invalid_argument("Invalid graphics pipeline description.");
        }
        auto result = std::make_unique<State>();
        result->Device = device.m_state;
        const auto native = result->Device->Device;
        auto& pipeline = *result;
        pipeline.HasVertices = hasVertices;
        pipeline.UsesVertexNormal = desc.UsesVertexNormal;
        pipeline.AlphaBlend = desc.AlphaBlend;
        pipeline.DepthTest = desc.DepthTest;
        pipeline.DepthOnly = desc.DepthOnly;
        if (geometry)
        {
            pipeline.GeometrySource = geometry;
            pipeline.VertexBuffer = geometry->m_state->VertexBuffer;
        }
        else if (hasVertices)
        {
            const bool rayInput = desc.WritesGBuffer && device.m_state->SupportsRayQuery;
            const VkBufferCreateInfo buffer
            {
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .size = desc.Vertices.size_bytes(),
                .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | (rayInput
                    ? VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u),
                .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                .queueFamilyIndexCount = 0,
                .pQueueFamilyIndices = nullptr,
            };
            Check(vkCreateBuffer(native, &buffer, nullptr, &pipeline.VertexBuffer), "Create vertex buffer");
            VkMemoryRequirements requirements;
            vkGetBufferMemoryRequirements(native, pipeline.VertexBuffer, &requirements);
            VkPhysicalDeviceMemoryProperties memory;
            vkGetPhysicalDeviceMemoryProperties(result->Device->PhysicalDevice, &memory);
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

            const VkMemoryAllocateFlagsInfo address
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                .pNext = nullptr,
                .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
                .deviceMask = 0,
            };
            const VkMemoryAllocateInfo allocation
            {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .pNext = rayInput ? &address : nullptr,
                .allocationSize = requirements.size,
                .memoryTypeIndex = type,
            };
            Check(vkAllocateMemory(native, &allocation, nullptr, &pipeline.VertexMemory), "Allocate vertex memory");
            Check(vkBindBufferMemory(native, pipeline.VertexBuffer, pipeline.VertexMemory, 0), "Bind vertex memory");
            void* mapped = nullptr;
            Check(vkMapMemory(native, pipeline.VertexMemory, 0, buffer.size, 0, &mapped), "Map vertex memory");
            std::memcpy(mapped, desc.Vertices.data(), desc.Vertices.size_bytes());
            vkUnmapMemory(native, pipeline.VertexMemory);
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
            Check(vkCreateShaderModule(native, &info, nullptr, &shader), "Create shader module");
        };
        createShader(desc.VertexShader, pipeline.VertexShader);
        if (!desc.DepthOnly)
        {
            createShader(desc.PixelShader, pipeline.PixelShader);
        }
        pipeline.VertexEntry = desc.VertexEntryPoint;
        pipeline.PixelEntry = desc.PixelEntryPoint;
        const VkPushConstantRange constants
        {
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(RhiDrawConstants),
        };
        const VkDescriptorSetLayoutBinding bindings[]
        {
            {
                0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
            {
                1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
        };
        VkDescriptorSetLayoutCreateInfo setInfo
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = desc.SamplesRayVisibility ? 1u : 2u,
            .pBindings = desc.SamplesRayVisibility ? &kGBufferBinding : (desc.SamplesDepthMap ? kDepthMapBindings : bindings),
        };
        Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &pipeline.TextureLayout), "Create texture layout");
        if (desc.SamplesGBuffer)
        {
            setInfo.bindingCount = 1;
            setInfo.pBindings = &kGBufferBinding;
            Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &pipeline.GBufferLayout),
                "Create G-buffer layout");
        }
        if (desc.SamplesRayScene)
        {
            setInfo.pBindings = &kRaySceneBinding;
            Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &pipeline.RaySceneLayout),
                "Create ray scene layout");
        }
        const VkDescriptorSetLayout layouts[]
        {
            pipeline.TextureLayout, pipeline.GBufferLayout, pipeline.RaySceneLayout,
        };
        const VkPipelineLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = desc.SamplesRayScene ? 3u : (desc.SamplesGBuffer ? 2u : 1u),
            .pSetLayouts = layouts,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &constants,
        };
        Check(vkCreatePipelineLayout(native, &layout, nullptr, &pipeline.Layout), "Create pipeline layout");
        m_samplesTexture = desc.SamplesTexture;
        m_depthOnly = desc.DepthOnly;
        m_samplesDepthMap = desc.SamplesDepthMap;
        m_writesGBuffer = desc.WritesGBuffer;
        m_samplesGBuffer = desc.SamplesGBuffer;
        m_samplesRayScene = desc.SamplesRayScene;
        m_writesRayVisibility = desc.WritesRayVisibility;
        m_samplesRayVisibility = desc.SamplesRayVisibility;
        m_deviceIdentity = device.m_state.get();
        m_vertexCount = geometry ? geometry->m_vertexCount : static_cast<uint32_t>(desc.Vertices.size());
        m_state = std::move(result);
    }

}
