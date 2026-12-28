#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <algorithm>
#include <atomic>
#include <iomanip>
#include <queue>
#include <sstream>

namespace NGIN::RenderGraph
{
    using namespace Graphics;

    struct Detail::Layout
    {
        struct Slot
        {
            std::size_t index;
            bool buffer;
        };
        std::unordered_map<ResourceHandle, Slot, HandleHash> slots;
        std::vector<TextureDesc> textures;
        std::vector<BufferDesc> buffers;
    };

    namespace
    {
        auto Invalid(std::string message)
        {
            return std::unexpected(Error{ErrorCode::InvalidArgument, std::move(message)});
        }

        auto NextHandle() -> ResourceHandle
        {
            static std::atomic<std::uint64_t> s_next{1};
            const auto id = s_next.fetch_add(1, std::memory_order_relaxed);
            return {0, static_cast<std::uint32_t>(id), static_cast<std::uint32_t>((id >> 32) + 1)};
        }

        auto Compatible(const TextureDesc& a, const TextureDesc& b) -> bool
        {
            return a.width == b.width && a.height == b.height && a.format == b.format && a.storage == b.storage;
        }

        auto Compatible(const BufferDesc& a, const BufferDesc& b) -> bool
        {
            // Whole-buffer shader views derive element counts from the physical size.
            return a.size == b.size && a.memory == b.memory;
        }

        auto Writes(Access a) -> bool
        {
            return a == Access::ComputeWrite || a == Access::CopyDest || a == Access::ColorAttachment ||
                   a == Access::DepthWrite;
        }

        auto Copy(Access a) -> bool
        {
            return a == Access::CopySource || a == Access::CopyDest;
        }

        auto BufferAccess(Access a) -> bool
        {
            return Copy(a) || a == Access::ComputeRead || a == Access::ComputeWrite || a == Access::VertexRead ||
                   a == Access::IndexRead || a == Access::IndirectRead || a == Access::HostRead;
        }

        auto TextureAccess(const TextureDesc& desc, Access a) -> bool
        {
            if (a == Access::FragmentRead || a == Access::ComputeRead) return true;
            if (desc.format == Format::D32Float) return a == Access::DepthWrite || a == Access::DepthRead;
            if (a == Access::ComputeWrite) return desc.storage;
            return Copy(a) || (a == Access::ColorAttachment && IsColorFormat(desc.format));
        }

        // Split only at declared byte boundaries. Memory cost depends on the
        // number of ranges in the graph, never on a buffer's physical size.
        struct Partition
        {
            std::vector<std::uint64_t> cuts;
            std::size_t base{};

            auto Build(std::size_t start, std::uint64_t capacity) -> std::size_t
            {
                base = start;
                if (cuts.empty()) return start + 1;
                cuts.push_back(0);
                cuts.push_back(capacity);
                std::ranges::sort(cuts);
                cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
                return start + cuts.size() - 1;
            }

            struct Segment
            {
                std::optional<std::size_t> producer, previous;
            };

            auto Select(std::span<Segment> all, std::optional<BufferRange> range = {}) const -> std::span<Segment>
            {
                if (cuts.empty()) return all.subspan(base, 1);
                if (!range) return all.subspan(base, cuts.size() - 1);
                const auto first = std::ranges::lower_bound(cuts, range->offset);
                const auto end = std::lower_bound(first, cuts.end(), range->offset + range->size);
                return all.subspan(base + std::size_t(first - cuts.begin()), std::size_t(end - first));
            }
        };

        void AddUnique(std::vector<std::size_t>& list, std::size_t value)
        {
            if (std::ranges::find(list, value) == list.end()) list.push_back(value);
        }

        void AddDependency(std::vector<Dependency>& list, std::size_t pass, Access scope)
        {
            auto edge = std::ranges::find(list, pass, &Dependency::pass);
            if (edge == list.end()) list.push_back({pass, scope});
            else if (edge->consumer != scope) edge->consumer = Access::Undefined;
        }
    }

