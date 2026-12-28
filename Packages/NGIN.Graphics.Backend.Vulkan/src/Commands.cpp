#include "VulkanInternal.hpp"
#include "RayBuild.hpp"

namespace NGIN::Graphics::Vulkan::Detail
{
    namespace
    {
        class CommandEncoder final : public Encoder
        {
        public:
            explicit CommandEncoder(std::shared_ptr<Context> context) : m_context(std::move(context)) {}

            ~CommandEncoder() override
            {
                if (m_arena && m_arena->commands)
                {
                    std::lock_guard lock(m_context->arenaMutex);
                    if (m_context->freeArenaCount < 32)
                    {
                        m_arena->next = std::move(m_context->freeArenas);
                        m_context->freeArenas = std::move(m_arena);
                        ++m_context->freeArenaCount;
                    }
                }
            }

            auto Begin() -> Result<void>
            {
                {
                    std::lock_guard lock(m_context->arenaMutex);
                    m_arena = std::move(m_context->freeArenas);
                    if (m_arena)
                    {
                        m_context->freeArenas = std::move(m_arena->next);
                        --m_context->freeArenaCount;
                    }
                }
                const auto device = m_context->device;
                if (m_arena)
                {
                    if (const auto status = vkResetCommandPool(device, m_arena->pool, 0); status != VK_SUCCESS)
                        return Failure("vkResetCommandPool", status);
                    for (auto& pools : m_arena->descriptors)
                        for (auto pool : pools)
                            if (const auto status = vkResetDescriptorPool(device, pool, 0); status != VK_SUCCESS)
                                return Failure("vkResetDescriptorPool", status);
                }
                else
                {
                    m_arena = std::make_unique<Arena>();
                    m_arena->device = device;
                    auto create = Structure<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
                    create.queueFamilyIndex = m_context->family;
                    create.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
                    if (const auto status = CreateHandle(m_arena->pool, vkCreateCommandPool, device, &create, nullptr); status != VK_SUCCESS)
                        return Failure("vkCreateCommandPool", status);
                    auto allocate = Structure<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
                    allocate.commandPool = m_arena->pool;
                    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
                    allocate.commandBufferCount = 1;
                    if (const auto status = CreateHandle(m_arena->commands, vkAllocateCommandBuffers, device, &allocate); status != VK_SUCCESS)
                        return Failure("vkAllocateCommandBuffers", status);
                }
                auto info = Structure<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
                info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                return Checked("vkBeginCommandBuffer", vkBeginCommandBuffer(Handle(), &info));
            }

            [[nodiscard]] auto Handle() const -> VkCommandBuffer { return m_arena->commands; }

            void SetName(const std::string& name) override
            {
                m_context->Name(VK_OBJECT_TYPE_COMMAND_BUFFER, Handle(), name);
            }

