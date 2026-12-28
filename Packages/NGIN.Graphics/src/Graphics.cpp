#include <NGIN/Graphics/Backend.hpp>
#include <NGIN/Graphics/Graphics.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <deque>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace NGIN::Graphics
{
    namespace
    {
        auto Invalid(std::string message, ErrorCode code = ErrorCode::InvalidArgument)
        {
            return std::unexpected(Error{code, std::move(message)});
        }

        auto State(std::string message)
        {
            return Invalid(std::move(message), ErrorCode::InvalidState);
        }

        auto Fits(std::uint64_t size, std::uint64_t offset, std::uint64_t bytes) -> bool
        {
            return bytes && offset < size && bytes <= size - offset;
        }

        auto IsCompute(Access access) -> bool
        {
            return access == Access::ComputeRead || access == Access::ComputeWrite;
        }
    }

    namespace Detail
    {
        enum class Kind { Buffer, Texture, Pipeline, AccelerationStructure };

        // Only split copies need multiple outstanding timelines. Whole uses
        // join every fragment and go back to the single point fast path.
        struct CopyHistory
        {
            struct Fragment
            {
                std::uint64_t first, end;
                QueuePoint point;
            };
            std::vector<Fragment> fragments;
            QueuePoint writer{};

            auto Apply(BufferRange range, bool write, QueuePoint next, const std::array<NativeWait, 3>& waits) -> bool
            {
                const auto ordered = [&](QueuePoint prior) {
                    return !prior.value || prior.queue == next.queue || waits[prior.queue].value >= prior.value;
                };
                // Enhanced barriers allow disjoint copies to overlap, but
                // even non-overlapping writes can share a cache line.
                if (write && !ordered(writer)) return false;
                const auto first = range.offset, end = first + range.size;
                std::vector<Fragment> remaining;
                remaining.reserve(fragments.size() + 2);
                for (const auto& fragment : fragments)
                {
                    if (first >= fragment.end || end <= fragment.first)
                    {
                        remaining.push_back(fragment);
                        continue;
                    }
                    if (!ordered(fragment.point)) return false;
                    if (fragment.first < first) remaining.push_back({fragment.first, first, fragment.point});
                    if (fragment.end > end) remaining.push_back({end, fragment.end, fragment.point});
                }
                remaining.push_back({first, end, next});
                fragments = std::move(remaining);
                if (write) writer = next;
                return true;
            }
        };

        struct Attachments
        {
            std::array<Format, MaxColorAttachments> formats{};
            std::uint32_t count = 0;
            Access depth = Access::Undefined;
            auto operator==(const Attachments&) const -> bool = default;
        };

        struct Resource
        {
            // A streamed allocation stays charged through all outstanding command pins.
            std::shared_ptr<TextureCharge> charge;
            std::shared_ptr<NativeSwapchain> owner;
            NativePtr native;
            Kind kind{};
            BufferDesc buffer;
            TextureDesc texture;
            ResourceHandle previousMip{};
            std::uint32_t mipsRemaining = 1;
            std::uint32_t refittableVertices = 0;
            bool compute = false;
            bool mesh = false;
            bool task = false;
            Attachments attachments;
            std::vector<BindingLayout> layout;
            Access state = Access::Undefined;
            QueuePoint lastUse{};
            std::unique_ptr<CopyHistory> copies;
            std::atomic<bool> destroyed = false;

            auto Supports(Access access) const -> bool
            {
                if (kind == Kind::Pipeline) return false;
                if (kind == Kind::AccelerationStructure) return access == Access::ComputeRead;
                if (owner) return access == Access::Present || access == Access::ColorAttachment;
                if (kind == Kind::Texture && texture.format == Format::D32Float)
                    return access == Access::DepthWrite || access == Access::DepthRead ||
                           access == Access::FragmentRead || access == Access::ComputeRead;
                if (kind == Kind::Texture)
                    return access == Access::CopySource || access == Access::CopyDest ||
                           (access == Access::ComputeWrite && texture.storage) ||
                           (access == Access::ColorAttachment && !IsCompressed(texture.format)) ||
                           access == Access::FragmentRead || access == Access::ComputeRead;
                if (buffer.memory == Memory::Upload) return access == Access::CopySource;
                if (buffer.memory == Memory::Readback)
                    return access == Access::CopyDest || access == Access::HostRead;
                return IsCompute(access) || access == Access::CopySource || access == Access::CopyDest ||
                       access == Access::VertexRead || access == Access::IndexRead || access == Access::IndirectRead;
            }
        };

        struct Use
        {
            std::shared_ptr<Resource> resource;
            Access first;
            Access current;
            bool declared = false;
            bool transitioned = false;
            BufferRange range{};
        };

        struct Payload
        {
            std::unordered_map<std::uint64_t, Use> uses;
            std::shared_ptr<Resource> refitSource;
            std::unique_ptr<Encoder> encoder;
            std::string timingLabel;
        };

        struct Batch
        {
            std::uint64_t value;
            std::vector<Payload> payloads;
        };

        struct Timeline
        {
            std::uint64_t submitted = 0;
            std::uint64_t completed = 0;
            std::deque<Batch> pending;
        };

        struct Slot
        {
            std::uint32_t generation = 1;
            std::shared_ptr<Resource> resource;
        };

        struct Context
        {
            explicit Context(std::unique_ptr<Backend> provider) : backend(std::move(provider))
            {
                static std::atomic<std::uint64_t> s_nextId{1};
                id = s_nextId++;
            }

            ~Context()
            {
                for (std::uint32_t i = 0; i < timelines.size(); ++i)
                    if (!timelines[i].pending.empty())
                        static_cast<void>(backend->Wait(i, timelines[i].submitted));
            }

            std::unique_ptr<Backend> backend;
            std::uint64_t id;
            std::mutex mutex;
            std::vector<Slot> slots;
            std::vector<std::uint32_t> freeSlots;
            std::array<Timeline, 3> timelines;
            std::atomic<bool> timingEnabled{false};
            std::deque<GpuTiming> timings;
            std::optional<Error> timingError;
            std::atomic<bool> lost = false;
            std::once_flag firstLoss;
            Error loss{};

            // Preserve the first failure, including the native diagnostics. A
            // lost device may release objects but cannot accept more GPU work.
            template<class F>
            auto Invoke(F&& operation) -> decltype(operation())
            {
                if (lost.load(std::memory_order_acquire)) return std::unexpected(loss);
                auto result = operation();
                if (!result && result.error().code == ErrorCode::DeviceLost)
                {
                    std::call_once(firstLoss, [&] {
                        loss = result.error();
                        lost.store(true, std::memory_order_release);
                    });
                }
                return result;
            }

            auto Insert(std::shared_ptr<Resource> resource) -> ResourceHandle
            {
                std::lock_guard lock(mutex);
                if (freeSlots.empty())
                {
                    freeSlots.push_back(static_cast<std::uint32_t>(slots.size()));
                    slots.emplace_back();
                }
                const auto index = freeSlots.back();
                freeSlots.pop_back();
                slots[index].resource = std::move(resource);
                return {id, index, slots[index].generation};
            }

            // The caller holds mutex. Acquiring a strong reference pins the native object.
            auto Lookup(ResourceHandle handle) -> std::shared_ptr<Resource>
            {
                if (handle.device != id || handle.slot >= slots.size()) return {};
                const auto& slot = slots[handle.slot];
                return slot.generation == handle.generation ? slot.resource : nullptr;
            }

            void Release(ResourceHandle handle)
            {
                auto& slot = slots[handle.slot];
                slot.resource->destroyed = true;
                slot.resource.reset();
                if (++slot.generation) freeSlots.push_back(handle.slot);
            }

            auto Valid(QueuePoint point) const -> bool
            {
                return point.device == id && point.queue < timelines.size() &&
                       point.value && point.value <= timelines[point.queue].submitted;
            }

            auto Retire(std::uint32_t queue, std::uint64_t value) -> Result<void>
            {
                auto& timeline = timelines[queue];
                timeline.completed = std::max(timeline.completed, value);
                while (!timeline.pending.empty() && timeline.pending.front().value <= value)
                {
                    auto& batch = timeline.pending.front();
                    for (auto& payload : batch.payloads)
                    {
                        if (payload.timingLabel.empty()) continue;
                        auto pair = Invoke([&] { return payload.encoder->ReadTiming(); });
                        if (!pair)
                        {
                            if (!timingError) timingError = std::move(pair.error());
                            continue;
                        }
                        if (!pair->validBits || pair->validBits > 64 || !std::isfinite(pair->periodNs) || pair->periodNs <= 0)
                        {
                            timingError = Error{ErrorCode::BackendFailure, "Invalid native timestamp properties"};
                            continue;
                        }
                        // Queue counters can wrap, and high bits may be undefined.
                        const auto mask = UINT64_MAX >> (64 - pair->validBits);
                        const auto ticks = (pair->end - pair->begin) & mask;
                        if (timings.size() == 2048) timings.pop_front();
                        timings.push_back({std::move(payload.timingLabel), {id, queue, batch.value},
                                           static_cast<double>(ticks) * pair->periodNs, pair->begin & mask,
                                           pair->end & mask, pair->periodNs, pair->validBits});
                    }
                    timeline.pending.pop_front();
                }
                if (lost) return std::unexpected(loss);
                return {};
            }

            auto HostBuffer(Buffer handle, Memory memory, std::uint64_t offset, std::size_t bytes)
                -> Result<std::shared_ptr<Resource>>
            {
                auto resource = Lookup(handle);
                if (!resource || resource->kind != Kind::Buffer || resource->buffer.memory != memory ||
                    !Fits(resource->buffer.size, offset, bytes))
                    return Invalid("Invalid buffer, host memory class or byte range");
                // Registry + this local reference. Any recording or pending batch prevents host access.
                if (resource.use_count() > 2) return State("Buffer is pinned by GPU work");
                if (memory == Memory::Readback && resource->state != Access::HostRead)
                    return State("Readback requires a completed HostRead transition");
                return resource;
            }
        };

        struct Recording
        {
            std::shared_ptr<Context> context;
            std::uint32_t queue;
            Payload payload;
            bool restricted = false;
            bool accessed = false;
            Resource* target = nullptr;
            Attachments attachments;
            Resource* pipeline = nullptr;
            Resource* indices = nullptr;
            std::vector<NativeBinding> bindings;
            std::vector<NativeResource*> textureDescriptors;
            std::vector<std::uint32_t> mipCounts;

            auto Pin(ResourceHandle handle, Access required) -> Result<Resource*>
            {
                if (handle.device != context->id) return Invalid("Foreign or null handle");
                const auto key = (std::uint64_t(handle.generation) << 32) | handle.slot;
                auto it = payload.uses.find(key);
                if (it == payload.uses.end())
                {
                    std::lock_guard lock(context->mutex);
                    auto resource = context->Lookup(handle);
                    if (!resource) return Invalid("Stale resource handle");
                    if (restricted && resource->kind != Kind::Pipeline)
                        return State("Pass used an undeclared buffer or texture");
                    it = payload.uses.emplace(key, Use{std::move(resource), required, required}).first;
                }
                if (it->second.resource->destroyed) return Invalid("Released resource handle");
                if (it->second.current != required) return State("Missing barrier or inconsistent before access");
                return it->second.resource.get();
            }

            auto Get(ResourceHandle handle, Kind kind, Access required) -> Result<Resource*>
            {
                accessed = true;
                auto resource = Pin(handle, required);
                if (!resource) return std::unexpected(resource.error());
                if ((*resource)->kind != kind || (kind != Kind::Pipeline && !(*resource)->Supports(required)))
                    return Invalid("Incompatible resource kind or access");
                return *resource;
            }

            auto Contains(Buffer handle, std::uint64_t offset, std::uint64_t bytes) const -> bool
            {
                if (!restricted) return true;
                const auto& range = payload.uses.at((std::uint64_t(handle.generation) << 32) | handle.slot).range;
                return !range.size || (offset >= range.offset && Fits(range.size, offset - range.offset, bytes));
            }
        };
    }

    using namespace Detail;

    Device::Device(std::unique_ptr<Backend> backend) : m_context(std::make_shared<Context>(std::move(backend))) {}
    Device::~Device() = default;
    auto Device::Info() const -> const DeviceInfo& { return m_context->backend->Info(); }
    auto Device::Budget() const -> MemoryBudget { return m_context->backend->Budget(); }
    void Device::Account(ResourceHandle handle, const std::shared_ptr<Detail::TextureCharge>& charge)
    {
        std::lock_guard lock(m_context->mutex);
        m_context->Lookup(handle)->charge = charge;
    }
    auto Device::PipelineCache() -> Result<std::vector<std::byte>>
    {
        return m_context->Invoke([&] { return m_context->backend->PipelineCache(); });
    }

    auto Device::CreateSwapchain(const SwapchainDesc& desc) -> Result<std::unique_ptr<Swapchain>>
    {
        if (!desc.width || !desc.height || !desc.window.window) return Invalid("Missing window or extent");
        auto chain = m_context->Invoke([&] { return m_context->backend->CreateSwapchain(desc); });
        if (!chain) return std::unexpected(chain.error());
        return std::unique_ptr<Swapchain>(new Swapchain(m_context, std::move(*chain)));
    }

    Swapchain::Swapchain(std::shared_ptr<Context> context, std::unique_ptr<NativeSwapchain> chain)
        : m_context(std::move(context)), m_chain(std::move(chain)) {}

    Swapchain::~Swapchain()
    {
        std::lock_guard lock(m_context->mutex);
        if (auto resource = m_context->Lookup(m_current))
        {
            if (resource->lastUse.value) m_lastUse = resource->lastUse;
            m_context->Release(m_current);
        }
        if (m_lastUse.value && m_context->backend->Wait(m_lastUse.queue, m_lastUse.value))
            static_cast<void>(m_context->Retire(m_lastUse.queue, m_lastUse.value));
        m_chain.reset();
    }

    auto Swapchain::Acquire() -> Result<AcquiredImage>
    {
        if (m_current.device) return State("Present the outstanding image before acquiring again");
        auto image = m_context->Invoke([&] { return m_chain->Acquire(); });
        if (!image) return std::unexpected(image.error());
        auto resource = std::make_shared<Resource>();
        resource->kind = Kind::Texture;
        resource->native = std::move(image->resource);
        resource->texture = image->desc;
        resource->owner = m_chain;
        resource->state = image->initial;
        m_current = Texture{m_context->Insert(std::move(resource))};
        return AcquiredImage{m_current, std::move(image->desc), image->initial};
    }

    auto Swapchain::Present() -> Result<void>
    {
        std::lock_guard lock(m_context->mutex);
        auto image = m_context->Lookup(m_current);
        if (!image || !image->lastUse.value || image->state != Access::Present)
            return State("Presentation requires a submitted image in Present state");
        m_lastUse = image->lastUse;
        auto result = m_context->Invoke([&] { return m_chain->Present(); });
        m_context->Release(m_current);
        m_current = {};
        return result;
    }

    auto Device::CreateBuffer(const BufferDesc& desc) -> Result<Buffer>
    {
        if (!desc.size || desc.memory < Memory::Device || desc.memory > Memory::Readback) return Invalid("Invalid buffer descriptor");
        auto native = m_context->Invoke([&] { return m_context->backend->CreateBuffer(desc); });
        if (!native) return std::unexpected(native.error());
        auto r = std::make_shared<Resource>();
        r->kind = Kind::Buffer;
        r->native = std::move(*native);
        r->buffer = desc;
        if (desc.memory == Memory::Upload) r->state = Access::CopySource;
        if (desc.memory == Memory::Readback) r->state = Access::CopyDest;
        return Buffer{m_context->Insert(std::move(r))};
    }

    auto Device::CreateAccelerationStructure(std::span<const std::array<float, 3>> vertices,
                                             QueuePoint* ready, bool allowUpdate) -> Result<AccelerationStructure>
    {
        return BuildAccelerationStructure(vertices, ready, allowUpdate, nullptr);
    }

    auto Device::RefitAccelerationStructure(AccelerationStructure source, std::span<const std::array<float, 3>> vertices,
                                            QueuePoint* ready) -> Result<AccelerationStructure>
    {
        return BuildAccelerationStructure(vertices, ready, true, &source);
    }

    auto Device::BuildAccelerationStructure(std::span<const std::array<float, 3>> vertices, QueuePoint* ready,
                                            bool allowUpdate, const AccelerationStructure* source)
        -> Result<AccelerationStructure>
    {
        if (vertices.empty() || vertices.size() % 3 || vertices.size() > UINT32_MAX)
            return Invalid("Expected complete triangles with a 32-bit vertex count");
        if (!Info().rayQueries) return Invalid("Inline ray queries unavailable", ErrorCode::Unsupported);
        for (const auto& v : vertices)
            if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]))
                return Invalid("Acceleration structure vertices must be finite");
        std::shared_ptr<Resource> original;
        if (source)
        {
            std::lock_guard lock(m_context->mutex);
            original = m_context->Lookup(*source);
            if (!original || original->kind != Kind::AccelerationStructure || !original->refittableVertices)
                return Invalid("Refit requires an update-enabled acceleration structure on this device");
            if (original->refittableVertices != vertices.size())
                return Invalid("Refit must preserve triangle count");
        }
        auto cmd = Record(Queue::Graphics, source ? "Refit triangle acceleration structure" :
                                                   "Build triangle acceleration structure");
        if (!cmd) return std::unexpected(cmd.error());
        // The only write to the source was its build on this same queue. Other
        // queues may still be reading it. Pin without changing their dependencies.
        cmd->m_recording->payload.refitSource = original;
        auto native = m_context->Invoke([&] {
            return cmd->m_recording->payload.encoder->BuildAccelerationStructure(
                vertices, allowUpdate, original ? original->native.get() : nullptr);
        });
        if (!native) return std::unexpected(native.error());
        auto list = cmd->Close();
        if (!list) return std::unexpected(list.error());
        auto resource = std::make_shared<Resource>();
        resource->kind = Kind::AccelerationStructure;
        if (allowUpdate) resource->refittableVertices = static_cast<std::uint32_t>(vertices.size());
        resource->native = std::move(*native);
        // The build changes Undefined to ComputeRead. Submission pins both levels
        // even when the owner destroys the handle before the GPU reaches it.
        const AccelerationStructure result{m_context->Insert(resource)};
        const auto key = (std::uint64_t(result.generation) << 32) | result.slot;
        list->m_recording->payload.uses.emplace(key, Use{resource, Access::Undefined, Access::ComputeRead});
        auto point = Submit(std::move(*list));
        if (!point)
        {
            static_cast<void>(Destroy(result));
            return std::unexpected(point.error());
        }
        if (ready) *ready = *point;
        return result;
    }

    static auto CheckTexture(const TextureDesc& desc, const DeviceInfo& limits) -> Result<void>
    {
        if (!desc.width || !desc.height || desc.format < Format::RGBA8 || desc.format > Format::RGBA32Float ||
            desc.format == Format::NoColor)
            return Invalid("Invalid texture descriptor");
        if (desc.storage && !IsStorageFormat(desc.format))
            return Invalid("Storage images require R32Float or RGBA32Float");
        if (desc.storage && !limits.maxStorageTextures)
            return Invalid("Typed storage textures unavailable", ErrorCode::Unsupported);
        if (IsCompressed(desc.format))
        {
            if (!limits.bcTextures) return Invalid("Block compression unavailable", ErrorCode::Unsupported);
            if (desc.width % 4 || desc.height % 4) return Invalid("BC base extent must be a multiple of four");
        }
        if (limits.maxTextureWidth && desc.width > limits.maxTextureWidth)
            return std::unexpected(Error{ErrorCode::Unsupported, "Texture width exceeds maxTextureWidth " +
                                                               std::to_string(limits.maxTextureWidth)});
        if (limits.maxTextureHeight && desc.height > limits.maxTextureHeight)
            return std::unexpected(Error{ErrorCode::Unsupported, "Texture height exceeds maxTextureHeight " +
                                                               std::to_string(limits.maxTextureHeight)});
        return {};
    }

    auto Device::CreateTexture(const TextureDesc& desc) -> Result<Texture>
    {
        if (auto result = CheckTexture(desc, Info()); !result) return std::unexpected(result.error());
        auto native = m_context->Invoke([&] { return m_context->backend->CreateTexture(desc); });
        if (!native) return std::unexpected(native.error());
        auto r = std::make_shared<Resource>();
        r->kind = Kind::Texture;
        r->native = std::move(*native);
        r->texture = desc;
        return Texture{m_context->Insert(std::move(r))};
    }

    auto Device::CreateTextureSet(const TextureDesc& base, std::uint32_t mips, std::uint32_t layers)
        -> Result<std::vector<Texture>>
    {
        if (auto result = CheckTexture(base, Info()); !result) return std::unexpected(result.error());
        if (!layers || !mips || mips > static_cast<std::uint32_t>(std::bit_width(std::max(base.width, base.height))))
            return Invalid("Invalid texture mip or layer count");
        if (layers > Info().maxTextureLayers)
            return Invalid("Layer count exceeds maxTextureLayers", ErrorCode::Unsupported);
        auto views = m_context->Invoke([&] { return m_context->backend->CreateTextureSet(base, mips, layers); });
        if (!views) return std::unexpected(views.error());
        if (views->size() != std::uint64_t(mips) * layers || std::ranges::any_of(*views, [](const auto& view) { return !view; }))
            return Invalid("Provider returned incomplete texture set", ErrorCode::BackendFailure);
        std::vector<Texture> handles;
        handles.reserve(views->size());
        for (auto& view : *views)
        {
            const auto mip = handles.size() % mips;
            auto resource = std::make_shared<Resource>();
            resource->kind = Kind::Texture;
            resource->texture = base;
            if (mip) resource->previousMip = handles.back();
            resource->mipsRemaining = mips - static_cast<std::uint32_t>(mip);
            resource->texture.width = std::max(1u, base.width >> mip);
            resource->texture.height = std::max(1u, base.height >> mip);
            resource->native = std::move(view);
            handles.push_back(Texture{m_context->Insert(std::move(resource))});
        }
        return handles;
    }

    auto Device::CreatePipeline(const PipelineDesc& desc) -> Result<Pipeline>
    {
        const bool compute = !desc.compute.empty();
        const bool mesh = !desc.mesh.empty();
        const bool task = !desc.task.empty();
        const bool depthOnly = desc.colorFormat == Format::NoColor;
        if (desc.depth < DepthMode::Disabled || desc.depth > DepthMode::GreaterEqual ||
            (!depthOnly && !IsColorFormat(desc.colorFormat)) || (desc.maskedDepth && !depthOnly))
            return Invalid("Invalid attachment format or depth mode");
        if (desc.depthReadOnly && desc.depth == DepthMode::Disabled)
            return Invalid("Read-only depth requires a depth test");
        if (!desc.additionalColors.empty() && (compute || depthOnly))
            return Invalid("Additional colors require a color pipeline");
        if (desc.additionalColors.size() >= MaxColorAttachments ||
            desc.additionalColors.size() >= Info().maxColorAttachments)
            return Invalid("Color attachment limit exceeded", ErrorCode::Unsupported);
        for (const auto& target : desc.additionalColors)
        {
            if (!IsColorFormat(target.format)) return Invalid("Invalid color target format");
            if (!Info().independentBlend && target.premultipliedAlpha != desc.premultipliedAlpha)
                return Invalid("Independent target blending unavailable", ErrorCode::Unsupported);
        }
        if ((task && !mesh) || (mesh && (!desc.vertex.empty() || compute)))
            return Invalid("Mesh replaces vertex, and task requires mesh");
        if (compute && (!desc.vertex.empty() || !desc.fragment.empty() || desc.depth != DepthMode::Disabled || depthOnly))
            return Invalid("Compute pipelines cannot specify graphics stages or depth");
        if (!compute && ((!mesh && desc.vertex.empty()) || desc.fragment.empty() != (depthOnly && !desc.maskedDepth) ||
                         (depthOnly && (desc.depth == DepthMode::Disabled || desc.premultipliedAlpha))))
            return Invalid("Graphics pipeline requires a geometry stage and compatible attachments");
        if (mesh && !Info().meshShaders)
            return Invalid("Mesh shaders unavailable on this device", ErrorCode::Unsupported);
        if (task && !Info().taskShaders)
            return Invalid("Task shaders unavailable on this device", ErrorCode::Unsupported);
        std::uint64_t textures = 0, stores = 0;
        bool acceleration = false;
        for (const auto& layout : desc.bindings)
        {
            const bool buffer = layout.type == BindingType::ReadBuffer || layout.type == BindingType::WriteBuffer;
            const bool storage = layout.type == BindingType::StorageTexture;
            if ((depthOnly && !desc.maskedDepth && !buffer) || layout.type < BindingType::ReadBuffer ||
                layout.type > BindingType::AccelerationStructure || (buffer && (!layout.stride || layout.stride % 4)) ||
                (!compute && (layout.type == BindingType::WriteBuffer || storage)))
                return Invalid("Invalid binding type or structured buffer stride");
            if (layout.type == BindingType::AccelerationStructure)
            {
                if (!compute || layout.stride || acceleration)
                    return Invalid("Expected one compute acceleration structure with zero stride");
                if (!Info().rayQueries) return Invalid("Inline ray queries unavailable", ErrorCode::Unsupported);
                acceleration = true;
            }
            if (storage ? (!IsStorageFormat(layout.storageFormat) || layout.stride) :
                          layout.storageFormat != Format::NoColor)
                return Invalid("Invalid storage image format");
            if (storage && ++stores > Info().maxStorageTextures)
                return Invalid("Storage texture limit exceeded", ErrorCode::Unsupported);
            if (std::ranges::count(desc.bindings, layout.slot, &BindingLayout::slot) != 1)
                return Invalid("Duplicate binding slot");
            if (!layout.count || (layout.type != BindingType::SampledTexture && layout.count != 1))
                return Invalid("Only sampled textures support descriptor arrays");
            if (layout.type == BindingType::SampledTexture)
            {
                const auto end = std::uint64_t(layout.slot) + layout.count;
                if (end > (std::uint64_t{1} << 32)) return Invalid("Descriptor range overflows");
                for (const auto& other : desc.bindings)
                    if ((other.type == BindingType::SampledTexture || other.type == BindingType::ReadBuffer ||
                         other.type == BindingType::AccelerationStructure) &&
                        other.slot > layout.slot && other.slot < end)
                        return Invalid("Overlapping shader resource register ranges");
                textures += layout.count;
                if (textures > Info().maxSampledTextures)
                    return Invalid("Sampled texture limit exceeded", ErrorCode::Unsupported);
            }
        }
        auto native = m_context->Invoke([&] { return m_context->backend->CreatePipeline(desc); });
        if (!native) return std::unexpected(native.error());
        auto r = std::make_shared<Resource>();
        r->kind = Kind::Pipeline;
        r->compute = compute;
        r->mesh = mesh;
        r->task = task;
        if (desc.depth != DepthMode::Disabled)
            r->attachments.depth = desc.depthReadOnly ? Access::DepthRead : Access::DepthWrite;
        if (!depthOnly && !compute)
        {
            r->attachments.formats[r->attachments.count++] = desc.colorFormat;
            for (const auto& target : desc.additionalColors)
                r->attachments.formats[r->attachments.count++] = target.format;
        }
        r->layout.assign(desc.bindings.begin(), desc.bindings.end());
        r->native = std::move(*native);
        return Pipeline{m_context->Insert(std::move(r))};
    }

    auto Device::Destroy(ResourceHandle handle) -> Result<void>
    {
        std::lock_guard lock(m_context->mutex);
        auto resource = m_context->Lookup(handle);
        if (!resource) return Invalid("Stale or foreign handle");
        if (resource->owner) return State("Swapchain owns this texture");
        m_context->Release(handle);
        return {};
    }

    auto Device::Write(Buffer handle, std::uint64_t offset, std::span<const std::byte> bytes) -> Result<void>
    {
        std::lock_guard lock(m_context->mutex);
        auto r = m_context->HostBuffer(handle, Memory::Upload, offset, bytes.size());
        if (!r) return std::unexpected(r.error());
        return m_context->Invoke([&] { return m_context->backend->Write(*(*r)->native, offset, bytes); });
    }

    auto Device::Read(Buffer handle, std::uint64_t offset, std::span<std::byte> bytes) -> Result<void>
    {
        std::lock_guard lock(m_context->mutex);
        auto r = m_context->HostBuffer(handle, Memory::Readback, offset, bytes.size());
        if (!r) return std::unexpected(r.error());
        return m_context->Invoke([&] { return m_context->backend->Read(*(*r)->native, offset, bytes); });
    }

    auto Device::Record(Queue role, const std::string& label) -> Result<CommandRecorder>
    {
        if (role < Queue::Graphics || role > Queue::Transfer) return Invalid("Unknown queue role");
        const auto queue = Info().queues[static_cast<std::size_t>(role)];
        if (queue >= m_context->timelines.size()) return Invalid("Invalid backend queue mapping");
        auto encoder = m_context->Invoke([&] { return m_context->backend->Record(queue); });
        if (!encoder) return std::unexpected(encoder.error());
        static const std::string s_defaultName = "NGIN commands";
        const auto& name = label.empty() ? s_defaultName : label;
        (*encoder)->SetName(name);
        auto r = std::make_unique<Recording>();
        if (m_context->timingEnabled.load(std::memory_order_relaxed))
        {
            auto result = m_context->Invoke([&] { return (*encoder)->BeginTiming(); });
            if (!result) return std::unexpected(result.error());
            r->payload.timingLabel = name;
        }
        r->context = m_context;
        r->queue = queue;
        r->payload.encoder = std::move(*encoder);
        return CommandRecorder{std::move(r)};
    }

    auto Device::Submit(CommandList&& list, std::span<const WaitPoint> waits) -> Result<QueuePoint>
    {
        return Submit(std::span(&list, 1), waits);
    }

    auto Device::Submit(std::span<CommandList> lists, std::span<const WaitPoint> waits) -> Result<QueuePoint>
    {
        if (lists.empty() || !lists.front().m_recording) return Invalid("Empty submission");
        auto& context = *m_context;
        std::lock_guard lock(context.mutex);
        const auto queue = lists.front().m_recording->queue;
        auto& timeline = context.timelines[queue];
        std::array<NativeWait, 3> dependencies{};
        for (const auto& [point, consumer] : waits)
        {
            if (consumer < Access::Undefined || consumer > Access::DepthWrite) return Invalid("Invalid wait access");
            if (!context.Valid(point)) return Invalid("Unknown queue point");
            if (point.queue == queue) continue;
            auto& dep = dependencies[point.queue];
            const auto scope = dep.value && dep.consumer != consumer ? Access::Undefined : consumer;
            dep = {point.queue, std::max(dep.value, point.value), scope};
        }
        std::vector<NativeWait> nativeWaits;
        for (const auto& dep : dependencies)
            if (dep.value) nativeWaits.push_back(dep);

        const QueuePoint point{context.id, queue, timeline.submitted + 1};
        struct Pending
        {
            Access access;
            QueuePoint last;
            std::unique_ptr<CopyHistory> copies;
        };
        std::unordered_map<Resource*, Pending> states;
        std::vector<Encoder*> encoders;
        for (const auto& list : lists)
        {
            const auto& r = list.m_recording;
            if (!r || r->context.get() != &context || r->queue != queue)
                return Invalid("Consumed list, foreign device or mixed queues");
            encoders.push_back(r->payload.encoder.get());
            for (const auto& [key, use] : r->payload.uses)
            {
                auto* resource = use.resource.get();
                if (resource->kind == Kind::Pipeline) continue;
                if (resource->owner && (resource->destroyed || queue != Info().queues[0]))
                    return State("Swapchain image expired or submitted on a non-graphics queue");
                auto [it, first] = states.try_emplace(resource, resource->state, resource->lastUse, nullptr);
                auto& state = it->second;
                if (first && resource->copies) state.copies = std::make_unique<CopyHistory>(*resource->copies);
                if (state.access != use.first) return State("Submitted access disagrees with resource state");
                if (state.copies && !use.transitioned) return State("Buffer range join requires a barrier");
                if (!state.copies && state.last.value && state.last.queue != queue &&
                    dependencies[state.last.queue].value < state.last.value)
                    return State("Missing cross-queue dependency");
                const auto capacity = resource->buffer.size;
                // A transition from a shader, index or host access into the
                // copy domain is a whole-buffer synchronization point.
                const bool split = r->restricted && use.range.size && (use.first == Access::Undefined ||
                    use.first == Access::CopySource || use.first == Access::CopyDest);
                if (split && !state.copies)
                {
                    state.copies = std::make_unique<CopyHistory>();
                    if (state.last.value) state.copies->fragments.push_back({0, capacity, state.last});
                }
                if (state.copies)
                {
                    const auto range = split ? use.range : BufferRange{0, capacity};
                    if (!state.copies->Apply(range, use.current == Access::CopyDest, point, dependencies))
                        return State("Missing cross-queue buffer range dependency");
                    if (!split) state.copies.reset();
                }
                state.access = use.current;
                state.last = point;
            }
        }

        // Allocate retention storage before crossing the native submission boundary.
        auto& batch = timeline.pending.emplace_back();
        batch.value = point.value;
        batch.payloads.reserve(lists.size());
        auto result = context.Invoke([&] { return context.backend->Submit(queue, encoders, nativeWaits, point.value); });
        if (!result)
        {
            timeline.pending.pop_back();
            return std::unexpected(result.error());
        }
        for (auto& [resource, state] : states)
        {
            resource->state = state.access;
            resource->lastUse = point;
            resource->copies = std::move(state.copies);
        }
        for (auto& list : lists)
        {
            batch.payloads.push_back(std::move(list.m_recording->payload));
            list.m_recording.reset();
        }
        timeline.submitted = point.value;
        return point;
    }

    auto Device::Poll(QueuePoint point) -> Result<bool>
    {
        std::lock_guard lock(m_context->mutex);
        if (!m_context->Valid(point)) return Invalid("Unknown queue point");
        auto value = m_context->Invoke([&] { return m_context->backend->Completed(point.queue); });
        if (!value) return std::unexpected(value.error());
        if (auto result = m_context->Retire(point.queue, *value); !result) return std::unexpected(result.error());
        return *value >= point.value;
    }

    auto Device::Wait(QueuePoint point) -> Result<void>
    {
        {
            std::lock_guard lock(m_context->mutex);
            if (!m_context->Valid(point)) return Invalid("Unknown queue point");
            if (m_context->lost) return std::unexpected(m_context->loss);
            if (m_context->timelines[point.queue].completed >= point.value) return {};
        }
        auto result = m_context->Invoke([&] { return m_context->backend->Wait(point.queue, point.value); });
        if (!result) return result;
        std::lock_guard lock(m_context->mutex);
        return m_context->Retire(point.queue, point.value);
    }

    auto Device::Collect() -> Result<void>
    {
        std::lock_guard lock(m_context->mutex);
        if (m_context->lost) return std::unexpected(m_context->loss);
        for (std::uint32_t i = 0; i < m_context->timelines.size(); ++i)
        {
            if (m_context->timelines[i].pending.empty()) continue;
            auto completed = m_context->Invoke([&] { return m_context->backend->Completed(i); });
            if (!completed) return std::unexpected(completed.error());
            if (auto result = m_context->Retire(i, *completed); !result) return result;
        }
        return {};
    }

    auto Device::SetGpuTiming(bool enabled) -> Result<void>
    {
        if (m_context->lost) return std::unexpected(m_context->loss);
        if (enabled && !Info().gpuTimestamps)
            return Invalid("GPU timing is unavailable on this device", ErrorCode::Unsupported);
        m_context->timingEnabled.store(enabled, std::memory_order_relaxed);
        return {};
    }

    auto Device::DrainGpuTimings() -> Result<std::vector<GpuTiming>>
    {
        if (auto result = Collect(); !result) return std::unexpected(result.error());
        std::lock_guard lock(m_context->mutex);
        if (auto error = std::exchange(m_context->timingError, {})) return std::unexpected(std::move(*error));
        auto& pending = m_context->timings;
        std::vector<GpuTiming> output;
        output.reserve(pending.size());
        while (!pending.empty())
        {
            output.push_back(std::move(pending.front()));
            pending.pop_front();
        }
        return output;
    }

    CommandList::CommandList(std::unique_ptr<Recording> r) : m_recording(std::move(r)) {}
    CommandList::CommandList(CommandList&&) noexcept = default;
    auto CommandList::operator=(CommandList&&) noexcept -> CommandList& = default;
    CommandList::~CommandList() = default;
    CommandRecorder::CommandRecorder(std::unique_ptr<Recording> r) : m_recording(std::move(r)) {}
    CommandRecorder::CommandRecorder(CommandRecorder&&) noexcept = default;
    auto CommandRecorder::operator=(CommandRecorder&&) noexcept -> CommandRecorder& = default;
    CommandRecorder::~CommandRecorder() = default;

    auto CommandRecorder::Barrier(ResourceHandle handle, Access before, Access after) -> Result<void>
    {
        if (!m_recording || m_recording->target) return State("Barrier requires recording outside rendering");
        if (m_recording->restricted) return State("Pass cannot override declared resource transitions");
        auto r = m_recording->Pin(handle, before);
        if (!r) return std::unexpected(r.error());
        if ((*r)->kind == Kind::AccelerationStructure || !(*r)->Supports(after) ||
            (before != Access::Undefined && !(*r)->Supports(before)))
            return Invalid("Access incompatible with resource");
        auto result = m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->Barrier(*(*r)->native, before, after);
        });
        if (result)
        {
            const auto key = (std::uint64_t(handle.generation) << 32) | handle.slot;
            auto& use = m_recording->payload.uses.at(key);
            use.current = after;
            use.transitioned = true;
            m_recording->pipeline = nullptr;
        }
        return result;
    }

    auto CommandRecorder::RestrictTo(std::span<const ResourceAccess> declarations,
                                     std::span<const BufferRegion> regions) -> Result<void>
    {
        if (!m_recording || m_recording->target || m_recording->restricted || m_recording->accessed)
            return State("Expected a recorder after its initial barriers");
        auto& recording = *m_recording;
        // The preamble can only contain resources from the declaration.
        // Mark each entry to also reject duplicate declarations.
        for (const auto& [handle, access] : declarations)
        {
            auto resource = recording.Pin(handle, access);
            if (!resource) return std::unexpected(resource.error());
            if (!(*resource)->Supports(access)) return Invalid("Incompatible declared access");
            auto& use = recording.payload.uses.at((std::uint64_t(handle.generation) << 32) | handle.slot);
            if (use.declared) return Invalid("Duplicate resource declaration");
            use.declared = true;
        }
        if (recording.payload.uses.size() != declarations.size())
            return State("Initial barriers reference undeclared resources");
        for (const auto& [buffer, range, capacity] : regions)
        {
            const auto it = recording.payload.uses.find((std::uint64_t(buffer.generation) << 32) | buffer.slot);
            if (buffer.device != recording.context->id || it == recording.payload.uses.end())
                return Invalid("Range for an undeclared buffer");
            auto& use = it->second;
            if (use.resource->kind != Kind::Buffer || !use.transitioned || use.range.size ||
                (use.current != Access::CopySource && use.current != Access::CopyDest) ||
                capacity != use.resource->buffer.size || !Fits(capacity, range.offset, range.size))
                return Invalid("Expected one bounded range per transitioned copy buffer");
            use.range = range;
        }
        recording.restricted = true;
        return {};
    }

    auto CommandRecorder::CopyBuffer(Buffer src, std::uint64_t srcOffset, Buffer dst,
                                     std::uint64_t dstOffset, std::uint64_t bytes) -> Result<void>
    {
        if (!m_recording || m_recording->target) return State("Copy requires recording outside rendering");
        auto from = m_recording->Get(src, Kind::Buffer, Access::CopySource);
        if (!from) return std::unexpected(from.error());
        auto to = m_recording->Get(dst, Kind::Buffer, Access::CopyDest);
        if (!to) return std::unexpected(to.error());
        if (!Fits((*from)->buffer.size, srcOffset, bytes) || !Fits((*to)->buffer.size, dstOffset, bytes) ||
            !m_recording->Contains(src, srcOffset, bytes) || !m_recording->Contains(dst, dstOffset, bytes))
            return Invalid("Buffer copy out of range");
        return m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->CopyBuffer(*(*from)->native, srcOffset, *(*to)->native, dstOffset, bytes);
        });
    }

    auto CommandRecorder::CopyTexture(Texture texture, Buffer buffer, std::uint32_t pitch, bool toTexture,
                                      std::optional<Rect> region, std::uint64_t offset) -> Result<void>
    {
        if (!m_recording || m_recording->target) return State("Copy requires recording outside rendering");
        auto t = m_recording->Get(texture, Kind::Texture, toTexture ? Access::CopyDest : Access::CopySource);
        if (!t) return std::unexpected(t.error());
        auto b = m_recording->Get(buffer, Kind::Buffer, toTexture ? Access::CopySource : Access::CopyDest);
        if (!b) return std::unexpected(b.error());
        const auto& desc = (*t)->texture;
        const auto area = region.value_or(Rect{0, 0, desc.width, desc.height});
        if (!Fits(desc.width, area.x, area.width) || !Fits(desc.height, area.y, area.height))
            return Invalid("Texture copy region exceeds the view");
        const auto block = BlockExtent(desc.format);
        if (area.x % block || area.y % block || (area.width % block && area.x + area.width != desc.width) ||
            (area.height % block && area.y + area.height != desc.height))
            return Invalid("BC copy region must cover whole blocks except at the image edge");
        const auto width = ((std::uint64_t(area.width) + block - 1) / block) * BytesPerBlock(desc.format);
        const auto rows = (std::uint64_t(area.height) + block - 1) / block;
        if (pitch % 256 || pitch < width || offset % 512 ||
            !Fits((*b)->buffer.size, offset, std::uint64_t(pitch) * rows) ||
            !m_recording->Contains(buffer, offset, std::uint64_t(pitch) * rows))
            return Invalid("Texture copy requires a 256-byte pitch, 512-byte offset and enough padded rows");
        return m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->CopyTexture(*(*t)->native, *(*b)->native, pitch, toTexture, area, offset);
        });
    }

    auto CommandRecorder::Bind(Pipeline pipeline, std::span<const Binding> bindings) -> Result<void>
    {
        if (!m_recording) return State("Recorder closed");
        auto& record = *m_recording;
        auto p = record.Get(pipeline, Kind::Pipeline, Access::Undefined);
        if (!p) return std::unexpected(p.error());
        const auto& desc = **p;
        if (desc.compute == (record.target != nullptr))
            return State("Pipeline incompatible with current rendering scope");
        if (record.target && record.attachments != desc.attachments)
            return State("Pipeline attachments do not match the rendering scope");
        if (bindings.size() != desc.layout.size()) return Invalid("Binding count mismatch");
        record.bindings.clear();
        record.textureDescriptors.clear();
        record.mipCounts.clear();
        std::size_t total = 0;
        for (const auto& layout : desc.layout)
            if (layout.count > 1) total += layout.count;
        record.textureDescriptors.reserve(total);
        const auto textureRead = desc.compute ? Access::ComputeRead : Access::FragmentRead;
        const auto chain = [&](std::span<const Texture> levels) -> Result<NativeResource*> {
            if (levels.empty()) return Invalid("Missing texture mip chain");
            NativeResource* view = nullptr;
            ResourceHandle previous{};
            for (auto texture : levels)
            {
                auto level = record.Get(texture, Kind::Texture, textureRead);
                if (!level) return std::unexpected(level.error());
                if (!view)
                {
                    if ((*level)->mipsRemaining != levels.size())
                        return Invalid("Mip chain must include every level after the selected base");
                    view = (*level)->native.get();
                }
                else if ((*level)->previousMip != previous)
                    return Invalid("Mip chain must be contiguous and belong to one layer");
                previous = texture;
            }
            return view;
        };
        for (std::size_t i = 0; i < bindings.size(); ++i)
        {
            const auto& binding = bindings[i];
            const auto& layout = desc.layout[i];
            if (layout.type != BindingType::Sampler && binding.sampling != Sampling{})
                return Invalid("Sampling options require a sampler");
            if (!binding.mipChains.empty())
            {
                if (layout.type != BindingType::SampledTexture || layout.count < 2 ||
                    binding.mipChains.size() != layout.count || binding.resource.device ||
                    !binding.textures.empty() || !binding.mipChain.empty())
                    return Invalid("Expected an array of complete texture mip chains");
                record.mipCounts.reserve(total);
                const auto views = record.textureDescriptors.size(), counts = record.mipCounts.size();
                for (auto levels : binding.mipChains)
                {
                    auto view = chain(levels);
                    if (!view) return std::unexpected(view.error());
                    record.textureDescriptors.push_back(*view);
                    record.mipCounts.push_back(static_cast<std::uint32_t>(levels.size()));
                }
                record.bindings.push_back({layout, nullptr, Filter::Nearest,
                    std::span(record.textureDescriptors).subspan(views, layout.count), 1, {},
                    std::span(record.mipCounts).subspan(counts, layout.count)});
                continue;
            }
            if (!binding.mipChain.empty())
            {
                if (layout.type != BindingType::SampledTexture || layout.count != 1 ||
                    binding.resource.device || !binding.textures.empty())
                    return Invalid("A mip chain requires one sampled texture slot");
                auto view = chain(binding.mipChain);
                if (!view) return std::unexpected(view.error());
                record.bindings.push_back({layout, *view, Filter::Nearest, {},
                                           static_cast<std::uint32_t>(binding.mipChain.size())});
                continue;
            }
            if (layout.count > 1)
            {
                if (binding.resource.device || binding.textures.size() != layout.count)
                    return Invalid("Expected a complete sampled texture table");
                const auto offset = record.textureDescriptors.size();
                for (auto texture : binding.textures)
                {
                    auto t = record.Get(texture, Kind::Texture, textureRead);
                    if (!t) return std::unexpected(t.error());
                    record.textureDescriptors.push_back((*t)->native.get());
                }
                record.bindings.push_back({layout, nullptr, Filter::Nearest,
                    std::span(record.textureDescriptors).subspan(offset, layout.count)});
                continue;
            }
            if (!binding.textures.empty()) return Invalid("Unexpected texture array");
            NativeResource* native = nullptr;
            if (layout.type == BindingType::Sampler)
            {
                const auto& s = binding.sampling;
                if (binding.resource.device || binding.filter < Filter::Nearest || binding.filter > Filter::Linear ||
                    !std::isfinite(s.minLod) || !std::isfinite(s.maxLod) || s.minLod < 0 || s.minLod > s.maxLod ||
                    s.maxLod > 32 || !s.maxAnisotropy || (s.maxAnisotropy > 1 && binding.filter != Filter::Linear))
                    return Invalid("Invalid sampler filter, LOD range or anisotropy");
                if (s.maxAnisotropy > record.context->backend->Info().maxAnisotropy)
                    return Invalid("Sampler exceeds maxAnisotropy", ErrorCode::Unsupported);
            }
            else if (layout.type == BindingType::AccelerationStructure)
            {
                auto resource = record.Get(binding.resource, Kind::AccelerationStructure, Access::ComputeRead);
                if (!resource) return std::unexpected(resource.error());
                native = (*resource)->native.get();
            }
            else
            {
                const bool store = layout.type == BindingType::StorageTexture;
                const bool texture = layout.type == BindingType::SampledTexture || store;
                const auto access = store ? Access::ComputeWrite : texture ? textureRead :
                    !desc.compute ? Access::VertexRead :
                    layout.type == BindingType::WriteBuffer ? Access::ComputeWrite : Access::ComputeRead;
                auto resource = record.Get(binding.resource, texture ? Kind::Texture : Kind::Buffer, access);
                if (!resource) return std::unexpected(resource.error());
                if (store && (*resource)->texture.format != layout.storageFormat)
                    return Invalid("Storage texture format does not match the shader");
                if (!texture && (*resource)->buffer.size % layout.stride)
                    return Invalid("Buffer size must be divisible by the binding stride");
                native = (*resource)->native.get();
            }
            record.bindings.push_back({layout, native, binding.filter, {}, 1, binding.sampling});
        }
        auto result = record.context->Invoke([&] { return record.payload.encoder->Bind(*desc.native, record.bindings); });
        record.pipeline = result ? *p : nullptr;
        return result;
    }

    auto CommandRecorder::Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void>
    {
        if (!m_recording || !m_recording->pipeline || !m_recording->pipeline->compute)
            return State("Dispatch requires a compute pipeline");
        if (!x || !y || !z || x > 65535 || y > 65535 || z > 65535) return Invalid("Invalid dispatch dimensions");
        return m_recording->context->Invoke([&] { return m_recording->payload.encoder->Dispatch(x, y, z); });
    }

    auto CommandRecorder::DispatchIndirect(Buffer args, std::uint64_t byteOffset) -> Result<void>
    {
        if (!m_recording || !m_recording->pipeline || !m_recording->pipeline->compute)
            return State("Indirect dispatch requires a compute pipeline");
        if (byteOffset % 4) return Invalid("Dispatch offset requires four-byte alignment");
        auto source = m_recording->Get(args, Kind::Buffer, Access::IndirectRead);
        if (!source) return std::unexpected(source.error());
        if (!Fits((*source)->buffer.size, byteOffset, sizeof(DispatchArguments)))
            return Invalid("Dispatch arguments exceed the buffer");
        return m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->DispatchIndirect(*(*source)->native, byteOffset);
        });
    }

    auto CommandRecorder::BeginRendering(Texture target, const Rendering& rendering, Texture depth) -> Result<void>
    {
        const ColorAttachment color{target, rendering.clearColor, rendering.preserve};
        return BeginAttachments({&color, target == Texture{} ? 0u : 1u},
                                {depth, rendering.clearDepth, rendering.preserve});
    }

    auto CommandRecorder::BeginAttachments(std::span<const ColorAttachment> colors, DepthAttachment depth) -> Result<void>
    {
        if (!m_recording || m_recording->target) return State("Invalid rendering scope");
        if (colors.size() > MaxColorAttachments ||
            colors.size() > m_recording->context->backend->Info().maxColorAttachments)
            return Invalid("Color attachment limit exceeded", ErrorCode::Unsupported);
        Resource* extent = nullptr;
        const auto compatible = [&](Resource* resource) {
            if (!extent) extent = resource;
            return resource->texture.width == extent->texture.width && resource->texture.height == extent->texture.height;
        };
        Attachments signature{};
        std::array<NativeColor, MaxColorAttachments> views{};
        for (const auto& color : colors)
        {
            auto t = m_recording->Get(color.target, Kind::Texture, Access::ColorAttachment);
            if (!t) return std::unexpected(t.error());
            if (!compatible(*t)) return Invalid("Color target dimensions differ");
            if (std::ranges::count(colors, color.target, &ColorAttachment::target) != 1)
                return Invalid("A color attachment cannot be bound twice");
            if ((*t)->owner && color.discard) return Invalid("Cannot discard an acquired presentation image");
            views[signature.count] = {(*t)->native.get(), color.clearColor, color.preserve, color.discard};
            signature.formats[signature.count++] = (*t)->texture.format;
        }
        NativeDepth z{};
        if (depth.readOnly && (!depth.preserve || depth.discard || depth.target == Texture{}))
            return Invalid("Read-only depth must be loaded and stored");
        if (depth.target != Texture{})
        {
            signature.depth = depth.readOnly ? Access::DepthRead : Access::DepthWrite;
            auto d = m_recording->Get(depth.target, Kind::Texture, signature.depth);
            if (!d) return std::unexpected(d.error());
            if (!compatible(*d) || !(depth.clearDepth >= 0.f && depth.clearDepth <= 1.f))
                return Invalid("Invalid depth extent or clear value");
            z = {(*d)->native.get(), depth.clearDepth, depth.preserve, depth.discard, depth.readOnly};
        }
        if (!extent) return Invalid("Rendering requires at least one attachment");
        auto result = m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->BeginRendering(std::span(views).first(colors.size()), z);
        });
        if (result)
        {
            m_recording->target = extent;
            m_recording->attachments = signature;
            m_recording->pipeline = nullptr;
            m_recording->indices = nullptr;
        }
        return result;
    }

    auto CommandRecorder::Scissor(Rect rect) -> Result<void>
    {
        if (!m_recording || !m_recording->target) return State("Scissor requires a rendering scope");
        const auto& t = m_recording->target->texture;
        if (!Fits(t.width, rect.x, rect.width) || !Fits(t.height, rect.y, rect.height))
            return Invalid("Scissor outside target");
        return m_recording->context->Invoke([&] { return m_recording->payload.encoder->Scissor(rect); });
    }

    auto CommandRecorder::SetIndexBuffer(Buffer buffer) -> Result<void>
    {
        if (!m_recording || !m_recording->target) return State("Index binding requires a rendering scope");
        auto b = m_recording->Get(buffer, Kind::Buffer, Access::IndexRead);
        if (!b) return std::unexpected(b.error());
        if ((*b)->buffer.size % 4) return Invalid("Index buffers require 32-bit elements");
        auto result = m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->SetIndexBuffer(*(*b)->native);
        });
        if (result) m_recording->indices = *b;
        return result;
    }

    auto CommandRecorder::DrawIndexed(const DrawIndexedArguments& args) -> Result<void>
    {
        if (!m_recording || !m_recording->target || !m_recording->pipeline || m_recording->pipeline->mesh || !m_recording->indices)
            return State("Draw requires graphics pipeline and index buffer");
        if (!Fits(m_recording->indices->buffer.size / 4, args.firstIndex, args.indexCount) || !args.instanceCount)
            return Invalid("Draw outside index buffer or no instances");
        return m_recording->context->Invoke([&] { return m_recording->payload.encoder->DrawIndexed(args); });
    }

    auto CommandRecorder::DrawIndexedIndirectCount(Buffer args, Buffer count, std::uint32_t maxDraws) -> Result<void>
    {
        if (!m_recording || !m_recording->target || !m_recording->pipeline || m_recording->pipeline->mesh || !m_recording->indices)
            return State("Indirect draw requires graphics pipeline and index buffer");
        auto a = m_recording->Get(args, Kind::Buffer, Access::IndirectRead);
        if (!a) return std::unexpected(a.error());
        auto c = m_recording->Get(count, Kind::Buffer, Access::IndirectRead);
        if (!c) return std::unexpected(c.error());
        if (!maxDraws || maxDraws > m_recording->context->backend->Info().maxDrawCount ||
            (*a)->buffer.size / sizeof(DrawIndexedArguments) < maxDraws || (*c)->buffer.size < 4)
            return Invalid("Invalid indirect draw capacity");
        return m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->DrawIndexedIndirectCount(*(*a)->native, *(*c)->native, maxDraws);
        });
    }

    auto CommandRecorder::DispatchMesh(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void>
    {
        if (!m_recording || !m_recording->target || !m_recording->pipeline || !m_recording->pipeline->mesh)
            return State("DispatchMesh requires a bound mesh pipeline in a rendering scope");
        const auto& info = m_recording->context->backend->Info();
        const auto& limits = m_recording->pipeline->task ? info.taskLimits : info.meshLimits;
        if (!x || !y || !z || x > limits.maxGroups[0] || y > limits.maxGroups[1] ||
            z > limits.maxGroups[2] || std::uint64_t{x} * y > limits.maxTotalGroups / z)
            return Invalid("Mesh dispatch exceeds group limits or has an empty dimension");
        return m_recording->context->Invoke([&] { return m_recording->payload.encoder->DispatchMesh({x, y, z}); });
    }

    auto CommandRecorder::DispatchMeshIndirectCount(Buffer args, Buffer count, std::uint32_t maxDraws) -> Result<void>
    {
        if (!m_recording || !m_recording->target || !m_recording->pipeline || !m_recording->pipeline->mesh)
            return State("Indirect mesh dispatch requires a bound mesh pipeline in a rendering scope");
        auto a = m_recording->Get(args, Kind::Buffer, Access::IndirectRead);
        if (!a) return std::unexpected(a.error());
        auto c = m_recording->Get(count, Kind::Buffer, Access::IndirectRead);
        if (!c) return std::unexpected(c.error());
        if (!maxDraws || maxDraws > m_recording->context->backend->Info().maxDrawCount ||
            (*a)->buffer.size / sizeof(DispatchMeshArguments) < maxDraws || (*c)->buffer.size < 4)
            return Invalid("Invalid indirect mesh dispatch capacity");
        return m_recording->context->Invoke([&] {
            return m_recording->payload.encoder->DispatchMeshIndirectCount(*(*a)->native, *(*c)->native, maxDraws);
        });
    }

    auto CommandRecorder::EndRendering() -> Result<void>
    {
        if (!m_recording || !m_recording->target) return State("No rendering scope to end");
        auto result = m_recording->context->Invoke([&] { return m_recording->payload.encoder->EndRendering(); });
        if (result)
        {
            m_recording->target = nullptr;
            m_recording->pipeline = nullptr;
            m_recording->indices = nullptr;
        }
        return result;
    }

    auto CommandRecorder::Close() -> Result<CommandList>
    {
        if (!m_recording || m_recording->target) return State("Invalid close or unclosed rendering scope");
        auto result = m_recording->context->Invoke([&] { return m_recording->payload.encoder->Close(); });
        if (!result) return std::unexpected(result.error());
        return CommandList{std::move(m_recording)};
    }
}
