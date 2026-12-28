// Included in the renderer's private namespace. Each viewport owns a cache.
// The ray scene is independent of the raster LOD and stays fixed between
// 32 m cells. It follows the camera even when a caster is off screen.
namespace
{
    constexpr std::array ReceiverTargets{G::ColorTarget{Format::RGBA16Float}, G::ColorTarget{Format::RGBA8},
                                         G::ColorTarget{Format::RGBA8}};
    struct CacheConstants
    {
        Camera camera;
        std::array<unsigned, 4> counts;
        Row strengths, jitter;
        std::array<LocalLight, 4> lights;
    };
    static_assert(sizeof(CacheConstants) == 336);

    struct RayRegion
    {
        Storage arena;
        G::Buffer hits{};
        G::AccelerationStructure acceleration{};
        G::ResourceHandle trace{};
        unsigned nodes{};
        std::array<int, 2> cell;

        RayRegion(G::Device& gpu, const RayScene& scene, bool hardware, std::array<int, 2> at, bool dynamic,
                  const RayRegion* previous = nullptr)
            : arena(gpu), cell(at)
        {
            if (hardware)
            {
                const auto vertices = scene.Vertices();
                acceleration = arena.Keep(previous ? gpu.RefitAccelerationStructure(previous->acceleration, vertices)
                                                   : gpu.CreateAccelerationStructure(vertices, nullptr, dynamic));
                trace = acceleration;
            }
            auto cmd = Check(gpu.Record(G::Queue::Graphics, "GI geometry upload"));
            hits = arena.Upload(cmd, std::as_bytes(std::span(scene.triangles)), Access::ComputeRead, "Ray materials");
            if (!hardware)
            {
                trace = arena.Upload(cmd, std::as_bytes(std::span(scene.nodes)), Access::ComputeRead, "Software BVH");
                nodes = unsigned(scene.nodes.size());
            }
            Check(gpu.Submit(Check(cmd.Close())));
        }
    };

