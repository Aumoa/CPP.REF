#include "RhiPipelineState.h"
#include "BuildConfig.h"
#include "RhiTextureState.h"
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
        if (Pipeline != VK_NULL_HANDLE && Format == format && PreparedPass == renderPass)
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
        PreparedPass = renderPass;
    }

    RhiPipeline::RhiPipeline() noexcept = default;
    RhiPipeline::~RhiPipeline() noexcept = default;

    namespace
    {
        void CreateShader(VkDevice device, std::span<const std::byte> code, VkShaderModule& shader)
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
        }

        VkDeviceSize AlignRayTable(VkDeviceSize value, VkDeviceSize alignment)
        {
            return (value + alignment - 1) & ~(alignment - 1);
        }
    }

    void RhiPipeline::State::InitializeRayDispatch(const RhiPipelineDesc& desc)
    {
        const auto device = Device->Device;
        CreateShader(device, desc.RayTracingLibrary, PixelShader);
        const VkDescriptorSetLayoutCreateInfo setLayout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = static_cast<uint32_t>(std::size(kRayDispatchBindings)),
            .pBindings = kRayDispatchBindings,
        };
        Check(vkCreateDescriptorSetLayout(device, &setLayout, nullptr, &SceneInputLayout),
            "Create Vulkan ray dispatch set layout");

        const VkPushConstantRange constants
        {
            VK_SHADER_STAGE_RAYGEN_BIT_KHR, 0, sizeof(RhiDrawConstants),
        };
        const VkPipelineLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = 1,
            .pSetLayouts = &SceneInputLayout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &constants,
        };
        Check(vkCreatePipelineLayout(device, &layout, nullptr, &Layout), "Create Vulkan ray pipeline layout");

        const std::string raygen(desc.RayEntryPoint);
        const VkPipelineShaderStageCreateInfo stages[]
        {
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = VK_SHADER_STAGE_RAYGEN_BIT_KHR,
                .module = PixelShader,
                .pName = raygen.c_str(),
                .pSpecializationInfo = nullptr,
            },
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = VK_SHADER_STAGE_MISS_BIT_KHR,
                .module = PixelShader,
                .pName = "RayMiss",
                .pSpecializationInfo = nullptr,
            },
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
                .module = PixelShader,
                .pName = "RayClosestHit",
                .pSpecializationInfo = nullptr,
            },
#if LIBE_WITH_TOON_RENDERING
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_ANY_HIT_BIT_KHR,
                .module = PixelShader,
                .pName = "RayFaceShadowAnyHit",
            },
