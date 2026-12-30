// Included in SurfaceCache.inl, after CacheScreen. All persistent state belongs
// to this view. The camera-independent room grid is also the fallback while
// newly exposed slices of the two finer, toroidally addressed grids converge.
struct DDGI
{
    static constexpr unsigned Room = 32 * 16 * 24;
    static constexpr unsigned Fine = 24 * 16 * 24;
    static constexpr unsigned MaxProbes = Room + 2 * Fine;
    // See DDGI.hlsli. Nine float4s plus sixteen packed 4xRG16F rows.
    static constexpr unsigned BytesPerProbe = 25 * sizeof(Row);
    static constexpr unsigned Sweeps = 16;
    static_assert(MaxProbes < 65536);

    Storage arena;
    G::Buffer field;
    G::Pipeline invalidate, integrate, resolve, contact;
    bool initialized{}, reset{}, scroll{};
    unsigned tick{}, revision{}, pending{}, maxAge{};
    std::array<Row, 2> anchors{};
    std::array<Row, 2> room{};
    unsigned policy{}, levels{}, pathCount{};

    struct Cell
    {
        Vec position{};
        unsigned last{}, sweeps{}, dirtySince{};
    };
    struct Candidate
    {
        unsigned logical{}, address{}, score{};
    };
    std::vector<Cell> cells;
    std::vector<Candidate> queue;
    std::vector<unsigned> selected;

