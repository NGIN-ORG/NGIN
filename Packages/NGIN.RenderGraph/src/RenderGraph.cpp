#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <algorithm>
#include <atomic>
#include <queue>

namespace NGIN::RenderGraph
{
    using namespace Graphics;

    struct Detail::Layout
    {
        std::unordered_map<ResourceHandle, std::size_t, HandleHash> slots;
        std::vector<TextureDesc> textures;
    };

    namespace
    {
        auto Invalid(std::string message)
        {
            return std::unexpected(Error{ErrorCode::InvalidArgument, std::move(message)});
        }

        auto Writes(Access a) -> bool
        {
            return a == Access::ComputeWrite || a == Access::CopyDest || a == Access::ColorAttachment ||
                   a == Access::DepthWrite;
        }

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
        m_device = handle.device;
        m_indices.emplace(handle, m_inputs.size());
        m_inputs.push_back({handle, initial, ready, {}});
        return {};
    }

    auto Graph::CreateTexture(TextureDesc desc) -> Result<Texture>
    {
        if (!desc.width || !desc.height || desc.format < Format::RGBA8 || desc.format > Format::RGBA16Float)
            return Invalid("Invalid transient texture descriptor");
        static std::atomic<std::uint64_t> s_next{1};
        const auto id = s_next++;
        Texture texture{{0, static_cast<std::uint32_t>(id), static_cast<std::uint32_t>((id >> 32) + 1)}};
        m_indices.emplace(texture, m_inputs.size());
        m_inputs.push_back({texture, Access::Undefined, {}, std::move(desc)});
        return texture;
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

    auto Graph::Compile(std::span<const ResourceHandle> outputs, bool reuseTextures) const -> Result<Plan>
    {
        const auto count = m_passes.size();
        std::vector<std::vector<std::size_t>> needs(count);
        std::vector<std::optional<std::size_t>> producer(m_inputs.size());
        std::vector<std::size_t> roots;
        const auto index = [&](ResourceHandle handle) {
            const auto it = m_indices.find(handle);
            return it == m_indices.end() ? m_inputs.size() : it->second;
        };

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
                if (!Writes(use.access) || use.preserve)
                {
                    if (producer[r]) AddUnique(needs[i], *producer[r]);
                    else if (m_inputs[r].initial == Access::Undefined)
                        return Invalid(pass.name + ": read before first write");
                }
                if (Writes(use.access)) producer[r] = i;
            }
        }
        for (auto output : outputs)
        {
            const auto r = index(output);
            if (!output.device) return Invalid("Cannot export a transient texture");
            if (r == m_inputs.size() || !producer[r]) return Invalid("Export has no producer");
            roots.push_back(*producer[r]);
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

        // Chain surviving uses in declaration order, including read -> write.
        // This conservative whole-resource ordering also covers ownership changes.
        std::vector<std::optional<std::size_t>> last(m_inputs.size());
        std::vector<std::vector<std::size_t>> consumers(count);
        std::vector<std::size_t> indegree(count);
        std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!live[i]) continue;
            for (const auto& use : m_passes[i].uses)
            {
                auto& previous = last[index(use.handle)];
                if (previous) AddUnique(needs[i], *previous);
                previous = i;
            }
            indegree[i] = needs[i].size();
            for (auto d : needs[i]) consumers[d].push_back(i);
            if (!indegree[i]) ready.push(i);
        }

        auto layout = std::make_shared<Detail::Layout>();
        Plan plan(layout);
        std::vector<std::optional<std::size_t>> previous(m_inputs.size());
        auto states = m_inputs;
        std::vector<std::size_t> positions(count);
        while (!ready.empty())
        {
            const auto i = ready.top();
            ready.pop();
            positions[i] = plan.m_passes.size();
            const auto& source = m_passes[i];
            ScheduledPass pass{source.name, source.queue, {}, {}, {}, {}, source.record};
            for (auto d : source.after) AddDependency(pass.dependencies, positions[d], Access::Undefined);
            for (const auto& use : source.uses)
            {
                const auto r = index(use.handle);
                pass.resources.push_back({use.handle, use.access});
                auto& state = states[r];
                if (previous[r]) AddDependency(pass.dependencies, *previous[r], use.access);
                previous[r] = positions[i];
                if (state.ready)
                {
                    pass.externalWaits.push_back({*state.ready, use.access});
                    state.ready.reset();
                }
                if (state.initial != use.access || Writes(use.access))
                    pass.barriers.push_back({use.handle, state.initial, use.access});
                state.initial = use.access;
            }
            plan.m_passes.push_back(std::move(pass));
            for (auto next : consumers[i])
                if (!--indegree[next]) ready.push(next);
        }
        if (std::ranges::any_of(indegree, [](auto n) { return n != 0; }))
            return Invalid("Render graph dependency cycle");
        // Track the latest pass on each logical queue proven to precede a pass.
        // Submission order suffices on one queue. Across queues only wait edges count.
        // Two adjacent entries in a topological sort can still run concurrently.
        using Clock = std::array<std::size_t, 3>;
        std::array<Clock, 3> queues{};
        std::vector<Clock> clocks;
        std::vector<std::size_t> lastUse;
        std::vector<Access> lastAccess;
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
                const auto& desc = *m_inputs[index(barrier.handle)].texture;
                auto [entry, first] = layout->slots.try_emplace(barrier.handle, layout->textures.size());
                auto& slot = entry->second;
                if (first && reuseTextures)
                {
                    for (std::size_t k = 0; k < layout->textures.size(); ++k)
                    {
                        const auto& physical = layout->textures[k];
                        const auto prev = lastUse[k];
                        const auto prevQueue = static_cast<std::size_t>(plan.m_passes[prev].queue);
                        if (clock[prevQueue] < prev + 1 || physical.width != desc.width ||
                            physical.height != desc.height || physical.format != desc.format)
                            continue;

                        // This is the same native texture, including its previous layout.
                        // A direct edge also satisfies the device's last-use validation.
                        slot = k;
                        barrier.before = lastAccess[k];
                        AddDependency(pass.dependencies, prev, barrier.after);
                        break;
                    }
                }
                if (slot == layout->textures.size())
                {
                    layout->textures.push_back(desc);
                    lastUse.push_back(i);
                    lastAccess.push_back(barrier.after);
                }
                // Reserve the entire logical lifetime, including later reads that
                // will have no barrier of their own.
                lastUse[slot] = positions[*last[index(barrier.handle)]];
                lastAccess[slot] = barrier.after;
                if (first)
                    plan.m_textures.push_back({Texture{barrier.handle}, desc, slot, i, lastUse[slot]});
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
    }

    auto Resources::operator[](Texture texture) const -> Texture
    {
        if (texture.device) return texture;
        const auto it = m_layout->slots.find(texture);
        return it == m_layout->slots.end() ? Texture{} : m_textures[it->second];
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
            auto handle = barrier.handle;
            if (!handle.device) handle = resources[Texture{handle}];
            if (auto result = recorder->Barrier(handle, barrier.before, barrier.after); !result)
                return std::unexpected(result.error());
        }
        auto declarations = step.resources;
        for (auto& use : declarations)
            if (!use.handle.device) use.handle = resources[Texture{use.handle}];
        if (auto result = recorder->RestrictTo(declarations); !result) return std::unexpected(result.error());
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
}