    auto Graph::Import(ResourceHandle handle, Access initial, std::optional<QueuePoint> ready) -> Result<void>
    {
        if (!handle.device || !handle.generation || m_indices.contains(handle))
            return Invalid("Null or duplicate resource import");
        if ((m_device && handle.device != m_device) || (ready && ready->device != handle.device))
            return Invalid("Mixed devices in graph");
        if (initial < Access::Undefined || initial > Access::DepthWrite ||
            (ready && (!ready->value || ready->queue >= 3))) return Invalid("Invalid import state or queue point");
        m_device = handle.device;
        m_indices.emplace(handle, m_inputs.size());
        m_inputs.push_back({handle, initial, {}, {}, {}});
        if (ready) m_inputs.back().ready.push_back(*ready);
        return {};
    }

    auto Graph::ImportBuffer(Buffer buffer, std::uint64_t bytes, Access initial, std::optional<QueuePoint> ready)
        -> Result<void>
    {
        if (!bytes || (initial != Access::Undefined && !BufferAccess(initial))) return Invalid("Invalid buffer import");
        if (auto result = Import(buffer, initial, ready); !result) return result;
        m_inputs.back().capacity = bytes;
        return {};
    }

    auto Graph::ImportHistory(const History& history) -> Result<void>
    {
        if (history.access == Access::Undefined || history.ready.empty()) return Invalid("Missing history state");
        std::array<bool, 3> seen{};
        for (const auto& point : history.ready)
        {
            if (point.device != history.handle.device || point.queue >= seen.size() || !point.value || seen[point.queue])
                return Invalid("Invalid history point");
            seen[point.queue] = true;
        }
        if (auto result = Import(history.handle, history.access); !result) return result;
        auto& input = m_inputs.back();
        input.capacity = history.capacity;
        input.ready = history.ready;
        return {};
    }

    auto Graph::CreateTexture(TextureDesc desc) -> Result<Texture>
    {
        if (!desc.width || !desc.height || (!IsColorFormat(desc.format) && desc.format != Format::D32Float &&
            !IsCompressed(desc.format)) || (desc.storage && !IsStorageFormat(desc.format)) ||
            (IsCompressed(desc.format) && (desc.width % 4 || desc.height % 4)))
            return Invalid("Invalid transient texture descriptor");
        Texture texture{NextHandle()};
        m_indices.emplace(texture, m_inputs.size());
        m_inputs.push_back({texture, Access::Undefined, {}, std::move(desc), {}});
        return texture;
    }

    auto Graph::CreateBuffer(BufferDesc desc) -> Result<Buffer>
    {
        if (!desc.size || desc.memory != Memory::Device) return Invalid("Invalid transient device buffer descriptor");
        Buffer buffer{NextHandle()};
        m_indices.emplace(buffer, m_inputs.size());
        const auto capacity = desc.size;
        m_inputs.push_back({buffer, Access::Undefined, {}, {}, std::move(desc), capacity});
        return buffer;
    }

    auto Graph::DescribeBuffer(Buffer buffer) const -> std::optional<BufferDesc>
    {
        const auto it = m_indices.find(buffer);
        if (it == m_indices.end()) return {};
        return m_inputs[it->second].buffer;
    }

    auto Graph::Describe(Texture texture) const -> std::optional<TextureDesc>
    {
        const auto it = m_indices.find(texture);
        if (it == m_indices.end()) return {};
        return m_inputs[it->second].texture;
    }

    auto Graph::Add(Pass pass) -> std::size_t
    {
        m_passes.push_back(std::move(pass));
        return m_passes.size() - 1;
    }