    DDGI(G::Device& gpu, bool hardware) : arena(gpu), cells(MaxProbes)
    {
        queue.reserve(MaxProbes);
        selected.reserve(MaxProbes);
        field = arena.Keep(gpu.CreateBuffer({MaxProbes * BytesPerProbe, Memory::Device, "DDGI irradiance and distance"}));
        auto create = [&](std::string_view name, std::span<const BindingLayout> layout, const char* label)
        {
            G::PipelineDesc desc{.compute = SC::FindShader(name, SC::FormatFor(gpu.Info().api), SC::TerrainShaders()),
                                 .bindings = layout, .label = label};
            Check(SC::ValidatePipeline(desc, gpu.Info().api, SC::TerrainShaders()));
            return arena.Keep(gpu.CreatePipeline(desc));
        };
        constexpr BindingLayout params{0, BindingType::ReadBuffer, sizeof(CacheConstants)};
        constexpr BindingLayout writable{4, BindingType::WriteBuffer, sizeof(Row)};
        constexpr std::array clearInputs{params, writable};
        invalidate = create("DDGIInvalidate.cs", clearInputs, "DDGI invalidate recycled cells");
        const std::array traceInputs{
            params, BindingLayout{3, BindingType::ReadBuffer, sizeof(unsigned)}, writable,
            BindingLayout{6, BindingType::ReadBuffer, sizeof(RayTriangle)},
            hardware ? BindingLayout{7, BindingType::AccelerationStructure}
                     : BindingLayout{7, BindingType::ReadBuffer, sizeof(RayNode)},
            BindingLayout{11, BindingType::ReadBuffer, sizeof(CanopyColumn)}};
        integrate = create(hardware ? "DDGIIntegrate.ray.cs" : "DDGIIntegrate.cs", traceInputs,
                           "DDGI relocate, classify and trace");
        constexpr std::array contactInputs{
            params, BindingLayout{1, BindingType::SampledTexture}, BindingLayout{2, BindingType::SampledTexture},
            BindingLayout{3, BindingType::SampledTexture}, BindingLayout{4, BindingType::SampledTexture},
            BindingLayout{5, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
        contact = create("DDGIContact.cs", contactInputs, "DDGI local visibility");
        constexpr std::array gatherInputs{
            params, BindingLayout{1, BindingType::SampledTexture}, BindingLayout{2, BindingType::SampledTexture},
            BindingLayout{4, BindingType::ReadBuffer, sizeof(Row)}, BindingLayout{5, BindingType::SampledTexture},
            BindingLayout{8, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
        resolve = create("DDGIGather.cs", gatherInputs, "DDGI cascade resolve");
    }

    // The fallback grid is fitted to the room. Keep the two near grids snapped
    // to the world lattice even when the camera rotates, or when crossing zero.
    static auto Anchor(const Camera& camera, float step) -> Row
    {
        return {std::floor(camera.eye[0] / step) - 12, std::floor(camera.eye[1] / step) - 8,
                std::floor(camera.eye[2] / step) - 12, step};
    }

    static auto Wrap(int index, int size) -> unsigned
    {
        return unsigned((index % size + size) % size);
    }

    void Prepare(const Camera& camera, const Lighting& config, CacheConstants& data, bool lightingChanged, bool still)
    {
        if (config.probeLevels < 1 || config.probeLevels > 3 || !config.probeBudget ||
            config.probeRays < 16 || config.probeRays > 512)
            throw std::runtime_error("DDGI needs 1-3 levels, a positive update budget and 16-512 rays per probe");
        const unsigned flags = unsigned(config.probeRelocate) | (unsigned(config.probeClassify) << 1) |
                               (unsigned(config.probeDirectional) << 2) | (unsigned(config.probeScroll) << 3) |
                               (unsigned(config.probeRefine) << 4);
        std::array bounds{data.field[0], data.field[1]};
        bounds[0][3] = bounds[1][3] = 0;
        reset = !initialized || still || data.cascade[7][0] != 0 || bounds != room || levels != config.probeLevels ||
                policy != flags || pathCount != config.probeRays || tick >= 16000000;
        if (reset)
        {
            tick = 0;
            room = bounds;
            levels = config.probeLevels;
            policy = flags;
            pathCount = config.probeRays;
            std::ranges::fill(cells, Cell{});
        }
        ++tick;
        if (reset || lightingChanged)
            revision = tick;
        const auto old = anchors;
        if (reset || config.probeScroll)
            anchors = {Anchor(camera, .5f), Anchor(camera, .25f)};
        scroll = !reset && ((levels > 1 && old[0] != anchors[0]) || (levels > 2 && old[1] != anchors[1]));
        data.cascade[0] = {float(tick), float(levels), float(flags), float(config.giDiagnostic)};
        data.cascade[1] = anchors[0];
        data.cascade[2] = anchors[1];
        const auto refinedPaths = config.probeRefine ? std::min(512u, pathCount * 2) : pathCount;
        data.cascade[3] = {float(pathCount), float(reset), float(Room + (levels - 1) * Fine), float(refinedPaths)};
        if (!reset && !scroll && !lightingChanged && selected.empty())
            return; // A converged view only needs the screen gather.

        // Rank once per probe, independent of resolution. Each old, dirty
        // probe gains priority with age, including those outside the frustum.
        // A cell that has never been sampled in this position is never reused.
        queue.clear();
        pending = maxAge = 0;
        const auto budget = still ? MaxProbes : config.probeBudget;
        for (unsigned level = 0; level < levels; ++level)
        {
            const unsigned start = level ? Room + (level - 1) * Fine : 0;
            const unsigned nx = level ? 24 : 32;
            const Row anchor = level ? anchors[level - 1] : Row{};
            const Row step = level ? Row{anchor[3], anchor[3], anchor[3]} : bounds[1];
            const Row base = level ? Row{(anchor[0] + .5f) * step[0], (anchor[1] + .5f) * step[1],
                                         (anchor[2] + .5f) * step[2]} : bounds[0];
            const float margin = std::max({step[0], step[1], step[2]}) * 1.25f;
            for (unsigned y = 0; y < 16; ++y)
            for (unsigned z = 0; z < 24; ++z)
            for (unsigned x = 0; x < nx; ++x)
            {
                const unsigned logical = start + x + nx * (z + 24 * y);
                const unsigned id = level ? start + Wrap(int(x) + int(anchor[0]), 24) +
                                                24 * (Wrap(int(z) + int(anchor[2]), 24) +
                                                      24 * Wrap(int(y) + int(anchor[1]), 16))
                                          : logical;
                auto& cell = cells[id];
                const Vec p{base[0] + x * step[0], base[1] + y * step[1], base[2] + z * step[2]};
                if (cell.position != p)
                    cell = Cell{p};
                if (cell.last < revision)
                    cell.sweeps = 0;
                if (cell.sweeps >= Sweeps)
                    continue;
                const Vec d{p[0] - camera.eye[0], p[1] - camera.eye[1], p[2] - camera.eye[2]};
                const float f = Dot(d, camera.forward);
                const float span = std::max(0.f, f) * camera.forward[3];
                const bool visible = f > -margin && std::abs(Dot(d, camera.up)) < span + margin &&
                                     std::abs(Dot(d, camera.right)) < span * camera.right[3] + margin;
                unsigned age = tick - cell.last;
                if (!cell.sweeps)
                {
                    // Track time waiting for fresh lighting. Time spent
                    // converged before a relight is not part of this age.
                    if (!cell.dirtySince)
                        cell.dirtySince = tick;
                    age = tick - cell.dirtySince + 1;
                    ++pending;
                    maxAge = std::max(maxAge, age);
                }
                // Coarse visible first on cold start, then visible detail.
                // Low effective sample count is an uncertainty proxy. A stable
                // hash breaks ties spatially instead of filling complete rows.
                const unsigned priority = std::min(age, 64000u) + (visible ? 28u : 0u) +
                    (cell.sweeps ? 12u / cell.sweeps : 52u + (level ? 0u : 6u));
                queue.push_back({logical, id, (priority << 16) | ((id * 2654435761u) >> 16)});
            }
        }
        if (queue.size() > budget)
        {
            std::nth_element(queue.begin(), queue.begin() + budget, queue.end(),
                             [](const auto& a, const auto& b) { return a.score > b.score; });
            queue.resize(budget);
        }
        selected.clear();
        unsigned pathCeiling = 0;
        for (const auto& next : queue)
        {
            auto& cell = cells[next.address];
            if (!cell.sweeps)
                --pending;
            selected.push_back(next.logical | (cell.sweeps << 16));
            pathCeiling += cell.sweeps < 4 ? pathCount : refinedPaths;
            cell.last = tick;
            cell.dirtySince = 0;
            ++cell.sweeps;
        }
        if (tick == 1 || tick == 8 || tick % 120 == 0)
            std::cout << "DDGI | frame " << tick << ", levels " << levels << ", atlas bytes "
                      << MaxProbes * BytesPerProbe << ", scheduled " << selected.size()
                      << ", pending " << pending << ", oldest dirty before update " << maxAge
                      << ", path ceiling " << pathCeiling << ", scroll " << unsigned(scroll) << '\n';
    }

    void Record(G::CommandRecorder& cmd, G::Buffer uniforms, const Targets& target, CacheScreen& s, const RayRegion& rays,
                const Camera& camera, const Lighting& config, CacheConstants&, bool, bool, Slot& slot, auto&& finishPass)
    {
        const Binding params{uniforms};
        if (!selected.empty())
        {
            auto& work = slot.ddgiSchedule;
            work.Update(slot.arena, cmd, std::as_bytes(std::span(selected)), sizeof(unsigned));
            Check(cmd.Barrier(work.gpu, Access::VertexRead, Access::ComputeRead));
            Check(cmd.Barrier(field, initialized ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
            if (reset || scroll)
            {
                Check(cmd.Bind(invalidate, std::array{params, Binding{field}}));
                Check(cmd.Dispatch((Room + (levels - 1) * Fine) / 64));
                Check(cmd.Barrier(field, Access::ComputeWrite, Access::ComputeWrite));
            }
            Check(cmd.Bind(integrate, std::array{params, Binding{work.gpu}, Binding{field}, Binding{rays.hits},
                                                 Binding{rays.trace}, Binding{rays.canopy}}));
            Check(cmd.Dispatch(unsigned(selected.size())));
            Check(cmd.Barrier(work.gpu, Access::ComputeRead, Access::VertexRead));
            Check(cmd.Barrier(field, Access::ComputeWrite, Access::ComputeRead));
            initialized = true;
            finishPass("DDGI resolve");
        }
        const bool detail = (unsigned(camera.effects[3]) >> 7) >= 2 && !config.giDiagnostic;
        if (detail)
        {
            finishPass("DDGI contacts");
            const auto width = (s.width + 1) / 2, height = (s.height + 1) / 2;
            const auto before = s.contact.device ? Access::ComputeRead : Access::Undefined;
            if (!s.contact.device)
                s.contact = s.arena.Keep(s.arena.device.CreateTexture({width, height, Format::RGBA32Float,
                                                                  "Local GI and coverage", true}));
            Check(cmd.Barrier(s.contact, before, Access::ComputeWrite));
            Check(cmd.Barrier(target.hdr, Access::FragmentRead, Access::ComputeRead));
            Check(cmd.Barrier(s.diffuse, Access::FragmentRead, Access::ComputeRead));
            Check(cmd.Bind(contact, std::array{params, Binding{target.depth}, Binding{s.normal}, Binding{s.diffuse},
                                               Binding{target.hdr}, Binding{s.contact}}));
            Check(cmd.Dispatch((width + 7) / 8, (height + 7) / 8));
            Check(cmd.Barrier(s.contact, Access::ComputeWrite, Access::ComputeRead));
            Check(cmd.Barrier(target.hdr, Access::ComputeRead, Access::FragmentRead));
            Check(cmd.Barrier(s.diffuse, Access::ComputeRead, Access::FragmentRead));
            finishPass("DDGI reconstruction");
        }
        Check(cmd.Bind(resolve, std::array{params, Binding{target.depth}, Binding{s.normal}, Binding{field},
                                           Binding{detail ? s.contact : s.normal}, Binding{s.irradiance}}));
        Check(cmd.Dispatch((s.width + 7) / 8, (s.height + 7) / 8));
    }
};