#endif
        };
        const VkRayTracingShaderGroupCreateInfoKHR groups[]
        {
            {
                .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
                .pNext = nullptr,
                .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
                .generalShader = 0,
                .closestHitShader = VK_SHADER_UNUSED_KHR,
                .anyHitShader = VK_SHADER_UNUSED_KHR,
                .intersectionShader = VK_SHADER_UNUSED_KHR,
                .pShaderGroupCaptureReplayHandle = nullptr,
            },
            {
                .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
                .pNext = nullptr,
                .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
                .generalShader = 1,
                .closestHitShader = VK_SHADER_UNUSED_KHR,
                .anyHitShader = VK_SHADER_UNUSED_KHR,
                .intersectionShader = VK_SHADER_UNUSED_KHR,
                .pShaderGroupCaptureReplayHandle = nullptr,
            },
            {
                .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
                .pNext = nullptr,
                .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR,
                .generalShader = VK_SHADER_UNUSED_KHR,
                .closestHitShader = 2,
                .anyHitShader = LIBE_WITH_TOON_RENDERING ? 3 : VK_SHADER_UNUSED_KHR,
                .intersectionShader = VK_SHADER_UNUSED_KHR,
                .pShaderGroupCaptureReplayHandle = nullptr,
            },
        };
        const VkRayTracingPipelineCreateInfoKHR pipeline
        {
            .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
            .pNext = nullptr,
            .flags = 0,
            .stageCount = static_cast<uint32_t>(std::size(stages)),
            .pStages = stages,
            .groupCount = static_cast<uint32_t>(std::size(groups)),
            .pGroups = groups,
            .maxPipelineRayRecursionDepth = 1,
            .pLibraryInfo = nullptr,
            .pLibraryInterface = nullptr,
            .pDynamicState = nullptr,
            .layout = Layout,
            .basePipelineHandle = VK_NULL_HANDLE,
            .basePipelineIndex = -1,
        };
        Check(Device->CreateRayPipelines(device, VK_NULL_HANDLE, VK_NULL_HANDLE, 1, &pipeline, nullptr, &Pipeline),
            "Create Vulkan ray pipeline");

        VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayProperties
        {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR,
            .pNext = nullptr,
            .shaderGroupHandleSize = 0,
            .maxRayRecursionDepth = 0,
            .maxShaderGroupStride = 0,
            .shaderGroupBaseAlignment = 0,
            .shaderGroupHandleCaptureReplaySize = 0,
            .maxRayDispatchInvocationCount = 0,
            .shaderGroupHandleAlignment = 0,
            .maxRayHitAttributeSize = 0,
        };
        VkPhysicalDeviceProperties2 properties
        {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
            .pNext = &rayProperties,
            .properties = {},
        };
        vkGetPhysicalDeviceProperties2(Device->PhysicalDevice, &properties);
        MaxRayDispatchInvocations = rayProperties.maxRayDispatchInvocationCount;
        const auto handleSize = rayProperties.shaderGroupHandleSize;
        const auto baseAlignment = rayProperties.shaderGroupBaseAlignment;
        const auto stride = AlignRayTable(handleSize, rayProperties.shaderGroupHandleAlignment);
        const auto spacing = AlignRayTable(stride, baseAlignment);
        const auto tableSize = std::size(groups) * spacing + baseAlignment - 1;
        std::vector<std::byte> handles(std::size(groups) * handleSize);
        Check(Device->GetRayShaderGroupHandles(device, Pipeline, 0, static_cast<uint32_t>(std::size(groups)),
            handles.size(), handles.data()), "Get Vulkan ray shader group handles");

        ShaderTable = CreateVulkanRayBuffer(device, Device->PhysicalDevice, tableSize,
            VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        const auto base = AlignRayTable(ShaderTable->Address, baseAlignment);
        void* mapped = nullptr;
        Check(vkMapMemory(device, ShaderTable->Memory, 0, tableSize, 0, &mapped), "Map Vulkan ray shader table");
        for (std::size_t index = 0; index < ShaderTableRegions.size(); ++index)
        {
            const auto address = base + index * spacing;
            ShaderTableRegions[index] = VkStridedDeviceAddressRegionKHR
            {
                .deviceAddress = address,
                .stride = stride,
                .size = stride,
            };
            std::memcpy(static_cast<std::byte*>(mapped) + (address - ShaderTable->Address),
                handles.data() + index * handleSize, handleSize);
        }
        vkUnmapMemory(device, ShaderTable->Memory);
    }

    void RhiPipeline::Initialize(RhiDevice& device, const RhiPipelineDesc& desc)
    {
        ValidateDescription(device, desc);

        if (desc.VertexShader.size_bytes() % sizeof(uint32_t) != 0 ||
            desc.PixelShader.size_bytes() % sizeof(uint32_t) != 0 ||
            desc.RayTracingLibrary.size_bytes() % sizeof(uint32_t) != 0)
        {
            throw std::invalid_argument("SPIR-V shader byte counts must be a multiple of four.");
        }

        const auto& geometry = desc.GeometrySource;
        const bool hasVertices = geometry || !desc.Vertices.empty() || !desc.Skinning.Vertices.empty();
        auto result = std::make_unique<State>();
        result->Device = device.m_state;
        if (!desc.RayTracingLibrary.empty())
        {
            result->InitializeRayDispatch(desc);
            SetDrawContract(device, desc);
            m_state = std::move(result);
            return;
        }

        const auto native = result->Device->Device;
        auto& pipeline = *result;
        pipeline.HasVertices = hasVertices;
        pipeline.UsesVertexNormal = desc.UsesVertexNormal;
        pipeline.AlphaBlend = desc.AlphaBlend;
        pipeline.DepthTest = desc.DepthTest;
        if (geometry)
        {
            pipeline.GeometrySource = geometry;
            pipeline.VertexBuffer = geometry->m_state->VertexBuffer;
        }
        else if (!desc.Skinning.Vertices.empty())
        {
            pipeline.InitializeSkinning(desc.Skinning);
        }
        else if (hasVertices)
        {
            const bool rayInput = desc.WritesGBuffer &&
                (device.m_state->SupportsRayQuery || device.m_state->SupportsRayDispatch);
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

        CreateShader(native, desc.VertexShader, pipeline.VertexShader);
        if (!desc.DepthOnly)
        {
            CreateShader(native, desc.PixelShader, pipeline.PixelShader);
        }
        pipeline.DepthOnly = desc.DepthOnly;
        pipeline.VertexEntry = desc.VertexEntryPoint;
        pipeline.PixelEntry = desc.PixelEntryPoint;
        const VkPushConstantRange constants
        {
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
            desc.SamplesRayScene && desc.WritesHdrSceneColor ? kRaySurfaceConstantBytes :
                static_cast<uint32_t>(sizeof(RhiDrawConstants)),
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
        const VkDescriptorSetLayoutBinding immutableBindings[]
        {
            {
                0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
            {
                1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
            {
                2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
            {
                3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
            {
                4, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr,
            },
        };
        static_assert(std::size(immutableBindings) == std::tuple_size_v<RhiPipelineTextures> + 1);
        const bool hasScreenInput = desc.SamplesVisibility || desc.SamplesDepthMap || desc.ColorSource.has_value();
        VkDescriptorSetLayoutCreateInfo setInfo
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .bindingCount = desc.Textures[0] ? static_cast<uint32_t>(std::size(immutableBindings)) : (hasScreenInput ? 1u : 2u),
            .pBindings = desc.Textures[0] ? immutableBindings : (hasScreenInput ? &kGBufferBinding : bindings),
        };
        Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &pipeline.TextureLayout), "Create texture layout");
        if (desc.Textures[0])
        {
            const VkDescriptorPoolSize sizes[]
            {
                {
                    VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, static_cast<uint32_t>(desc.Textures.size()),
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
            Check(vkCreateDescriptorPool(native, &pool, nullptr, &pipeline.TexturePool), "Create immutable texture pool");
            const VkDescriptorSetAllocateInfo allocate
            {
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                .pNext = nullptr,
                .descriptorPool = pipeline.TexturePool,
                .descriptorSetCount = 1,
                .pSetLayouts = &pipeline.TextureLayout,
            };
            Check(vkAllocateDescriptorSets(native, &allocate, &pipeline.TextureSet), "Allocate immutable texture table");
            for (uint32_t index = 0; index < desc.Textures.size(); ++index)
            {
                const auto& texture = desc.Textures[index] ? desc.Textures[index] : desc.Textures[0];
                const VkDescriptorImageInfo image
                {
                    .sampler = VK_NULL_HANDLE,
                    .imageView = texture->m_state->View,
                    .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                };
                const VkWriteDescriptorSet write
                {
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .pNext = nullptr,
                    .dstSet = pipeline.TextureSet,
                    .dstBinding = index == 0 ? 0u : index + 1,
                    .dstArrayElement = 0,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                    .pImageInfo = &image,
                    .pBufferInfo = nullptr,
                    .pTexelBufferView = nullptr,
                };
                vkUpdateDescriptorSets(native, 1, &write, 0, nullptr);
            }
            const VkSamplerCreateInfo samplerInfo
            {
                .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .magFilter = VK_FILTER_LINEAR,
                .minFilter = VK_FILTER_LINEAR,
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
            Check(vkCreateSampler(native, &samplerInfo, nullptr, &pipeline.TextureSampler), "Create immutable texture sampler");
            const VkDescriptorImageInfo sampler
            {
                .sampler = pipeline.TextureSampler,
                .imageView = VK_NULL_HANDLE,
                .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            };
            const VkWriteDescriptorSet write
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = pipeline.TextureSet,
                .dstBinding = 1,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
                .pImageInfo = &sampler,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            };
            vkUpdateDescriptorSets(native, 1, &write, 0, nullptr);
        }
        const bool usesGBufferSet = desc.SamplesGBuffer || desc.UsesSurfaceMaterials || desc.SamplesRayScene;
        if (usesGBufferSet)
        {
            setInfo.bindingCount = static_cast<uint32_t>(std::size(kSurfaceGBufferBindings));
            setInfo.pBindings = kSurfaceGBufferBindings;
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
        if (desc.SamplesReflections || (desc.SamplesVisibility && !desc.SamplesRayScene))
        {
            setInfo.bindingCount = 1;
            setInfo.pBindings = &kGBufferBinding;
            Check(vkCreateDescriptorSetLayout(native, &setInfo, nullptr, &pipeline.SceneInputLayout),
                "Create ray reflections layout");
        }
        const VkDescriptorSetLayout layouts[]
        {
            pipeline.TextureLayout, pipeline.GBufferLayout, pipeline.SceneInputLayout, pipeline.TextureLayout,
        };
        const VkPipelineLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = desc.SamplesVisibility || (desc.SamplesRayScene &&
                (desc.WritesHdrSceneColor || desc.LightingEffect == RhiLightingEffect::Transparency))
                ? 4u : (desc.SamplesRayScene ? 3u : (usesGBufferSet ? 2u : 1u)),
            .pSetLayouts = layouts,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &constants,
        };
        Check(vkCreatePipelineLayout(native, &layout, nullptr, &pipeline.Layout), "Create pipeline layout");
        SetDrawContract(device, desc);
        m_state = std::move(result);
    }

    void RhiPipeline::State::InitializeSkinning(const RhiSkinningDesc& desc)
    {
        static_assert(sizeof(RhiVertex) == 36 && sizeof(RhiSkinVertex) == 64);
        const auto device = Device->Device;
        const auto physical = Device->PhysicalDevice;
        const auto outputBytes = desc.Vertices.size() * (sizeof(RhiVertex) + sizeof(RhiRaySurfaceRow));
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(physical, &properties);
        if (desc.Vertices.size_bytes() > properties.limits.maxStorageBufferRange ||
            outputBytes > properties.limits.maxStorageBufferRange || desc.PaletteBytes > properties.limits.maxStorageBufferRange)
        {
            throw std::length_error("Skinning buffer exceeds the Vulkan storage buffer range.");
        }

        constexpr auto host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        SkinVertices = CreateVulkanRayBuffer(device, physical, desc.Vertices.size_bytes(),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false);
        SkinSourceUpload = CreateVulkanRayBuffer(device, physical, desc.Vertices.size_bytes(),
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT, host, false);
        SkinPalette = CreateVulkanRayBuffer(device, physical, desc.PaletteBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, host, false);
        const bool rays = Device->SupportsRayQuery || Device->SupportsRayDispatch;
        SkinOutput = CreateVulkanRayBuffer(device, physical, outputBytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                (rays ? VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR : 0u),
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, rays);
        VertexBuffer = SkinOutput->Buffer;
        void* mapped = nullptr;
        Check(vkMapMemory(device, SkinSourceUpload->Memory, 0, desc.Vertices.size_bytes(), 0, &mapped), "Map skinning source");
        std::memcpy(mapped, desc.Vertices.data(), desc.Vertices.size_bytes());
        vkUnmapMemory(device, SkinSourceUpload->Memory);

        const VkDescriptorSetLayoutBinding bindings[]
        {
            {
                0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr,
            },
            {
                2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr,
            },
            {
                3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr,
            },
            {
                4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr,
            },
        };
        const VkDescriptorSetLayoutCreateInfo setLayout
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(std::size(bindings)),
            .pBindings = bindings,
        };
        Check(vkCreateDescriptorSetLayout(device, &setLayout, nullptr, &SkinningSetLayout), "Create skinning set layout");
        const VkDescriptorPoolSize capacity
        {
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, static_cast<uint32_t>(std::size(bindings)),
        };
        const VkDescriptorPoolCreateInfo pool
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1,
            .poolSizeCount = 1,
            .pPoolSizes = &capacity,
        };
        Check(vkCreateDescriptorPool(device, &pool, nullptr, &SkinningPool), "Create skinning descriptor pool");
        const VkDescriptorSetAllocateInfo allocate
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = SkinningPool,
            .descriptorSetCount = 1,
            .pSetLayouts = &SkinningSetLayout,
        };
        Check(vkAllocateDescriptorSets(device, &allocate, &SkinningSet), "Allocate skinning descriptor set");
        const VkDescriptorBufferInfo buffers[]
        {
            {
                SkinVertices->Buffer, 0, desc.Vertices.size_bytes(),
            },
            {
                SkinPalette->Buffer, 0, desc.PaletteBytes,
            },
            {
                SkinOutput->Buffer, 0, outputBytes,
            },
        };
        // The frame encoder binds the shared surface material buffer for deformation jobs.
        for (std::size_t index = 0; index < std::size(buffers); ++index)
        {
            const VkWriteDescriptorSet write
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = SkinningSet,
                .dstBinding = bindings[index].binding,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &buffers[index],
            };
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }

        const VkPushConstantRange push
        {
            VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RhiSkinningConstants),
        };
        const VkPipelineLayoutCreateInfo layout
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &SkinningSetLayout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push,
        };
        Check(vkCreatePipelineLayout(device, &layout, nullptr, &SkinningLayout), "Create skinning pipeline layout");
        CreateShader(device, desc.Shader, SkinningShader);
        const VkComputePipelineCreateInfo pipeline
        {
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .stage =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = SkinningShader,
                .pName = "SkinVertices",
            },
            .layout = SkinningLayout,
        };
        Check(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &SkinningPipeline),
            "Create skinning pipeline");
    }
}