            auto BeginTiming() -> Result<void> override
            {
                if (!m_arena->timestamps)
                {
                    auto info = Structure<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
                    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
                    info.queryCount = 2;
                    const auto status = CreateHandle(m_arena->timestamps, vkCreateQueryPool,
                                                     m_context->device, &info, nullptr);
                    if (status != VK_SUCCESS) return Failure("vkCreateQueryPool", status);
                }
                vkCmdResetQueryPool(Handle(), m_arena->timestamps, 0, 2);
                vkCmdWriteTimestamp2(Handle(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_arena->timestamps, 0);
                m_timed = true;
                return {};
            }

            auto ReadTiming() -> Result<NativeTimestamps> override
            {
                std::array<uint64_t, 2> ticks{};
                const auto status = vkGetQueryPoolResults(m_context->device, m_arena->timestamps, 0, 2,
                    sizeof(ticks), ticks.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
                if (status != VK_SUCCESS) return Failure("vkGetQueryPoolResults", status);
                // Every exposed queue belongs to the selected graphics family.
                const auto& info = m_context->info;
                return NativeTimestamps{ticks[0], ticks[1], info.graphicsTimestampPeriodNs, info.graphicsTimestampValidBits};
            }

            [[nodiscard]] auto WaitStages(Access consumer) const -> VkPipelineStageFlags2
            {
                const auto stages = Scope(consumer).stages;
                if (!stages || stages == VK_PIPELINE_STAGE_2_HOST_BIT)
                    return VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                return stages | m_transitionSources[static_cast<std::size_t>(consumer)];
            }

            auto BuildAccelerationStructure(std::span<const std::array<float, 3>> vertices, bool allowUpdate,
                                            const NativeResource* source) -> Result<NativePtr> override
            {
                m_build = std::make_unique<RayBuild>(m_context);
                return m_build->Record(Handle(), vertices, allowUpdate, static_cast<const RayScene*>(source));
            }

            auto Barrier(NativeResource& object, Access before, Access after) -> Result<void> override
            {
                const auto* texture = dynamic_cast<const Texture*>(&object);
                const auto src = Scope(before, texture != nullptr);
                const auto dst = Scope(after, texture != nullptr);
                // A semaphore wait must order image layout transitions too.
                // Include source stages of barriers leading to the requested use.
                if (texture)
                    m_transitionSources[static_cast<std::size_t>(after)] |= src.stages;
                auto dependency = Structure<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
                const auto setScopes = [&](auto& barrier)
                {
                    barrier.srcStageMask = src.stages;
                    barrier.srcAccessMask = src.access;
                    barrier.dstStageMask = dst.stages;
                    barrier.dstAccessMask = dst.access;
                    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                };
                if (texture)
                {
                    auto barrier = Structure<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
                    setScopes(barrier);
                    barrier.image = texture->handle;
                    barrier.subresourceRange = ImageRange(texture->format);
                    barrier.subresourceRange.baseMipLevel = texture->mip;
                    barrier.subresourceRange.baseArrayLayer = texture->layer;
                    barrier.oldLayout = src.layout;
                    barrier.newLayout = dst.layout;
                    dependency.imageMemoryBarrierCount = 1;
                    dependency.pImageMemoryBarriers = &barrier;
                    vkCmdPipelineBarrier2(Handle(), &dependency);
                }
                else
                {
                    auto barrier = Structure<VkBufferMemoryBarrier2>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2);
                    setScopes(barrier);
                    // The last submitted reader can occupy a disjoint range.
                    // Also publish earlier copy writes on this physical queue.
                    if (before == Access::CopySource) barrier.srcAccessMask |= VK_ACCESS_2_TRANSFER_WRITE_BIT;
                    barrier.buffer = static_cast<Buffer&>(object).handle;
                    barrier.size = VK_WHOLE_SIZE;
                    dependency.bufferMemoryBarrierCount = 1;
                    dependency.pBufferMemoryBarriers = &barrier;
                    vkCmdPipelineBarrier2(Handle(), &dependency);
                }
                return {};
            }

            auto CopyBuffer(NativeResource& src, uint64_t srcOffset, NativeResource& dst, uint64_t dstOffset, uint64_t size)
                -> Result<void> override
            {
                const VkBufferCopy copy{srcOffset, dstOffset, size};
                vkCmdCopyBuffer(Handle(), static_cast<Buffer&>(src).handle, static_cast<Buffer&>(dst).handle, 1, &copy);
                return {};
            }

            auto CopyTexture(NativeResource& image, NativeResource& data, uint32_t pitch, bool toTexture,
                             Rect area, uint64_t offset) -> Result<void> override
            {
                const auto& texture = static_cast<Texture&>(image);
                const auto buffer = static_cast<Buffer&>(data).handle;
                VkBufferImageCopy copy{};
                copy.bufferRowLength = pitch / BytesPerBlock(texture.format) * BlockExtent(texture.format);
                copy.bufferOffset = offset;
                copy.imageSubresource = {ImageRange(texture.format).aspectMask, texture.mip, texture.layer, 1};
                copy.imageOffset = {int32_t(area.x), int32_t(area.y), 0};
                copy.imageExtent = {area.width, area.height, 1};
                if (toTexture)
                    vkCmdCopyBufferToImage(Handle(), buffer, texture.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
                else
                    vkCmdCopyImageToBuffer(Handle(), texture.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
                return {};
            }

            auto Bind(NativeResource& resource, std::span<const NativeBinding> bindings) -> Result<void> override
            {
                const auto& pipeline = static_cast<Pipeline&>(resource);
                vkCmdBindPipeline(Handle(), pipeline.bindPoint, pipeline.handle);
                if (bindings.empty())
                    return {};
                const auto count = static_cast<uint32_t>(bindings.size());
                uint32_t images = 0;
                for (const auto& binding : bindings)
                    if (binding.layout.type == BindingType::SampledTexture || binding.layout.type == BindingType::Sampler ||
                        binding.layout.type == BindingType::StorageTexture)
                        images += binding.layout.count;
                auto set = AllocateSet(pipeline, bindings);
                if (!set)
                    return std::unexpected(set.error());
                m_buffers.resize(count);
                m_images.resize(images);
                uint32_t image = 0;
                auto acceleration = Structure<VkWriteDescriptorSetAccelerationStructureKHR>(
                    VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR);
                m_writes.resize(count);
                for (uint32_t i = 0; i < count; ++i)
                {
                    const auto& binding = bindings[i];
                    auto& write = m_writes[i];
                    write = Structure<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
                    write.dstSet = *set;
                    write.dstBinding = binding.layout.slot;
                    write.descriptorCount = binding.layout.count;
                    write.descriptorType = DescriptorType(binding.layout.type);
                    switch (binding.layout.type)
                    {
                    case BindingType::AccelerationStructure:
                        acceleration.accelerationStructureCount = 1;
                        acceleration.pAccelerationStructures = &static_cast<RayScene*>(binding.resource)->top;
                        write.pNext = &acceleration;
                        break;
                    case BindingType::ReadBuffer:
                    case BindingType::WriteBuffer:
                    {
                        const auto& buffer = static_cast<const Buffer&>(*binding.resource);
                        if (buffer.size > m_context->properties.limits.maxStorageBufferRange)
                            return std::unexpected(Error{ErrorCode::Unsupported, "Vulkan storage buffer exceeds maxStorageBufferRange"});
                        m_buffers[i] = {buffer.handle, 0, buffer.size};
                        write.pBufferInfo = &m_buffers[i];
                        break;
                    }
                    case BindingType::StorageTexture:
                        write.pImageInfo = &m_images[image];
                        m_images[image++] = {VK_NULL_HANDLE, static_cast<Texture*>(binding.resource)->view,
                                             VK_IMAGE_LAYOUT_GENERAL};
                        break;
                    case BindingType::SampledTexture:
                        write.pImageInfo = &m_images[image];
                        for (uint32_t element = 0; element < binding.layout.count; ++element)
                        {
                            const auto* texture = static_cast<const Texture*>(binding.layout.count == 1 ?
                                binding.resource : binding.textures[element]);
                            m_images[image++] = {VK_NULL_HANDLE, binding.Levels(element) > 1 ? texture->mipChain : texture->view,
                                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                        }
                        break;
                    case BindingType::Sampler:
                    {
                        auto sampler = m_context->Sampler(binding.filter, binding.sampling);
                        if (!sampler) return std::unexpected(sampler.error());
                        write.pImageInfo = &m_images[image];
                        m_images[image++] = {*sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
                        break;
                    }
                    }
                }
                vkUpdateDescriptorSets(m_context->device, count, m_writes.data(), 0, nullptr);
                vkCmdBindDescriptorSets(Handle(), pipeline.bindPoint, pipeline.layout, 0, 1, &*set, 0, nullptr);
                return {};
            }

            auto Dispatch(uint32_t x, uint32_t y, uint32_t z) -> Result<void> override
            {
                vkCmdDispatch(Handle(), x, y, z);
                return {};
            }

            auto DispatchIndirect(NativeResource& args, std::uint64_t offset) -> Result<void> override
            {
                static_assert(sizeof(DispatchArguments) == sizeof(VkDispatchIndirectCommand));
                vkCmdDispatchIndirect(Handle(), static_cast<Buffer&>(args).handle, offset);
                return {};
            }

            auto BeginRendering(std::span<const NativeColor> colors, NativeDepth depth) -> Result<void> override
            {
                const auto& texture = static_cast<Texture&>(*(colors.empty() ? depth.target : colors.front().target));
                std::array<VkRenderingAttachmentInfo, MaxColorAttachments> attachments{};
                for (std::size_t i = 0; i < colors.size(); ++i)
                {
                    const auto& view = colors[i];
                    auto& color = attachments[i];
                    color = Structure<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
                    color.imageView = static_cast<Texture*>(view.target)->view;
                    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    color.loadOp = view.preserve ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
                    color.storeOp = view.discard ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
                    std::ranges::copy(view.clearColor, color.clearValue.color.float32);
                }
                auto info = Structure<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
                info.renderArea.extent = texture.extent;
                info.layerCount = 1;
                info.colorAttachmentCount = uint32_t(colors.size());
                info.pColorAttachments = attachments.data();
                auto depthAttachment = Structure<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
                if (depth.target)
                {
                    depthAttachment.imageView = static_cast<Texture*>(depth.target)->view;
                    depthAttachment.imageLayout = depth.readOnly ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL :
                                                                  VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                    depthAttachment.loadOp = depth.preserve ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
                    // StoreOpNone avoids a depth write on a read-only attachment.
                    depthAttachment.storeOp = depth.readOnly ? VK_ATTACHMENT_STORE_OP_NONE :
                        depth.discard ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
                    depthAttachment.clearValue.depthStencil.depth = depth.clearDepth;
                    info.pDepthAttachment = &depthAttachment;
                }
                vkCmdBeginRendering(Handle(), &info);
                // Match D3D's top-left framebuffer origin with positive Y up in clip space.
                const float height = static_cast<float>(texture.extent.height);
                const VkViewport viewport{0, height, static_cast<float>(texture.extent.width), -height, 0, 1};
                vkCmdSetViewport(Handle(), 0, 1, &viewport);
                vkCmdSetScissor(Handle(), 0, 1, &info.renderArea);
                return {};
            }

            auto Scissor(Rect rect) -> Result<void> override
            {
                const VkRect2D bounds{{static_cast<int32_t>(rect.x), static_cast<int32_t>(rect.y)}, {rect.width, rect.height}};
                vkCmdSetScissor(Handle(), 0, 1, &bounds);
                return {};
            }

            auto SetIndexBuffer(NativeResource& buffer) -> Result<void> override
            {
                vkCmdBindIndexBuffer(Handle(), static_cast<Buffer&>(buffer).handle, 0, VK_INDEX_TYPE_UINT32);
                return {};
            }

            auto DrawIndexed(const DrawIndexedArguments& args) -> Result<void> override
            {
                vkCmdDrawIndexed(Handle(), args.indexCount, args.instanceCount, args.firstIndex, args.vertexOffset, args.firstInstance);
                return {};
            }

            auto DrawIndexedIndirectCount(NativeResource& args, NativeResource& count, uint32_t maxDraws) -> Result<void> override
            {
                static_assert(sizeof(DrawIndexedArguments) == sizeof(VkDrawIndexedIndirectCommand));
                vkCmdDrawIndexedIndirectCount(Handle(), static_cast<Buffer&>(args).handle, 0,
                                               static_cast<Buffer&>(count).handle, 0, maxDraws, sizeof(DrawIndexedArguments));
                return {};
            }

            auto DispatchMesh(const DispatchMeshArguments& args) -> Result<void> override
            {
                m_context->drawMesh(Handle(), args.x, args.y, args.z);
                return {};
            }

            auto DispatchMeshIndirectCount(NativeResource& args, NativeResource& count, uint32_t maxDraws) -> Result<void> override
            {
                static_assert(sizeof(DispatchMeshArguments) == sizeof(VkDrawMeshTasksIndirectCommandEXT));
                m_context->drawMeshIndirectCount(Handle(), static_cast<Buffer&>(args).handle, 0,
                    static_cast<Buffer&>(count).handle, 0, maxDraws, sizeof(DispatchMeshArguments));
                return {};
            }

            auto EndRendering() -> Result<void> override
            {
                vkCmdEndRendering(Handle());
                return {};
            }

            auto Close() -> Result<void> override
            {
                if (m_timed)
                    vkCmdWriteTimestamp2(Handle(), VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_arena->timestamps, 1);
                return Checked("vkEndCommandBuffer", vkEndCommandBuffer(Handle()));
            }

        private:
            auto AllocateSet(const Pipeline& pipeline, std::span<const NativeBinding> bindings) -> Result<VkDescriptorSet>
            {
                const auto device = m_context->device;
                // A pool created for ordinary passes has no acceleration descriptors.
                // Drivers can allocate from it without reporting OUT_OF_POOL_MEMORY.
                const auto poolClass = (pipeline.extendedDescriptors ? 1u : 0u) +
                                       (pipeline.accelerationDescriptors ? 2u : 0u);
                auto& pools = m_arena->descriptors[poolClass];
                auto& current = m_currentPool[poolClass];
                for (;; ++current)
                {
                    const bool create = current == pools.size();
                    if (create)
                    {
                        std::array<VkDescriptorPoolSize, 5> sizes{};
                        uint32_t used = 0;
                        for (auto type : {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                          VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                          VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR})
                        {
                            uint32_t count = 0;
                            for (const auto& binding : bindings)
                                if (DescriptorType(binding.layout.type) == type)
                                    count += binding.layout.count;
                            if (type == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR)
                            {
                                if (count && !pipeline.extendedDescriptors) count = 128;
                            }
                            else if (!pipeline.extendedDescriptors)
                                count = std::max(512u, count);
                            if (count)
                                sizes[used++] = {type, count};
                        }
                        auto info = Structure<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
                        if (pipeline.extendedDescriptors)
                            info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
                        info.maxSets = 128;
                        info.poolSizeCount = used;
                        info.pPoolSizes = sizes.data();
                        VkDescriptorPool pool{};
                        if (const auto status = vkCreateDescriptorPool(device, &info, nullptr, &pool); status != VK_SUCCESS)
                            return Failure("vkCreateDescriptorPool", status);
                        pools.push_back(pool);
                    }
                    auto allocate = Structure<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
                    allocate.descriptorPool = pools[current];
                    allocate.descriptorSetCount = 1;
                    allocate.pSetLayouts = &pipeline.descriptors;
                    VkDescriptorSet set{};
                    const auto status = vkAllocateDescriptorSets(device, &allocate, &set);
                    if (status == VK_SUCCESS)
                        return set;
                    if (create || (status != VK_ERROR_OUT_OF_POOL_MEMORY && status != VK_ERROR_FRAGMENTED_POOL))
                        return Failure("vkAllocateDescriptorSets", status);
                }
            }

            std::shared_ptr<Context> m_context;
            std::unique_ptr<RayBuild> m_build;
            std::unique_ptr<Arena> m_arena;
            bool m_timed{};
            std::array<std::size_t, Arena::DescriptorClasses> m_currentPool{};
            std::array<VkPipelineStageFlags2, static_cast<std::size_t>(Access::DepthWrite) + 1>
                m_transitionSources{};
            std::vector<VkWriteDescriptorSet> m_writes;
            std::vector<VkDescriptorImageInfo> m_images;
            std::vector<VkDescriptorBufferInfo> m_buffers;
        };
    }

    auto VulkanBackend::Record(uint32_t) -> Result<std::unique_ptr<Encoder>>
    {
        auto encoder = std::make_unique<CommandEncoder>(m_context);
        if (auto result = encoder->Begin(); !result)
            return std::unexpected(result.error());
        return encoder;
    }

    auto VulkanBackend::Submit(uint32_t queue, std::span<Encoder* const> lists,
                               std::span<const NativeWait> waits, uint64_t signal) -> Result<void>
    {
        std::vector<VkCommandBufferSubmitInfo> buffers;
        buffers.reserve(lists.size());
        for (auto* list : lists)
        {
            auto buffer = Structure<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
            buffer.commandBuffer = static_cast<CommandEncoder*>(list)->Handle();
            buffers.push_back(buffer);
        }
        std::array<VkSemaphoreSubmitInfo, 3> dependencies{};
        for (std::size_t i = 0; i < waits.size(); ++i)
        {
            auto& dependency = dependencies[i];
            dependency = Structure<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
            dependency.semaphore = m_context->queues[waits[i].queue].timeline;
            dependency.value = waits[i].value;
            for (auto* list : lists)
                dependency.stageMask |= static_cast<CommandEncoder*>(list)->WaitStages(waits[i].consumer);
        }
        const auto& target = m_context->queues[queue];
        auto done = Structure<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
        done.semaphore = target.timeline;
        done.value = signal;
        done.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

        auto submission = Structure<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
        submission.commandBufferInfoCount = static_cast<uint32_t>(buffers.size());
        submission.pCommandBufferInfos = buffers.data();
        submission.waitSemaphoreInfoCount = static_cast<uint32_t>(waits.size());
        submission.pWaitSemaphoreInfos = dependencies.data();
        submission.signalSemaphoreInfoCount = 1;
        submission.pSignalSemaphoreInfos = &done;
        return Checked("vkQueueSubmit2", vkQueueSubmit2(target.handle, 1, &submission, VK_NULL_HANDLE));
    }
}
