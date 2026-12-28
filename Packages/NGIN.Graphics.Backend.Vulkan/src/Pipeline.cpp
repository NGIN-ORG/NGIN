#include "VulkanInternal.hpp"

namespace NGIN::Graphics::Vulkan::Detail
{
    namespace
    {
        struct Shader final
        {
            VkDevice device;
            bool shaderDemote{};
            VkShaderModule module{};
            VkPipelineShaderStageCreateInfo stage{};

            ~Shader()
            {
                vkDestroyShaderModule(device, module, nullptr);
            }

            auto Create(std::span<const std::byte> bytes, VkShaderStageFlagBits kind) -> Result<void>
            {
                if (bytes.size() < 5 * sizeof(uint32_t) || bytes.size() % sizeof(uint32_t))
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "Expected a SPIR-V module with a complete word header"});
                // Bytecode can come from an unaligned slice of a cooked shader package.
                std::vector<uint32_t> words(bytes.size() / sizeof(uint32_t));
                std::memcpy(words.data(), bytes.data(), bytes.size());
                if (words[0] != 0x07230203 || words[1] < 0x00010000 || words[1] > 0x00010600 || !words[3] || words[4])
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "Invalid or unsupported SPIR-V header"});

                // Check the cooked module belongs to this stage before passing it
                // to the driver. Full SPIR-V validation belongs in the shader cook.
                constexpr uint32_t capability = 17, demoteToHelperInvocation = 5379;
                constexpr uint32_t entryPoint = 15; // OpEntryPoint
                const auto model = kind == VK_SHADER_STAGE_VERTEX_BIT ? 0u :
                                   kind == VK_SHADER_STAGE_FRAGMENT_BIT ? 4u :
                                   kind == VK_SHADER_STAGE_TASK_BIT_EXT ? 5364u :
                                   kind == VK_SHADER_STAGE_MESH_BIT_EXT ? 5365u : 5u;
                bool found = false;
                for (std::size_t i = 5; i < words.size();)
                {
                    const auto length = words[i] >> 16;
                    if (!length || length > words.size() - i)
                        return std::unexpected(Error{ErrorCode::InvalidArgument, "Truncated SPIR-V instruction"});
                    // DXC emits this capability for HLSL clip and discard.
                    if ((words[i] & 0xffffu) == capability && length == 2 &&
                        words[i + 1] == demoteToHelperInvocation && !shaderDemote)
                        return std::unexpected(Error{ErrorCode::Unsupported, "Shader requires shaderDemoteToHelperInvocation"});
                    if ((words[i] & 0xffffu) == entryPoint && length >= 5 && words[i + 1] == model &&
                        std::memcmp(words.data() + i + 3, "main", sizeof("main")) == 0)
                        found = true;
                    i += length;
                }
                if (!found)
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "SPIR-V module has no main entry point for this stage"});

                auto create = Structure<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
                create.codeSize = bytes.size();
                create.pCode = words.data();
                if (const auto status = CreateHandle(module, vkCreateShaderModule, device, &create, nullptr); status != VK_SUCCESS)
                    return Failure("vkCreateShaderModule", status);
                stage = Structure<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
                stage.stage = kind;
                stage.module = module;
                stage.pName = "main";
                return {};
            }
        };

        auto CreateLayout(Pipeline& pipeline, const PipelineDesc& desc) -> Result<void>
        {
            const bool compute = !desc.compute.empty();
            VkShaderStageFlags geometry = desc.mesh.empty() ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_MESH_BIT_EXT;
            if (!desc.task.empty()) geometry |= VK_SHADER_STAGE_TASK_BIT_EXT;
            const auto& limits = pipeline.context->properties.limits;
            const auto device = pipeline.context->device;
            std::vector<VkDescriptorSetLayoutBinding> bindings;
            bindings.reserve(desc.bindings.size());
            uint64_t buffers{}, textures{}, samplers{}, stores{}, acceleration{};
            for (const auto& layout : desc.bindings)
            {
                const auto type = DescriptorType(layout.type);
                if (type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)
                    ++buffers;
                else if (type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)
                    textures += layout.count;
                else if (type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE)
                    ++stores;
                else if (type == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR)
                    ++acceleration;
                else
                    ++samplers;
                const VkShaderStageFlags visibility = compute ? VkShaderStageFlags{VK_SHADER_STAGE_COMPUTE_BIT} :
                    type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ? geometry : VkShaderStageFlags{VK_SHADER_STAGE_FRAGMENT_BIT};
                bindings.push_back({layout.slot, type, layout.count, visibility, nullptr});
            }
            auto set = Structure<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
            pipeline.accelerationDescriptors = acceleration != 0;
            const auto peak = compute ? buffers + textures + samplers + stores + acceleration : std::max(buffers, textures + samplers);
            if (buffers > std::min({limits.maxPerStageDescriptorStorageBuffers, limits.maxDescriptorSetStorageBuffers, limits.maxPerStageResources}) ||
                textures > std::min(limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSampledImages) ||
                samplers > std::min(limits.maxPerStageDescriptorSamplers, limits.maxDescriptorSetSamplers) ||
                peak > limits.maxPerStageResources)
            {
                // Some adapters expose large texture tables only on the alternate
                // update-after-bind limits. A recorder still writes each set only once.
                const auto& wide = pipeline.context->descriptorLimits;
                const auto& rays = pipeline.context->accelerationLimits;
                if (!pipeline.context->extendedDescriptors ||
                    acceleration > std::min(rays.maxPerStageDescriptorUpdateAfterBindAccelerationStructures,
                                            rays.maxDescriptorSetUpdateAfterBindAccelerationStructures) ||
                    buffers > std::min({wide.maxPerStageDescriptorUpdateAfterBindStorageBuffers,
                                       wide.maxDescriptorSetUpdateAfterBindStorageBuffers, wide.maxPerStageUpdateAfterBindResources}) ||
                    textures > std::min(wide.maxPerStageDescriptorUpdateAfterBindSampledImages, wide.maxDescriptorSetUpdateAfterBindSampledImages) ||
                    samplers > std::min(wide.maxPerStageDescriptorUpdateAfterBindSamplers, wide.maxDescriptorSetUpdateAfterBindSamplers) ||
                    stores > std::min(wide.maxPerStageDescriptorUpdateAfterBindStorageImages, wide.maxDescriptorSetUpdateAfterBindStorageImages) ||
                    peak > wide.maxPerStageUpdateAfterBindResources ||
                    textures + samplers + buffers + stores + acceleration > wide.maxUpdateAfterBindDescriptorsInAllPools)
                    return std::unexpected(Error{ErrorCode::Unsupported, "Pipeline binding layout exceeds Vulkan descriptor limits"});
                set.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
                pipeline.extendedDescriptors = true;
            }

            set.bindingCount = static_cast<uint32_t>(bindings.size());
            set.pBindings = bindings.data();
            if (const auto status = CreateHandle(pipeline.descriptors, vkCreateDescriptorSetLayout, device, &set, nullptr); status != VK_SUCCESS)
                return Failure("vkCreateDescriptorSetLayout", status);
            auto layout = Structure<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
            layout.setLayoutCount = 1;
            layout.pSetLayouts = &pipeline.descriptors;
            return Checked("vkCreatePipelineLayout", CreateHandle(pipeline.layout, vkCreatePipelineLayout, device, &layout, nullptr));
        }

        auto CreateCompute(Pipeline& pipeline, const PipelineDesc& desc) -> Result<void>
        {
            const auto device = pipeline.context->device;
            Shader compute{device};
            if (auto result = compute.Create(desc.compute, VK_SHADER_STAGE_COMPUTE_BIT); !result)
                return result;
            auto create = Structure<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
            create.stage = compute.stage;
            create.layout = pipeline.layout;
            pipeline.bindPoint = VK_PIPELINE_BIND_POINT_COMPUTE;
            std::shared_lock lock(pipeline.context->cacheMutex);
            return Checked("vkCreateComputePipelines", vkCreateComputePipelines(device, pipeline.context->cache, 1, &create, nullptr, &pipeline.handle));
        }

        auto CreateGraphics(Pipeline& pipeline, const PipelineDesc& desc) -> Result<void>
        {
            const auto device = pipeline.context->device;
            Shader task{device}, geometry{device}, fragment{device, pipeline.context->shaderDemote};
            const bool mesh = !desc.mesh.empty();
            std::array<VkPipelineShaderStageCreateInfo, 3> stages{};
            uint32_t count{};
            if (!desc.task.empty())
            {
                if (auto result = task.Create(desc.task, VK_SHADER_STAGE_TASK_BIT_EXT); !result) return result;
                stages[count++] = task.stage;
            }
            if (auto result = geometry.Create(mesh ? desc.mesh : desc.vertex,
                                              mesh ? VK_SHADER_STAGE_MESH_BIT_EXT : VK_SHADER_STAGE_VERTEX_BIT); !result)
                return result;
            stages[count++] = geometry.stage;
            const bool colorOutput = desc.colorFormat != Format::NoColor;
            if (!desc.fragment.empty())
            {
                if (auto result = fragment.Create(desc.fragment, VK_SHADER_STAGE_FRAGMENT_BIT); !result)
                    return result;
                stages[count++] = fragment.stage;
            }
            std::array<VkFormat, MaxColorAttachments> formats{NativeFormat(desc.colorFormat)};
            for (std::size_t i = 0; i < desc.additionalColors.size(); ++i)
                formats[i + 1] = NativeFormat(desc.additionalColors[i].format);
            auto rendering = Structure<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
            rendering.colorAttachmentCount = colorOutput ? 1u + uint32_t(desc.additionalColors.size()) : 0u;
            rendering.pColorAttachmentFormats = formats.data();
            auto depth = Structure<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
            if (desc.depth != DepthMode::Disabled)
            {
                rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
                depth.depthTestEnable = VK_TRUE;
                depth.depthWriteEnable = !desc.depthReadOnly;
                depth.depthCompareOp = desc.depth == DepthMode::LessEqual ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_GREATER_OR_EQUAL;
            }

            auto input = Structure<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
            auto assembly = Structure<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            auto viewport = Structure<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
            viewport.viewportCount = viewport.scissorCount = 1;
            auto raster = Structure<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.lineWidth = 1;
            auto samples = Structure<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
            samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

            std::array<VkPipelineColorBlendAttachmentState, MaxColorAttachments> colors{};
            for (uint32_t i = 0; i < rendering.colorAttachmentCount; ++i)
            {
                auto& color = colors[i];
                color.blendEnable = i ? desc.additionalColors[i - 1].premultipliedAlpha : desc.premultipliedAlpha;
                color.srcColorBlendFactor = color.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                color.dstColorBlendFactor = color.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                color.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                       VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            }
            auto blend = Structure<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
            blend.attachmentCount = rendering.colorAttachmentCount;
            blend.pAttachments = colors.data();
            const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            auto dynamic = Structure<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
            dynamic.dynamicStateCount = 2;
            dynamic.pDynamicStates = states;

            auto create = Structure<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
            create.pNext = &rendering;
            create.stageCount = count;
            create.pStages = stages.data();
            create.pVertexInputState = mesh ? nullptr : &input;
            create.pInputAssemblyState = mesh ? nullptr : &assembly;
            create.pViewportState = &viewport;
            create.pRasterizationState = &raster;
            create.pMultisampleState = &samples;
            create.pColorBlendState = &blend;
            create.pDepthStencilState = &depth;
            create.pDynamicState = &dynamic;
            create.layout = pipeline.layout;
            pipeline.bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            std::shared_lock lock(pipeline.context->cacheMutex);
            return Checked("vkCreateGraphicsPipelines", vkCreateGraphicsPipelines(device, pipeline.context->cache, 1, &create, nullptr, &pipeline.handle));
        }
    }

    auto VulkanBackend::CreatePipeline(const PipelineDesc& desc) -> Result<NativePtr>
    {
        auto pipeline = std::make_unique<Pipeline>(m_context);
        if (auto result = CreateLayout(*pipeline, desc); !result)
            return std::unexpected(result.error());
        auto result = desc.compute.empty() ? CreateGraphics(*pipeline, desc) : CreateCompute(*pipeline, desc);
        if (!result)
            return std::unexpected(result.error());
        m_context->Name(VK_OBJECT_TYPE_PIPELINE, pipeline->handle, desc.label);
        return pipeline;
    }
}