    auto Graph::Compile(std::span<const ResourceHandle> outputs, bool reuseTransients) const -> Result<Plan>
    {
        const auto count = m_passes.size();
        std::vector<std::vector<std::size_t>> needs(count);
        std::vector<std::size_t> roots;
        const auto index = [&](ResourceHandle handle) {
            const auto it = m_indices.find(handle);
            return it == m_indices.end() ? m_inputs.size() : it->second;
        };

        std::vector<Partition> partitions(m_inputs.size());
        for (const auto& pass : m_passes)
            for (const auto& use : pass.uses)
            {
                if (!use.range) continue;
                const auto r = index(use.handle);
                if (r == m_inputs.size() || !m_inputs[r].capacity || !Copy(use.access))
                    return Invalid(pass.name + ": ranges require a sized buffer and copy access");
                const auto [offset, size] = *use.range;
                const auto capacity = m_inputs[r].capacity;
                if (!size || offset >= capacity || size > capacity - offset)
                    return Invalid(pass.name + ": buffer range exceeds capacity or is empty");
                partitions[r].cuts.push_back(offset);
                partitions[r].cuts.push_back(offset + size);
            }
        std::size_t segments = 0;
        for (std::size_t i = 0; i < m_inputs.size(); ++i)
            segments = partitions[i].Build(segments, m_inputs[i].capacity);
        std::vector<Partition::Segment> versions(segments);
        std::vector<std::size_t> seen(m_inputs.size(), count);
        // Data edges determine liveness. Ordering an overwrite after a dead writer
        // must not by itself pull that writer into the frame.
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& pass = m_passes[i];
            if (pass.queue < Queue::Graphics || pass.queue > Queue::Transfer) return Invalid("Unknown queue role");
            if (pass.name.empty() || !pass.record) return Invalid("Pass requires a name and recording callback");
            if (pass.sideEffect) roots.push_back(i);
            for (auto dependency : pass.after)
            {
                if (dependency >= count) return Invalid(pass.name + ": invalid dependency");
                AddUnique(needs[i], dependency);
            }
            for (const auto& use : pass.uses)
            {
                const auto r = index(use.handle);
                if (r == m_inputs.size() || use.access <= Access::Undefined ||
                    use.access > Access::DepthWrite || seen[r] == i)
                    return Invalid(pass.name + ": unknown, undefined or duplicate resource use");
                seen[r] = i;
                const auto& input = m_inputs[r];
                if (input.capacity && (!BufferAccess(use.access) || (input.buffer && use.access == Access::HostRead)))
                    return Invalid(pass.name + ": invalid buffer access");
                if (input.texture && !TextureAccess(*input.texture, use.access))
                    return Invalid(pass.name + ": invalid transient texture access");
                for (auto& segment : partitions[r].Select(versions, use.range))
                {
                    if (!Writes(use.access) || use.preserve)
                    {
                        if (segment.producer) AddUnique(needs[i], *segment.producer);
                        else if (m_inputs[r].initial == Access::Undefined)
                            return Invalid(pass.name + ": read before first write");
                    }
                    if (Writes(use.access)) segment.producer = i;
                }
            }
        }
        for (auto output : outputs)
        {
            const auto r = index(output);
            if (!output.device) return Invalid("Cannot export a transient resource");
            if (r == m_inputs.size()) return Invalid("Unknown export");
            const auto prior = roots.size();
            for (const auto& segment : partitions[r].Select(versions))
            {
                if (segment.producer) roots.push_back(*segment.producer);
                else if (m_inputs[r].initial == Access::Undefined)
                    return Invalid("Export has an uninitialized region");
            }
            if (roots.size() == prior) return Invalid("Export has no producer");
        }
        std::vector<bool> live(count);
        while (!roots.empty())
        {
            const auto id = roots.back();
            roots.pop_back();
            if (live[id]) continue;
            live[id] = true;
            roots.insert(roots.end(), needs[id].begin(), needs[id].end());
        }