    auto PrepareRays(RayScene scene, std::array<int, 2> cell, bool landscape, bool stress, bool chapel, bool hardware)
        -> RayScene
    {
        if (landscape)
        {
            // Fixed, camera-independent terrain samples at one metre spacing.
            // Retain stone and deadwood but never send animated blades to the BVH.
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i)
                {
                    Tile tile{32.f * (cell[0] + i), 32.f * (cell[1] + j), 32, 1};
                    Geometry geometry;
                    BuildBasin(tile, geometry, nullptr, chapel);
                    std::erase_if(geometry.models, [](const Model& m) { return m.id == 117; });
                    geometry.models.reserve(geometry.models.size() + 2);
                    auto& bark = geometry.models.emplace_back();
                    auto& crown = geometry.models.emplace_back();
                    bark.worldSpace = crown.worldSpace = true;
                    BuildCanopyProxy(tile, bark, crown, stress, chapel);
                    scene.Append(geometry);
                }
        }
        if (!hardware)
            scene.Build();
        return scene;
    }

    struct CacheScreen
    {
        Storage arena;
        unsigned width, height;
        G::Texture normal, diffuse, motion, irradiance, scratch, lit;
        bool first{true}, motionUsed{};

        CacheScreen(G::Device& gpu, unsigned w, unsigned h, bool reference) : arena(gpu), width(w), height(h)
        {
            normal = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA8, "GI normals"}));
            diffuse = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA8, "GI reflectance"}));
            motion = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "GI motion"}));
            // Three stacked float4 planes hold directional RGB until the
            // full-resolution resolve. Reference pixels already contain RGB.
            const auto planes = 3 * ((h + 1) / 2);
            irradiance = arena.Keep(gpu.CreateTexture({reference ? w : (w + 1) / 2, reference ? h : planes,
                                                       Format::RGBA32Float, "GI irradiance", true}));
            if (!reference)
                scratch = arena.Keep(gpu.CreateTexture({(w + 1) / 2, planes, Format::RGBA32Float, "GI filter", true}));
            lit = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "GI combined light"}));
        }
    };

    struct SurfaceCache
    {
        G::Device& gpu;
        Storage arena;
        G::Pipeline stone{}, clear{}, keys{}, place{}, estimate{}, gather{}, filter{}, wide{}, compose{};
        bool scratchUsed{}, reference{};
        G::Buffer owners{};
        std::array<G::Buffer, 2> history{};
        unsigned capacity{}, frame{}, generation{};
        bool hardware{};
        Camera previous{};
        std::unique_ptr<CacheScreen> screen;
        std::unique_ptr<RayRegion> rays;
        std::array<int, 2> loading{};
        std::future<RayScene> pending;
        Lighting prior{};

        SurfaceCache(G::Device& device, const Lighting& settings)
            : gpu(device), arena(device), capacity(settings.capacity)
        {
            hardware = settings.trace != TraceMode::Compute && gpu.Info().rayQueries;
            reference = settings.view == LightingView::Reference;
            if ((settings.trace == TraceMode::Hardware || reference) && !hardware)
                throw std::runtime_error("Inline ray queries unavailable on the selected device");
            auto code = [&](std::string_view name) { return SC::FindShader(name, SC::FormatFor(gpu.Info().api)); };
            auto pipeline = [&](G::PipelineDesc desc)
            {
                Check(SC::ValidatePipeline(desc, gpu.Info().api));
                return arena.Keep(gpu.CreatePipeline(desc));
            };
            constexpr BindingLayout params{0, BindingType::ReadBuffer, sizeof(CacheConstants)};
            constexpr BindingLayout depth{1, BindingType::SampledTexture}, surface{2, BindingType::SampledTexture};
            constexpr BindingLayout writable{0, BindingType::WriteBuffer, 4};
            constexpr unsigned stride = 96;
            const std::array placement{params, depth, surface, BindingLayout{3, BindingType::WriteBuffer, 4}};
            const std::array tracing{params,
                                     depth,
                                     surface,
                                     BindingLayout{3, BindingType::ReadBuffer, 4},
                                     BindingLayout{4, BindingType::ReadBuffer, stride},
                                     BindingLayout{5, BindingType::WriteBuffer, stride},
                                     BindingLayout{6, BindingType::ReadBuffer, sizeof(RayTriangle)},
                                     hardware ? BindingLayout{7, BindingType::AccelerationStructure}
                                              : BindingLayout{7, BindingType::ReadBuffer, sizeof(RayNode)}};
            const std::array lookup{params, depth, surface, BindingLayout{3, BindingType::ReadBuffer, stride},
                                    BindingLayout{4, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
            const std::array combine{params,
                                     depth,
                                     surface,
                                     Color,
                                     BindingLayout{4, BindingType::SampledTexture},
                                     BindingLayout{5, BindingType::SampledTexture}};
            stone = pipeline({.vertex = code("Meadow.vs"),
                              .fragment = code("StoneGI.ps"),
                              .bindings = LitBindings,
                              .colorFormat = Format::RGBA16Float,
                              .label = "GI surfaces",
                              .depth = G::DepthMode::GreaterEqual,
                              .additionalColors = ReceiverTargets});
            clear = pipeline(
                {.compute = code("CacheClear.cs"), .bindings = std::span(&writable, 1), .label = "Clear patch table"});
            keys = pipeline({.compute = code("CacheKeys.cs"), .bindings = placement, .label = "Index surface patches"});
            place = pipeline(
                {.compute = code("CachePlace.cs"), .bindings = placement, .label = "Allocate surface patches"});
            if (reference)
            {
                const std::array referenceInputs{
                    params,     depth,      surface,
                    tracing[6], tracing[7], BindingLayout{8, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
                estimate = pipeline(
                    {.compute = code("Reference.ray.cs"), .bindings = referenceInputs, .label = "Reference bounce"});
            }
            else
                estimate = pipeline({.compute = code(hardware ? "Bounce.ray.cs" : "Bounce.cs"),
                                     .bindings = tracing,
                                     .label = "Surface bounce"});
            gather = pipeline({.compute = code("CacheGather.cs"), .bindings = lookup, .label = "Gather irradiance"});
            const std::array blur{params, depth, surface, Color, lookup.back()};
            filter = pipeline({.compute = code("CacheFilter.cs"), .bindings = blur, .label = "Patch filter"});
            wide = pipeline({.compute = code("CacheWide.cs"), .bindings = blur, .label = "Wide patch filter"});
            compose = pipeline({.vertex = code("CacheCompose.vs"),
                                .fragment = code("CacheCompose.ps"),
                                .bindings = combine,
                                .colorFormat = Format::RGBA16Float,
                                .label = "Resolve surface light"});
            owners = arena.Keep(gpu.CreateBuffer({capacity * 8, Memory::Device, "Patch keys and winners"}));
            for (auto& h : history)
                h = arena.Keep(gpu.CreateBuffer({capacity * stride, Memory::Device, "SH history"}));
        }

        void Prepare(const RayScene& architecture, const StreamSettings* world, const Frame& f, unsigned w, unsigned h)
        {
            if (!screen || screen->width != w || screen->height != h)
            {
                screen = std::make_unique<CacheScreen>(gpu, w, h, reference);
                scratchUsed = false;
            }
            const std::array<int, 2> cell =
                world ? std::array{int(std::floor(f.eye[0] / 32)), int(std::floor(f.eye[2] / 32))} : std::array{0, 0};
            const bool stress = world && world->size == LandscapeSize::Stress;
            const bool chapel = world && world->chapel;
            if (pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                auto data = pending.get();
                if (loading == cell)
                {
                    // Adjacent regions overlap by two cells. Keep compatible
                    // world-space history there instead of flashing the whole
                    // viewport. Camera cuts still invalidate it in Resolve.
                    if (!rays || std::abs(rays->cell[0] - cell[0]) > 1 || std::abs(rays->cell[1] - cell[1]) > 1)
                        generation = 0;
                    rays = std::make_unique<RayRegion>(gpu, data, hardware, cell, chapel);
                }
            }
            if (!rays || (f.settle && cell != rays->cell))
            {
                auto data = PrepareRays(architecture, cell, world != nullptr, stress, chapel, hardware);
                rays = std::make_unique<RayRegion>(gpu, data, hardware, cell, chapel);
            }
            if (cell != rays->cell && !pending.valid())
            {
                loading = cell;
                pending =
                    std::async(std::launch::async, PrepareRays, architecture, cell, true, stress, chapel, hardware);
            }
        }

        void MoveDoors(const RayScene& architecture)
        {
            // Do not publish a background region that used the old door state.
            if (pending.valid())
                pending.get();
            if (rays)
            {
                const auto cell = rays->cell;
                auto data = PrepareRays(architecture, cell, true, false, true, hardware);
                rays = std::make_unique<RayRegion>(gpu, data, hardware, cell, true, rays.get());
            }
            generation = 0;
        }

        void Begin(G::CommandRecorder& cmd, const Targets& target, G::Texture velocity, bool firstVelocity)
        {
            auto& s = *screen;
            Check(cmd.Barrier(s.normal, s.first ? Access::Undefined : Access::FragmentRead, Access::ColorAttachment));
            Check(cmd.Barrier(s.diffuse, s.first ? Access::Undefined : Access::FragmentRead, Access::ColorAttachment));
            Check(cmd.Barrier(velocity, firstVelocity ? Access::Undefined : Access::FragmentRead,
                              Access::ColorAttachment));
            const std::array outputs{G::ColorAttachment{.target = target.hdr, .preserve = true},
                                     G::ColorAttachment{velocity}, G::ColorAttachment{s.normal},
                                     G::ColorAttachment{s.diffuse}};
            Check(cmd.BeginAttachments(outputs, {target.depth, 0}));
        }

        auto Resolve(G::CommandRecorder& cmd, Slot& slot, const Targets& target, const Camera& camera, Row jitter,
                     const Lighting& config, bool still, bool velocity, G::Buffer fullscreen) -> G::Texture
        {
            auto& s = *screen;
            if (!velocity)
            {
                s.motionUsed = true;
                Check(cmd.Barrier(s.motion, Access::ColorAttachment, Access::FragmentRead));
            }
            // A gradual sun rotation shortens the history. A jump or an
            // explicit change of light state invalidates it immediately.
            float turn = 0;
            for (unsigned i = 0; i < 3; ++i)
                turn = std::max(turn, std::abs(camera.sun[i] - previous.sun[i]));
            bool valid = !still && !s.first && turn < .035f && camera.sun[3] == previous.sun[3] &&
                         camera.weather == previous.weather &&
                         config.lamps == prior.lamps && config.emission == prior.emission &&
                         config.sphereEmitters == prior.sphereEmitters &&
                         config.bounces == prior.bounces && config.lights == prior.lights && config.view == prior.view;
            for (unsigned i = 0; i < 3; i++)
                valid &= std::abs(camera.eye[i] - previous.eye[i]) < 6 &&
                         std::abs(camera.forward[i] - previous.forward[i]) < .4f;
            if (!valid)
                generation = 0;
            jitter[2] = turn > 0 ? std::clamp(.035f / turn, 3.f, 24.f) : 96.f;
            jitter[3] = float(config.sphereEmitters);
            previous = camera;
            prior = config;
            const auto paths = still ? config.StillPaths(hardware) : config.rays;
            const CacheConstants data{camera,
                                      {capacity, generation++, paths, config.bounces},
                                      {config.lamps, config.emission, float(config.view), float(rays->nodes)},
                                      jitter,
                                      config.lights};
            slot.illumination.Update(slot.arena, cmd, std::as_bytes(std::span(&data, 1)), sizeof(data));
            auto uniforms = slot.illumination.gpu;
            Check(cmd.Barrier(uniforms, Access::VertexRead, Access::ComputeRead));
            Check(cmd.Barrier(target.depth, Access::DepthWrite, Access::ComputeRead));
            Check(cmd.Barrier(s.normal, Access::ColorAttachment, Access::ComputeRead));
            Check(cmd.Barrier(s.diffuse, Access::ColorAttachment, Access::FragmentRead));
            Check(cmd.Barrier(s.irradiance, s.first ? Access::Undefined : Access::FragmentRead, Access::ComputeWrite));
            const Binding args{uniforms}, depth{target.depth}, normal{s.normal};
            if (reference)
            {
                Check(cmd.Bind(estimate, std::array{args, depth, normal, Binding{rays->hits}, Binding{rays->trace},
                                                    Binding{s.irradiance}}));
                Check(cmd.Dispatch((s.width + 7) / 8, (s.height + 7) / 8));
            }
            else
            {
                const auto old = history[frame % 2], next = history[1 - frame % 2];
                if (!frame)
                    Check(cmd.Barrier(old, Access::Undefined, Access::ComputeRead));
                Check(cmd.Barrier(next, frame ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                Check(cmd.Barrier(owners, frame ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                Check(cmd.Bind(clear, std::array{Binding{owners}}));
                Check(cmd.Dispatch(capacity / 64));
                Check(cmd.Barrier(owners, Access::ComputeWrite, Access::ComputeWrite));
                const auto x = (s.width + 15) / 16, y = (s.height + 15) / 16;
                Check(cmd.Bind(keys, std::array{args, depth, normal, Binding{owners}}));
                Check(cmd.Dispatch(x, y));
                Check(cmd.Barrier(owners, Access::ComputeWrite, Access::ComputeWrite));
                Check(cmd.Bind(place, std::array{args, depth, normal, Binding{owners}}));
                Check(cmd.Dispatch(x, y));
                Check(cmd.Barrier(owners, Access::ComputeWrite, Access::ComputeRead));
                Check(cmd.Bind(estimate, std::array{args, depth, normal, Binding{owners}, Binding{old}, Binding{next},
                                                    Binding{rays->hits}, Binding{rays->trace}}));
                Check(cmd.Dispatch(capacity / 64));
                Check(cmd.Barrier(next, Access::ComputeWrite, Access::ComputeRead));
                Check(cmd.Bind(gather, std::array{args, depth, normal, Binding{next}, Binding{s.irradiance}}));
                Check(cmd.Dispatch(x, y));
                if (config.view != LightingView::Patches)
                {
                    Check(cmd.Barrier(s.irradiance, Access::ComputeWrite, Access::ComputeRead));
                    Check(cmd.Barrier(s.scratch, scratchUsed ? Access::ComputeRead : Access::Undefined,
                                      Access::ComputeWrite));
                    Check(cmd.Bind(filter, std::array{args, depth, normal, Binding{s.irradiance}, Binding{s.scratch}}));
                    Check(cmd.Dispatch(x, y));
                    Check(cmd.Barrier(s.scratch, Access::ComputeWrite, Access::ComputeRead));
                    Check(cmd.Barrier(s.irradiance, Access::ComputeRead, Access::ComputeWrite));
                    Check(cmd.Bind(wide, std::array{args, depth, normal, Binding{s.scratch}, Binding{s.irradiance}}));
                    Check(cmd.Dispatch(x, y));
                    scratchUsed = true;
                }
            }
            Check(cmd.Barrier(s.irradiance, Access::ComputeWrite, Access::FragmentRead));
            Check(cmd.Barrier(s.normal, Access::ComputeRead, Access::FragmentRead));
            Check(cmd.Barrier(target.depth, Access::ComputeRead, Access::FragmentRead));
            Check(cmd.Barrier(uniforms, Access::ComputeRead, Access::VertexRead));
            Check(cmd.Barrier(s.lit, s.first ? Access::Undefined : Access::FragmentRead, Access::ColorAttachment));
            Check(cmd.BeginRendering(s.lit));
            Check(cmd.Bind(compose, std::array{args, depth, normal, Binding{s.diffuse}, Binding{target.hdr},
                                               Binding{s.irradiance}}));
            Check(cmd.SetIndexBuffer(fullscreen));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            Check(cmd.Barrier(s.lit, Access::ColorAttachment, Access::FragmentRead));
            s.first = false;
            ++frame;
            return s.lit;
        }
    };
} // namespace
