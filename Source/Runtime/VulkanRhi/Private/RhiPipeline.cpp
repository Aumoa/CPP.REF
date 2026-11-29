#include "RhiPipelineState.h"
#include "RhiFrame.h"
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
    }

    void RhiPipeline::State::Prepare(VkFormat format, VkRenderPass renderPass)
    {
        if (Pipeline != VK_NULL_HANDLE && Format == format)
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
            .vertexBindingDescriptionCount = HasVertices ? 1u : 0u,
            .pVertexBindingDescriptions = HasVertices ? &binding : nullptr,
            .vertexAttributeDescriptionCount = HasVertices ? (DepthOnly ? 1u : (UsesVertexNormal ? 3u : 2u)) : 0u,
            .pVertexAttributeDescriptions = HasVertices ? attributes : nullptr,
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
            .depthTestEnable = DepthTest,
            .depthWriteEnable = DepthTest,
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
            .blendEnable = AlphaBlend ? VK_TRUE : VK_FALSE,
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
            .attachmentCount = DepthOnly ? 0u : 1u,
            .pAttachments = DepthOnly ? nullptr : &attachment,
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
            .stageCount = DepthOnly ? 1u : 2u,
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
            .layout = Layout,
            .renderPass = renderPass,
            .subpass = 0,
            .basePipelineHandle = VK_NULL_HANDLE,
            .basePipelineIndex = 0,
        };
        const auto device = Device->Device;
        if (Pipeline != VK_NULL_HANDLE)
        {
            Check(vkDeviceWaitIdle(device), "Wait before pipeline replacement");
        }

        VkPipeline replacement = VK_NULL_HANDLE;
        const auto result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &desc, nullptr, &replacement);
        if (result != VK_SUCCESS)
        {
            vkDestroyPipeline(device, replacement, nullptr);
            Check(result, "Create graphics pipeline");
        }

        vkDestroyPipeline(device, Pipeline, nullptr);
        Pipeline = replacement;
        Format = format;
    }

    RhiPipeline::RhiPipeline() noexcept = default;
    RhiPipeline::~RhiPipeline() noexcept = default;

    void RhiPipeline::Initialize(RhiDevice& device, const RhiPipelineDesc& desc)
    {
        ValidateDescription(device, desc);

        if (desc.VertexShader.size_bytes() % sizeof(uint32_t) != 0 ||
            desc.PixelShader.size_bytes() % sizeof(uint32_t) != 0)
        {
            throw std::invalid_argument("SPIR-V shader byte counts must be a multiple of four.");
        }

        const auto& geometry = desc.GeometrySource;
        const bool hasVertices = geometry || !desc.Vertices.empty();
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
        const bool hasScreenInput = desc.SamplesRayVisibility || desc.SamplesSceneColor;
        VkDescriptorSetLayoutCreateInfo setInfo
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = hasScreenInput ? 1u : 2u,
            .pBindings = hasScreenInput ? &kGBufferBinding : (desc.SamplesDepthMap ? kDepthMapBindings : bindings),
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
            setInfo.bindingCount = static_cast<uint32_t>(std::size(kRaySceneBindings));
            setInfo.pBindings = kRaySceneBindings;
            Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &pipeline.SceneInputLayout),
                "Create ray scene layout");
        }
        if (desc.SamplesDepthHierarchy)
        {
            setInfo.bindingCount = 1;
            setInfo.pBindings = &kGBufferBinding;
            Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &pipeline.SceneInputLayout),
                "Create depth hierarchy sample layout");
        }
        const VkDescriptorSetLayout layouts[]
        {
            pipeline.TextureLayout, pipeline.GBufferLayout, pipeline.SceneInputLayout,
        };
        const VkPipelineLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = (desc.SamplesRayScene || desc.SamplesDepthHierarchy) ? 3u : (desc.SamplesGBuffer ? 2u : 1u),
            .pSetLayouts = layouts,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &constants,
        };
        Check(vkCreatePipelineLayout(native, &layout, nullptr, &pipeline.Layout), "Create pipeline layout");
        SetDrawContract(device, desc);
        m_state = std::move(result);
    }

}