        // Add ordering edges only after culling. An earlier writer can be
        // completely dead even when it overlaps a surviving write.
        std::vector<std::vector<Dependency>> hazards(count);
        struct Tracking
        {
            Access access;
            std::optional<std::size_t> writer;
            std::size_t last{};
            bool ranged{};
        };
        std::vector<Tracking> tracking(m_inputs.size());
        for (std::size_t r = 0; r < m_inputs.size(); ++r) tracking[r].access = m_inputs[r].initial;
        std::vector<std::vector<std::size_t>> consumers(count);
        std::vector<std::size_t> indegree(count);
        std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!live[i]) continue;
            for (const auto& use : m_passes[i].uses)
            {
                const auto r = index(use.handle);
                auto& state = tracking[r];
                const auto wait = [&](std::size_t previous) {
                    AddUnique(needs[i], previous);
                    AddDependency(hazards[i], previous, use.access);
                };
                // Crossing from shader or host access into the copy domain
                // establishes one whole-buffer synchronization point.
                const bool split = use.range && (state.access == Access::Undefined || Copy(state.access));
                for (auto& segment : partitions[r].Select(versions, split ? use.range : std::nullopt))
                {
                    if (segment.previous) wait(*segment.previous);
                    segment.previous = i;
                }
                // D3D12 permits only one writer, even in disjoint ranges.
                // Keep the last writer point if a reader consumed all of its bytes.
                if (use.access == Access::CopyDest && state.writer) wait(*state.writer);
                if (!split) state.writer.reset();
                else if (Writes(use.access)) state.writer = i;
                state.access = use.access;
            }
            indegree[i] = needs[i].size();
            for (auto d : needs[i]) consumers[d].push_back(i);
            if (!indegree[i]) ready.push(i);
        }

        auto layout = std::make_shared<Detail::Layout>();
        Plan plan(layout);
        auto states = m_inputs;
        std::vector<std::size_t> positions(count);
        while (!ready.empty())
        {
            const auto i = ready.top();
            ready.pop();
            positions[i] = plan.m_passes.size();
            const auto& source = m_passes[i];
            ScheduledPass pass{source.name, source.queue, {}, {}, {}, {}, source.record, {}};
            for (auto d : source.after) AddDependency(pass.dependencies, positions[d], Access::Undefined);
            for (auto edge : hazards[i]) AddDependency(pass.dependencies, positions[edge.pass], edge.consumer);
            for (const auto& use : source.uses)
            {
                const auto r = index(use.handle);
                pass.resources.push_back({use.handle, use.access});
                auto& state = states[r];
                auto& history = tracking[r];
                history.last = positions[i];
                const bool rejoin = state.capacity && !state.ready.empty();
                for (auto point : state.ready) pass.externalWaits.push_back({point, use.access});
                if (!use.range) state.ready.clear();
                if (use.range) pass.regions.push_back({Buffer{use.handle}, *use.range, state.capacity});
                if (state.initial != use.access || Writes(use.access) || use.range || history.ranged || rejoin)
                    pass.barriers.push_back({use.handle, state.initial, use.access});
                history.ranged = use.range.has_value();
                state.initial = use.access;
            }
            plan.m_passes.push_back(std::move(pass));
            for (auto next : consumers[i])
                if (!--indegree[next]) ready.push(next);
        }
        if (std::ranges::any_of(indegree, [](auto n) { return n != 0; }))
            return Invalid("Render graph dependency cycle");
        for (const auto& output : outputs)
        {
            const auto& state = states[index(output)];
            // A partial update may leave bytes owned by an older frame.
            plan.m_exports.push_back({output, state.initial, state.capacity, state.ready});
        }
        // Track the latest pass on each logical queue proven to precede a pass.
        // Submission order suffices on one queue. Across queues only wait edges count.
        // Two adjacent entries in a topological sort can still run concurrently.
        using Clock = std::array<std::size_t, 3>;
        std::array<Clock, 3> queues{};
        std::vector<Clock> clocks;
        struct Physical
        {
            std::size_t lastUse;
            Access lastAccess;
            bool exclusive;
        };
        std::vector<Physical> textures, buffers;
        for (std::size_t i = 0; i < plan.m_passes.size(); ++i)
        {
            auto& pass = plan.m_passes[i];
            const auto queue = static_cast<std::size_t>(pass.queue);
            auto& clock = queues[queue];
            for (const auto& edge : pass.dependencies)
                for (std::size_t j = 0; j < clock.size(); ++j)
                    clock[j] = std::max(clock[j], clocks[edge.pass][j]);

            for (auto& barrier : pass.barriers)
            {
                if (barrier.handle.device) continue;
                const auto r = index(barrier.handle);
                const auto& input = m_inputs[r];
                const auto assign = [&](const auto& desc, auto handle, auto& allocations,
                                        std::vector<Physical>& slots, auto& lifetimes) {
                    const auto [entry, first] = layout->slots.try_emplace(barrier.handle,
                        Detail::Layout::Slot{slots.size(), input.buffer.has_value()});
                    auto& slot = entry->second.index;
                    // A split buffer can have several independent first and
                    // last users. Keep it dedicated instead of adding waits.
                    const bool exclusive = !partitions[r].cuts.empty();
                    if (first && reuseTransients && !exclusive)
                    {
                        for (std::size_t k = 0; k < slots.size(); ++k)
                        {
                            const auto prev = slots[k].lastUse;
                            const auto prevQueue = static_cast<std::size_t>(plan.m_passes[prev].queue);
                            if (slots[k].exclusive || clock[prevQueue] < prev + 1 || !Compatible(allocations[k], desc))
                                continue;

                            // Reuse keeps the native state. A direct edge also satisfies
                            // the device's last-use validation across logical queues.
                            slot = k;
                            barrier.before = slots[k].lastAccess;
                            AddDependency(pass.dependencies, prev, barrier.after);
                            break;
                        }
                    }
                    if (slot == slots.size())
                    {
                        allocations.push_back(desc);
                        slots.emplace_back();
                    }
                    // Reserve the entire lifetime, including later reads without barriers.
                    slots[slot] = {tracking[r].last, barrier.after, exclusive};
                    if (first) lifetimes.push_back({handle, desc, slot, i, slots[slot].lastUse});
                };
                if (input.buffer)
                    assign(*input.buffer, Buffer{barrier.handle}, layout->buffers, buffers, plan.m_buffers);
                else
                    assign(*input.texture, Texture{barrier.handle}, layout->textures, textures, plan.m_textures);
            }
            clock[queue] = i + 1;
            clocks.push_back(clock);
        }
        return plan;
    }

    Resources::Resources(Device& device, std::shared_ptr<const Detail::Layout> layout)
        : m_device(device), m_layout(std::move(layout)) {}

    Resources::~Resources()
    {
        for (auto texture : m_textures) static_cast<void>(m_device.Destroy(texture));
        for (auto buffer : m_buffers) static_cast<void>(m_device.Destroy(buffer));
    }

    auto Resources::Resolve(ResourceHandle handle) const -> ResourceHandle
    {
        if (handle.device) return handle;
        const auto slot = m_layout->slots.at(handle);
        if (slot.buffer) return m_buffers[slot.index];
        return m_textures[slot.index];
    }

    auto Resources::operator[](Texture texture) const -> Texture
    {
        if (texture.device) return texture;
        const auto it = m_layout->slots.find(texture);
        return it == m_layout->slots.end() || it->second.buffer ? Texture{} : m_textures[it->second.index];
    }

    auto Resources::operator[](Buffer buffer) const -> Buffer
    {
        if (buffer.device) return buffer;
        const auto it = m_layout->slots.find(buffer);
        return it == m_layout->slots.end() || !it->second.buffer ? Buffer{} : m_buffers[it->second.index];
    }

    auto Plan::PhysicalBufferCount() const -> std::size_t
    {
        return m_layout->buffers.size();
    }

    auto Plan::PhysicalTextureCount() const -> std::size_t
    {
        return m_layout->textures.size();
    }

    auto Plan::Allocate(Device& device) const -> Result<std::unique_ptr<Resources>>
    {
        auto resources = std::unique_ptr<Resources>(new Resources(device, m_layout));
        resources->m_textures.reserve(m_layout->textures.size());
        for (const auto& desc : m_layout->textures)
        {
            auto texture = device.CreateTexture(desc);
            if (!texture) return std::unexpected(texture.error());
            resources->m_textures.push_back(*texture);
        }
        resources->m_buffers.reserve(m_layout->buffers.size());
        for (const auto& desc : m_layout->buffers)
        {
            auto buffer = device.CreateBuffer(desc);
            if (!buffer) return std::unexpected(buffer.error());
            resources->m_buffers.push_back(*buffer);
        }
        return resources;
    }

    auto Plan::Record(Device& device, std::size_t pass, const Resources& resources) const -> Result<CommandList>
    {
        if (pass >= m_passes.size()) return Invalid("Invalid pass index");
        if (resources.m_layout != m_layout || &resources.m_device != &device)
            return Invalid("Frame allocations belong to another plan or device");
        const auto& step = m_passes[pass];
        auto recorder = device.Record(step.queue, step.name);
        if (!recorder) return std::unexpected(recorder.error());
        for (const auto& barrier : step.barriers)
        {
            const auto handle = resources.Resolve(barrier.handle);
            if (auto result = recorder->Barrier(handle, barrier.before, barrier.after); !result)
                return std::unexpected(result.error());
        }
        auto declarations = step.resources;
        for (auto& use : declarations)
            use.handle = resources.Resolve(use.handle);
        auto regions = step.regions;
        for (auto& region : regions) region.buffer = resources[region.buffer];
        if (auto result = recorder->RestrictTo(declarations, regions); !result) return std::unexpected(result.error());
        if (auto result = step.record(*recorder, resources); !result) return std::unexpected(result.error());
        return recorder->Close();
    }

    auto Plan::Submit(Device& device, std::span<CommandList> lists) const -> Result<std::vector<QueuePoint>>
    {
        if (lists.size() != m_passes.size()) return Invalid("Missing pass recordings");
        std::vector<QueuePoint> points;
        points.reserve(lists.size());
        for (std::size_t i = 0; i < lists.size(); ++i)
        {
            const auto& pass = m_passes[i];
            auto waits = pass.externalWaits;
            for (auto edge : pass.dependencies)
                waits.push_back({points[edge.pass], edge.consumer});
            auto point = device.Submit(std::move(lists[i]), waits);
            if (!point) return std::unexpected(point.error());
            points.push_back(*point);
        }
        return points;
    }

    auto Plan::Execute(Device& device) const -> Result<std::vector<QueuePoint>>
    {
        auto resources = Allocate(device);
        if (!resources) return std::unexpected(resources.error());
        std::vector<CommandList> lists;
        lists.reserve(m_passes.size());
        for (std::size_t i = 0; i < m_passes.size(); ++i)
        {
            auto list = Record(device, i, **resources);
            if (!list) return std::unexpected(list.error());
            lists.push_back(std::move(*list));
        }
        return Submit(device, lists);
    }

    auto Plan::CaptureHistory(ResourceHandle handle, std::span<const QueuePoint> points) const -> Result<History>
    {
        if (points.size() != m_passes.size()) return Invalid("Expected one submission point per pass");
        const auto output = std::ranges::find(m_exports, handle, &History::handle);
        if (output == m_exports.end()) return Invalid("History requires an explicit graph export");
        auto history = *output;
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            const auto point = points[i];
            if (point.device != handle.device || point.queue >= 3 || !point.value)
                return Invalid("Invalid frame submission point");
            const auto& resources = m_passes[i].resources;
            if (std::ranges::find(resources, handle, &ResourceAccess::handle) == resources.end()) continue;
            const auto prior = std::ranges::find(history.ready, point.queue, &QueuePoint::queue);
            if (prior == history.ready.end()) history.ready.push_back(point);
            else if (point.value > prior->value) *prior = point;
            else return Invalid("Non-monotonic frame submission points");
        }
        return history;
    }

    auto Plan::PassTimings(std::span<const QueuePoint> points, std::span<const GpuTiming> samples) const
        -> Result<std::vector<std::optional<double>>>
    {
        if (points.size() != m_passes.size()) return Invalid("Expected one submission point per pass");
        std::vector<std::optional<double>> durations(points.size());
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            const auto sample = std::ranges::find(samples, points[i], &GpuTiming::point);
            if (sample == samples.end()) continue;
            if (sample->label != m_passes[i].name) return Invalid("Timing label disagrees with submitted pass");
            durations[i] = sample->nanoseconds;
        }
        return durations;
    }

    auto Plan::Inspect(std::span<const QueuePoint> points, std::span<const GpuTiming> samples) const
        -> Result<FrameReport>
    {
        FrameReport report;
        if (points.empty() && samples.empty()) report.passNanoseconds.resize(m_passes.size());
        else
        {
            auto timings = PassTimings(points, samples);
            if (!timings) return std::unexpected(timings.error());
            report.passNanoseconds = std::move(*timings);
        }

        constexpr std::array queues{"graphics", "compute", "transfer"};
        std::ostringstream out;
        for (std::size_t i = 0; i < m_passes.size(); ++i)
        {
            const auto& pass = m_passes[i];
            out << '[' << i << "] " << queues.at(static_cast<unsigned>(pass.queue)) << ' ' << std::quoted(pass.name);
            if (const auto ns = report.passNanoseconds[i]) out << " GPU " << *ns / 1000. << " us";
            if (!pass.dependencies.empty())
            {
                out << " after";
                for (const auto& edge : pass.dependencies) out << ' ' << edge.pass;
            }
            for (const auto& wait : pass.externalWaits)
                out << " wait q" << wait.point.queue << '@' << wait.point.value;
            out << " barriers " << pass.barriers.size() << '\n';
        }

        std::vector<bool> textures(PhysicalTextureCount()), buffers(PhysicalBufferCount());
        const auto append = [&](const auto& span, char kind, std::uint64_t bytes,
                                std::vector<bool>& seen, std::uint64_t& physical) {
            if (bytes > UINT64_MAX - report.logicalBytes) return false;
            report.logicalBytes += bytes;
            if (!seen[span.slot]) physical += bytes;
            seen[span.slot] = true;
            out << kind << span.slot << ' ' << std::quoted(span.desc.label) << " passes [" << span.firstPass
                << ',' << span.lastPass << "] " << bytes << " bytes\n";
            return true;
        };
        for (const auto& span : m_textures)
        {
            const auto& desc = span.desc;
            const auto block = BlockExtent(desc.format);
            const auto blocks = std::uint64_t(desc.width / block) * (desc.height / block);
            const auto size = BytesPerBlock(desc.format);
            if (blocks > UINT64_MAX / size || !append(span, 'T', blocks * size, textures, report.textureBytes))
                return Invalid("Transient texture payload overflow");
        }
        for (const auto& span : m_buffers)
            if (!append(span, 'B', span.desc.size, buffers, report.bufferBytes))
                return Invalid("Transient buffer payload overflow");
        out << "Transient peak " << report.textureBytes + report.bufferBytes << " bytes ("
            << report.textureBytes << " textures, " << report.bufferBytes << " buffers), "
            << report.logicalBytes << " before reuse\n";
        report.text = std::move(out).str();
        return report;
    }
}
