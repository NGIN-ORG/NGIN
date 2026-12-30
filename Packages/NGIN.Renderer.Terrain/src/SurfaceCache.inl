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
        Row strengths, jitter, canopy;
        std::array<LocalLight, 4> lights;
        std::array<unsigned, 4> reuse, tuning;
        std::array<Row, 4> reprojection, field;
        std::array<Row, 8> cascade{};
    };
    static_assert(sizeof(CacheConstants) == 672);

    struct RayRegion
    {
        Storage arena;
        G::Buffer hits{}, canopy{};
        Row grid{};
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
            const auto& field = scene.canopy;
            grid = {field.x, field.z, float(field.side), 0};
            const CanopyColumn empty{};
            const auto columns = field.side ? std::span(field.columns) : std::span(&empty, 1);
            canopy = arena.Upload(cmd, std::as_bytes(columns), Access::ComputeRead, "Crown density");
            hits = arena.Upload(cmd, std::as_bytes(std::span(scene.triangles)), Access::ComputeRead, "Ray materials");
            if (!hardware)
            {
                trace = arena.Upload(cmd, std::as_bytes(std::span(scene.nodes)), Access::ComputeRead, "Software BVH");
                nodes = unsigned(scene.nodes.size());
            }
            Check(gpu.Submit(Check(cmd.Close())));
        }
    };

    auto PrepareRays(RayScene scene, std::array<int, 2> cell, Occluders occluders, bool hardware,
                     std::shared_ptr<const NGIN::Scene::Landscape> edits)
        -> RayScene
    {
        if (occluders)
        {
            // Fixed, camera-independent terrain samples at one metre spacing.
            // Retain stone and deadwood but never send animated blades to the BVH.
            // The halo completes integration paths from the edge of the
            // GI blend. Include trees rooted across each grid boundary.
            auto& field = scene.canopy;
            field.x = 32.f * cell[0] - 48;
            field.z = 32.f * cell[1] - 48;
            field.side = 128;
            field.columns.resize(field.side * field.side);
            for (int j = -2; j <= 2; ++j)
                for (int i = -2; i <= 2; ++i)
                {
                    Tile tile{32.f * (cell[0] + i), 32.f * (cell[1] + j), 32, 1};
                    if (std::abs(i) == 2 || std::abs(j) == 2)
                    {
                        occluders(tile, nullptr, field, edits.get());
                        continue;
                    }
                    Geometry geometry;
                    occluders(tile, &geometry, field, edits.get());
                    scene.Append(geometry);
                }
        }
        if (!hardware)
            scene.Build();
        return scene;
    }

    // The building volume is fitted once and remains stationary as the
    // camera moves. Terrain uses a second, coarser volume aligned with its
    // active ray region. Both use the same twelve rows per vertical slice.
    struct ProbeAtlas
    {
        Storage arena;
        G::Texture texture;
        std::array<Row, 4> field{};
        unsigned columns{1}, layers{1};
        bool ready{};

        static auto Fit(const RayScene& architecture, bool landscape, unsigned density) -> std::array<Row, 4>
        {
            std::array<Row, 4> field{};
            const bool room = !architecture.triangles.empty();
            if (!room && !landscape)
                throw std::runtime_error("Probe lighting needs geometry or a landscape");
            const unsigned height = 16 * density;
            const unsigned x = room ? 32 * density : 0, z = room ? 24 * density : 0, outer = landscape ? 17 : 0;
            field[3] = {float(x), float(height), float(z), float(outer)};
            if (room)
            {
                auto lower = architecture.triangles.front().a;
                auto upper = lower;
                for (const auto& t : architecture.triangles)
                    for (unsigned i = 0; i < 3; ++i)
                    {
                        lower[i] = std::min(lower[i], t.a[i] + std::min({0.f, t.edge1[i], t.edge2[i]}));
                        upper[i] = std::max(upper[i], t.a[i] + std::max({0.f, t.edge1[i], t.edge2[i]}));
                    }
                for (unsigned i = 0; i < 3; ++i)
                {
                    const float interval = std::max(.05f, (upper[i] - lower[i]) / field[3][i]);
                    field[0][i] = .5f * (lower[i] + upper[i] - (field[3][i] - 1) * interval);
                    field[1][i] = interval;
                }
            }
            return field;
        }

        ProbeAtlas(G::Device& gpu, const RayScene& architecture, bool landscape, bool enabled, unsigned density) : arena(gpu)
        {
            if (enabled)
            {
                field = Fit(architecture, landscape, density);
                columns = unsigned(field[3][0] * field[3][2] + field[3][3] * field[3][3]);
                layers = unsigned(field[3][1]);
            }
            // Direct-only still needs a sampled handle in the resolve
            // layout. It never dispatches, samples or builds a probe grid.
            texture = arena.Keep(gpu.CreateTexture({columns, enabled ? 12 * layers : 1u, Format::RGBA32Float,
                                                     "Irradiance and moments", enabled}));
        }

        auto Track(std::array<int, 2> cell, float y) -> bool
        {
            if (!field[3][3])
                return false;
            const Row origin{32.f * cell[0] - 48, 16 * std::floor(y / 16) - 52, 32.f * cell[1] - 48, 8};
            if (origin == field[2])
                return false;
            field[2] = origin;
            return true;
        }
    };

    struct CacheScreen
    {
        Storage arena;
        unsigned width, height;
        G::Texture normal, diffuse, motion, irradiance{}, scratch{}, lit;
        G::Texture oldNormal{}, oldLight{}, newLight{}, audit{}, contact{};
        bool first{true}, motionUsed{};

        CacheScreen(G::Device& gpu, unsigned w, unsigned h, bool fullResolution, unsigned step, bool indoor, bool patches)
            : arena(gpu), width(w), height(h)
        {
            normal = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA8, "GI normals"}));
            diffuse = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA8, "GI reflectance"}));
            motion = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "GI motion"}));
            if (indoor)
            {
                oldNormal = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA8, "Previous GI normals"}));
                oldLight = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Previous room irradiance"}));
                newLight = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "Current room irradiance"}));
            }
            if (fullResolution)
                irradiance = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA32Float, "Resolved irradiance", true}));
            else if (patches)
            {
                // Three stacked float4 planes hold directional RGB until the full-resolution resolve.
                const auto samples = (w + step - 1) / step;
                const auto planes = 3 * ((h + step - 1) / step);
                irradiance = arena.Keep(gpu.CreateTexture({samples, planes, Format::RGBA32Float, "GI irradiance", true}));
                scratch = arena.Keep(gpu.CreateTexture({samples, planes, Format::RGBA32Float, "GI filter", true}));
            }
            lit = arena.Keep(gpu.CreateTexture({w, h, Format::RGBA16Float, "GI combined light"}));
        }
    };

    using Indirect::DDGI;
    using Indirect::SplitRC;

    struct SurfaceCache
    {
        G::Device& gpu;
        Storage arena;
        G::Pipeline stone{}, clear{}, keys{}, place{}, estimate{}, gather{}, filter{}, wide{}, compose{};
        G::Pipeline audit{}, integrateProbes{}, updateHits{}, directLocal{}, composeLocal{}, repair{};
        Access scratchAccess{Access::Undefined};
        bool reference{}, regionChanged{}, haveHits{}, indoor{}, patches{}, probes{}, hybrid{};
        std::unique_ptr<ProbeAtlas> atlas;
        std::unique_ptr<DDGI> ddgi;
        std::unique_ptr<SplitRC> splitRC;
        std::array<Row, 4> ddgiBounds{};
        bool cascades{};
        G::Buffer owners{}, hits{}, winners{}, proposals{};
        std::array<G::Buffer, 2> history{};
        unsigned capacity{}, frame{}, generation{}, step{}, density{}, fieldAge{};
        bool hardware{};
        Camera previous{};
        StationaryHistory stationary{};
        std::unique_ptr<CacheScreen> screen;
        std::unique_ptr<RayRegion> rays;
        std::array<int, 2> loading{};
        std::future<RayScene> pending;
        std::shared_ptr<const NGIN::Scene::Landscape> recipe, pendingRecipe;
        Lighting prior{};

        SurfaceCache(G::Device& device, const Lighting& settings, bool hasRooms, bool streamed)
            : gpu(device), arena(device), capacity(settings.capacity), step(settings.quarterResolution ? 4u : 2u),
              density(settings.probeDensity)
        {
            hardware = NGIN::Renderer::UseRayQueries(settings.trace, gpu.Info().rayQueries);
            reference = settings.view == LightingView::Reference;
            using Mode = NGIN::Renderer::IndirectMode;
            if (!Providers(hasRooms, streamed).Supports(settings.indirect))
                throw std::invalid_argument("Indirect lighting requires compatible architectural receivers and bounds");
            const Indirect::CascadeLayout layout{sizeof(CacheConstants), sizeof(RayTriangle), sizeof(RayNode),
                                                  sizeof(CanopyColumn), hardware};
            auto code = [&](std::string_view name) { return SC::FindShader(name, SC::FormatFor(gpu.Info().api), SC::TerrainShaders()); };
            auto pipeline = [&](G::PipelineDesc desc)
            {
                Check(SC::ValidatePipeline(desc, gpu.Info().api, SC::TerrainShaders()));
                return arena.Keep(gpu.CreatePipeline(desc));
            };
            const auto create = [&](std::string_view name, std::span<const BindingLayout> bindings, const char* label)
            {
                return pipeline({.compute = code(name), .bindings = bindings, .label = label});
            };
            if (settings.indirect == Mode::DDGI)
                ddgi = std::make_unique<DDGI>(arena, layout, create);
            if (settings.indirect == Mode::SplitRC)
                splitRC = std::make_unique<SplitRC>(arena, layout, create, settings.giDiagnostic == 40);
            cascades = ddgi || splitRC;
            hybrid = settings.indirect == Mode::Hybrid;
            probes = !reference && (hybrid || settings.indirect == Mode::IrradianceProbes);
            patches = !reference && (hybrid || settings.indirect == Mode::SurfaceCache);
            indoor = hasRooms && patches;
            if (probes && (settings.probeRays < 16 || settings.probeRays > 512))
                throw std::runtime_error("Probe ray count must be between 16 and 512");
            if ((reference || settings.repair) && !hardware)
                throw std::runtime_error("Inline ray queries unavailable on the selected device");
            constexpr BindingLayout params{0, BindingType::ReadBuffer, sizeof(CacheConstants)};
            constexpr BindingLayout depth{1, BindingType::SampledTexture}, surface{2, BindingType::SampledTexture};
            constexpr std::array writable{BindingLayout{0, BindingType::WriteBuffer, 4},
                                          BindingLayout{1, BindingType::WriteBuffer, 4}};
            constexpr unsigned stride = 112;
            constexpr unsigned hitStride = 48;
            const std::array placement{params, depth, surface, BindingLayout{3, BindingType::WriteBuffer, 4}};
            constexpr BindingLayout canopy{11, BindingType::ReadBuffer, sizeof(CanopyColumn)};
            const std::array tracing{params,
                                     depth,
                                     surface,
                                     BindingLayout{3, BindingType::ReadBuffer, 4},
                                     BindingLayout{4, BindingType::ReadBuffer, stride},
                                     BindingLayout{5, BindingType::WriteBuffer, stride},
                                     BindingLayout{6, BindingType::ReadBuffer, sizeof(RayTriangle)},
                                     hardware ? BindingLayout{7, BindingType::AccelerationStructure}
                                              : BindingLayout{7, BindingType::ReadBuffer, sizeof(RayNode)},
                                     BindingLayout{8, BindingType::ReadBuffer, hitStride},
                                     BindingLayout{9, BindingType::WriteBuffer, 4},
                                     BindingLayout{10, BindingType::WriteBuffer, hitStride}, canopy};
            const std::array lookup{params, depth, surface, BindingLayout{3, BindingType::ReadBuffer, stride},
                                    BindingLayout{4, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}};
            const std::array roomTargets{G::ColorTarget{Format::RGBA16Float}};
            const auto extra = std::span(roomTargets).first(indoor ? 1 : 0);
            const std::array combine{params,
                                     depth,
                                     surface,
                                     Color,
                                     BindingLayout{4, BindingType::SampledTexture},
                                     BindingLayout{5, BindingType::SampledTexture},
                                     BindingLayout{7, BindingType::SampledTexture},
                                     BindingLayout{8, BindingType::SampledTexture},
                                     BindingLayout{9, BindingType::SampledTexture}};
            stone = pipeline({.vertex = code("Meadow.vs"),
                              .fragment = code("StoneGI.ps"),
                              .bindings = LitBindings,
                              .colorFormat = Format::RGBA16Float,
                              .label = "GI surfaces",
                              .depth = G::DepthMode::GreaterEqual,
                              .additionalColors = ReceiverTargets});
            const auto resolveVertex = hybrid ? "HybridCompose.vs"
                                       : patches || reference || cascades ? "CacheCompose.vs" : "ProbeCompose.vs";
            if (reference)
            {
                const std::array referenceInputs{
                    params,     depth,      surface,
                    tracing[6], tracing[7], BindingLayout{8, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}, canopy};
                estimate = pipeline(
                    {.compute = code("Reference.ray.cs"), .bindings = referenceInputs, .label = "Reference bounce"});
            }
            else if (probes)
            {
                const std::array probeInputs{params, tracing[6], tracing[7],
                                             BindingLayout{8, BindingType::StorageTexture, 0, 1, Format::RGBA32Float},
                                             canopy};
                integrateProbes = pipeline({.compute = code(hardware ? "ProbeField.ray.cs" : "ProbeField.cs"),
                                     .bindings = probeInputs,
                                     .label = "Trace irradiance probes"});
            }
            if (hybrid && settings.giDiagnostic == 10)
            {
                const std::array auditInputs{params, depth, surface, Color, tracing[7],
                                             BindingLayout{8, BindingType::StorageTexture, 0, 1, Format::RGBA32Float},
                                             tracing[6]};
                audit = pipeline({.compute = code(hardware ? "ProbeAudit.ray.cs" : "ProbeAudit.cs"),
                                  .bindings = std::span(auditInputs).first(hardware ? 6 : 7),
                                  .label = "Verify probe visibility against geometry"});
            }
            if (patches)
            {
                clear = pipeline({.compute = code("CacheClear.cs"), .bindings = writable, .label = "Clear patch table"});
                keys = pipeline({.compute = code("CacheKeys.cs"), .bindings = placement, .label = "Index surface patches"});
                place = pipeline(
                    {.compute = code("CachePlace.cs"), .bindings = placement, .label = "Allocate surface patches"});
                estimate = pipeline({.compute = code(hardware ? "Bounce.ray.cs" : "Bounce.cs"),
                                     .bindings = tracing,
                                     .label = "Surface bounce"});
                const std::array indirect{params, BindingLayout{3, BindingType::ReadBuffer, 4},
                                          BindingLayout{4, BindingType::ReadBuffer, hitStride},
                                          BindingLayout{5, BindingType::WriteBuffer, hitStride}};
                updateHits =
                    pipeline({.compute = code("CacheHits.cs"), .bindings = indirect, .label = "Secondary irradiance"});
                hits = arena.Keep(gpu.CreateBuffer({capacity / 2 * hitStride, Memory::Device, "Secondary irradiance"}));
                proposals = arena.Keep(gpu.CreateBuffer({capacity * hitStride, Memory::Device, "Bounce candidates"}));
                winners = arena.Keep(gpu.CreateBuffer({capacity / 2 * 4, Memory::Device, "Bounce owners"}));
                owners = arena.Keep(gpu.CreateBuffer({capacity * 8, Memory::Device, "Patch keys and winners"}));
                for (auto& h : history)
                    h = arena.Keep(gpu.CreateBuffer({capacity * stride, Memory::Device, "SH history"}));
                gather = pipeline({.compute = code("CacheGather.cs"), .bindings = lookup, .label = "Gather irradiance"});
                const std::array blur{params, depth, surface, Color, lookup.back()};
                filter = pipeline({.compute = code("CacheFilter.cs"), .bindings = blur, .label = "Patch filter"});
                wide = pipeline({.compute = code("CacheWide.cs"), .bindings = blur, .label = "Wide patch filter"});
            }
            if (!reference)
            {
                // Software traversal also needs the triangle buffer. Hardware
                // visibility tests use only the acceleration structure.
                const std::array directInputs{params,
                                              depth,
                                              surface,
                                              tracing[7],
                                              BindingLayout{8, BindingType::StorageTexture, 0, 1, Format::RGBA32Float},
                                              canopy, tracing[6]};
                directLocal = pipeline({.compute = code(hardware ? "CacheLocal.ray.cs" : "CacheLocal.cs"),
                                        .bindings = std::span(directInputs).first(hardware ? 6 : 7),
                                        .label = "Direct local lighting"});
                if (indoor && settings.repair)
                {
                    const std::array repairInputs{params, depth, surface, Color, tracing[6], tracing[7],
                                                  directInputs[4], canopy};
                    repair = pipeline({.compute = code("CacheRepair.ray.cs"),
                                       .bindings = repairInputs,
                                       .label = "Trace unresolved masonry"});
                }
                const std::array litInputs{params,
                                           depth,
                                           surface,
                                           Color,
                                           combine[4],
                                           combine[5],
                                           BindingLayout{6, BindingType::SampledTexture},
                                           combine[6],
                                           combine[7], combine[8]};
                composeLocal = pipeline({.vertex = code(resolveVertex),
                                         .fragment = code(cascades ? "CascadeLocal.ps" : hybrid ? "HybridLocal.ps" : indoor ? "RoomLocal.ps" : patches ? "CacheComposeLocal.ps" : "ProbeComposeLocal.ps"),
                                         .bindings = std::span(litInputs).first(hybrid ? 10 : indoor ? 9 : 7),
                                         .colorFormat = Format::RGBA16Float,
                                         .label = "Resolve surface and local light",
                                         .additionalColors = extra});
            }
            compose = pipeline({.vertex = code(resolveVertex),
                                .fragment = code(cascades ? "CascadeCompose.ps" : hybrid ? "HybridCompose.ps" : indoor ? "Room.ps" : patches || reference ? "CacheCompose.ps" : "ProbeCompose.ps"),
                                .bindings = std::span(combine).first(hybrid ? 9 : indoor ? 8 : 6),
                                .colorFormat = Format::RGBA16Float,
                                .label = "Resolve surface light",
                                .additionalColors = extra});
        }

        void Prepare(const RayScene& architecture, const StreamConfig* world, const Frame& f, unsigned w, unsigned h,
                     const std::shared_ptr<const NGIN::Scene::Landscape>& edits)
        {
            if (recipe != edits)
            {
                recipe = edits;
                rays.reset();
                generation = 0;
                haveHits = false;
            }
            if (!screen || screen->width != w || screen->height != h)
            {
                screen = std::make_unique<CacheScreen>(gpu, w, h, reference || cascades, step, indoor, patches);
                if (audit.device)
                    screen->audit = screen->arena.Keep(gpu.CreateTexture({w, h, Format::RGBA32Float, "Visibility audit", true}));
                scratchAccess = Access::Undefined;
            }
            if (ddgi && !ddgiBounds[3][0])
                ddgiBounds = ProbeAtlas::Fit(architecture, false, 1);
            if (!reference && !cascades && (!patches || hybrid) && !atlas)
                atlas = std::make_unique<ProbeAtlas>(gpu, architecture, world != nullptr, probes, density);
            const std::array<int, 2> cell =
                world ? std::array{int(std::floor(f.eye[0] / 32)), int(std::floor(f.eye[2] / 32))} : std::array{0, 0};
            const auto source = world ? world->occluders : Occluders{};
            const bool chapel = world && world->dynamicArchitecture;
            if (pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                auto data = pending.get();
                if (loading == cell && pendingRecipe == recipe)
                {
                    // Adjacent regions overlap by two cells. Keep compatible
                    // world-space history there instead of flashing the whole
                    // viewport. Camera cuts still invalidate it in Resolve.
                    if (!rays || std::abs(rays->cell[0] - cell[0]) > 1 || std::abs(rays->cell[1] - cell[1]) > 1)
                        generation = 0;
                    rays = std::make_unique<RayRegion>(gpu, data, hardware, cell, chapel);
                    regionChanged = true;
                }
            }
            if (!rays || (f.settle && cell != rays->cell))
            {
                auto data = PrepareRays(architecture, cell, source, hardware, recipe);
                rays = std::make_unique<RayRegion>(gpu, data, hardware, cell, chapel);
                regionChanged = true;
            }
            if (cell != rays->cell && !pending.valid())
            {
                loading = cell;
                pendingRecipe = recipe;
                pending = std::async(std::launch::async, PrepareRays, architecture, cell, source, hardware, pendingRecipe);
            }
        }

        void MoveDoors(const RayScene& architecture, const Occluders& source)
        {
            // Do not publish a background region that used the old door state.
            if (pending.valid())
                pending.get();
            if (rays)
            {
                const auto cell = rays->cell;
                auto data = PrepareRays(architecture, cell, source, hardware, recipe);
                rays = std::make_unique<RayRegion>(gpu, data, hardware, cell, true, rays.get());
                regionChanged = true;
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
                     const Lighting& config, bool still, bool velocity, G::Buffer fullscreen, auto&& finishPass) -> G::Texture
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
            const auto features = unsigned(camera.effects[3]);
            const bool validFilter = !indoor || !((features ^ unsigned(previous.effects[3])) & 48u);
            bool valid = validFilter && !still && !s.first && turn < .035f && camera.sun[3] == previous.sun[3] &&
                         camera.weather == previous.weather && config.lamps == prior.lamps &&
                         config.emission == prior.emission && config.sphereEmitters == prior.sphereEmitters &&
                         config.bounceCache == prior.bounceCache && config.stochasticGather == prior.stochasticGather &&
                         config.rays == prior.rays && config.AdaptivePaths(hardware) == prior.AdaptivePaths(hardware) &&
                         config.history == prior.history && config.adaptiveFilter == prior.adaptiveFilter &&
                         config.settle == prior.settle &&
                         config.guiding == prior.guiding && config.adaptiveDetail == prior.adaptiveDetail &&
                         (!patches || config.leafTransmission == prior.leafTransmission) &&
                         config.bounces == prior.bounces && config.lights == prior.lights && config.view == prior.view;
            for (unsigned i = 0; i < 3; i++)
                valid &= std::abs(camera.eye[i] - previous.eye[i]) < 6 &&
                         std::abs(camera.forward[i] - previous.forward[i]) < .4f;
            if (!valid)
                generation = 0;
            jitter[2] = turn > 0 ? std::clamp(.035f / turn, 3.f, 24.f) : 96.f;
            jitter[2] = std::min(jitter[2], float(config.history));
            jitter[3] = float(config.sphereEmitters);
            // The camera is the only moving transform for architecture.
            // Door edits, relighting, still captures and cuts clear reuse.
            const bool stable = indoor && !hybrid && (features & 16u);
            const bool reproject = indoor && generation && !still && !turn && !regionChanged &&
                                   !(features & 64u) &&
                                   config.adaptiveFilter && config.history >= 8 &&
                                   (config.view == LightingView::Surface || config.view == LightingView::Indirect);
            const bool retrace = indoor && config.repair && generation && !regionChanged &&
                                 (config.view == LightingView::Surface || config.view == LightingView::Indirect ||
                                  config.view == LightingView::Missing);
            // eye.w is elapsed time. Only identical spatial samples can
            // bypass reprojection, even for very slow subpixel motion.
            const bool fixed = config.settle && reproject && !hybrid && camera.forward == previous.forward &&
                               camera.right == previous.right && camera.up == previous.up &&
                               camera.eye[0] == previous.eye[0] && camera.eye[1] == previous.eye[1] &&
                               camera.eye[2] == previous.eye[2];
            const auto samples = stationary.Advance(fixed, config.history);
            const Row displacement{camera.eye[0] - previous.eye[0], camera.eye[1] - previous.eye[1],
                                   camera.eye[2] - previous.eye[2], float(unsigned(reproject) | (unsigned(retrace) << 1) |
                                                                      (unsigned(stable) << 2) |
                                                                      (unsigned(stable && (features & 32u)) << 3) |
                                                                      (samples << 4))};
            // The field only follows lighting and geometry. An indoor pan,
            // resize, projection change or camera cut leaves its samples alone.
            const bool shifted = probes && atlas->Track(rays->cell, camera.eye[1]);
            const bool lightingChanged =
                !generation || regionChanged || camera.sun != previous.sun ||
                 camera.weather[0] != previous.weather[0] || config.lights != prior.lights ||
                 config.sphereEmitters != prior.sphereEmitters || config.lamps != prior.lamps ||
                 config.emission != prior.emission || config.bounces != prior.bounces ||
                 config.probeRays != prior.probeRays;
            const bool refresh = probes && (!atlas->ready || shifted || lightingChanged);
            const auto oldCamera = previous;
            previous = camera;
            prior = config;
            const auto paths = still ? config.StillPaths(hardware) : config.rays;
            auto field = atlas ? atlas->field : ddgiBounds;
            field[0][3] = config.hybridDetail;
            field[1][3] = float(config.probeRays);
            const bool reuse = patches && !still && config.ReuseBounces();
            const bool local = !reference && config.tracedLocal &&
                (config.view == LightingView::Surface || config.view == LightingView::Direct) &&
                (config.sphereEmitters ? config.emission : config.lamps) > 0 &&
                std::ranges::any_of(config.lights,
                                    [&](const LocalLight& light)
                                    {
                                        return (config.sphereEmitters ? light.radius : light.range) > 0 &&
                                               std::ranges::max(light.intensity) > 0;
                                    });
            const bool interleave =
                local && step == 2 && config.interleave && !still && s.height >= 1080 && config.rays <= 4;
            CacheConstants data{
                camera,
                {capacity, generation, paths, config.bounces},
                {config.lamps, config.emission, float(config.view), float(rays->nodes)},
                jitter,
                rays->grid,
                config.lights,
                {reuse ? capacity / 2 : 0u, unsigned(config.stochasticGather),
                 unsigned(!haveHits || regionChanged || turn > 0), still ? 0u : config.WarmupPaths(hardware)},
                {unsigned(!still && config.AdaptivePaths(hardware)), config.history, unsigned(config.adaptiveFilter),
                 unsigned(config.guiding && !reference) | (unsigned(config.adaptiveDetail && !reference) << 1) |
                     (unsigned(turn > 0 || regionChanged) << 2) | (unsigned(interleave) << 3) |
                     (unsigned(step == 4) << 4) | (unsigned(local) << 5) | (unsigned(!config.tracedLocal) << 6)},
                {displacement, oldCamera.forward, oldCamera.right, oldCamera.up}, field};
            if (probes)
                fieldAge = refresh ? 0u : std::min(fieldAge + 1, 96u);
            data.cascade[7] = {float(regionChanged), float(config.giDiagnostic), float(fieldAge), config.leafTransmission};
            if (ddgi)
                ddgi->Prepare({camera.eye, camera.forward, camera.right, camera.up, {field[0], field[1]}},
                              {config.probeLevels, config.probeBudget, config.probeRays, config.giDiagnostic,
                               config.probeRelocate, config.probeClassify, config.probeDirectional,
                               config.probeScroll, config.probeRefine}, data.cascade, lightingChanged, still);
            if (splitRC)
                splitRC->Prepare(data.cascade, config.splitRays, config.bounces, config.giDiagnostic, config.splitContact);
            // A still may be used to settle streamed geometry before live
            // capture. Its higher path count must never seed the live cache.
            if (!still)
                ++generation;
            regionChanged = false;
            haveHits = reuse;
            slot.illumination.Update(slot.arena, cmd, std::as_bytes(std::span(&data, 1)), sizeof(data));
            auto uniforms = slot.illumination.gpu;
            Check(cmd.Barrier(uniforms, Access::VertexRead, Access::ComputeRead));
            Check(cmd.Barrier(target.depth, Access::DepthWrite, Access::ComputeRead));
            Check(cmd.Barrier(s.normal, Access::ColorAttachment, Access::ComputeRead));
            Check(cmd.Barrier(s.diffuse, Access::ColorAttachment, Access::FragmentRead));
            const Binding args{uniforms}, depth{target.depth}, normal{s.normal};
            const auto span = 8 * step;
            const auto x = (s.width + span - 1) / span, y = (s.height + span - 1) / span;
            if (atlas)
            {
                if (refresh)
                {
                    Check(cmd.Barrier(atlas->texture, atlas->ready ? Access::FragmentRead : Access::Undefined,
                                      Access::ComputeWrite));
                    Check(cmd.Bind(integrateProbes, std::array{args, Binding{rays->hits}, Binding{rays->trace},
                                                        Binding{atlas->texture}, Binding{rays->canopy}}));
                    Check(cmd.Dispatch(atlas->columns, atlas->layers));
                    Check(cmd.Barrier(atlas->texture, Access::ComputeWrite, Access::FragmentRead));
                }
                else if (!atlas->ready)
                    Check(cmd.Barrier(atlas->texture, Access::Undefined, Access::FragmentRead));
                if (audit.device)
                {
                    Check(cmd.Barrier(atlas->texture, Access::FragmentRead, Access::ComputeRead));
                    Check(cmd.Barrier(s.audit, s.first ? Access::Undefined : Access::FragmentRead, Access::ComputeWrite));
                    std::array bindings{args, depth, normal, Binding{atlas->texture}, Binding{rays->trace},
                                        Binding{s.audit}, Binding{rays->hits}};
                    Check(cmd.Bind(audit, std::span(bindings).first(hardware ? 6 : 7)));
                    Check(cmd.Dispatch((s.width + 7) / 8, (s.height + 7) / 8));
                    Check(cmd.Barrier(s.audit, Access::ComputeWrite, Access::FragmentRead));
                    Check(cmd.Barrier(atlas->texture, Access::ComputeRead, Access::FragmentRead));
                }
                atlas->ready = true;
            }
            if (patches || reference || cascades)
                Check(cmd.Barrier(s.irradiance, s.first ? Access::Undefined : Access::FragmentRead, Access::ComputeWrite));
            const Indirect::CascadeInputs receivers{s.width, s.height, target.depth, s.normal, s.irradiance,
                                                  rays->hits, rays->canopy, rays->trace};
            if (ddgi)
            {
                auto& work = slot.ddgiSchedule;
                if (!ddgi->selected.empty())
                    work.Update(slot.arena, cmd, std::as_bytes(std::span(ddgi->selected)), sizeof(unsigned));
                Indirect::ContactInputs detail{};
                if ((features >> 7) >= 2 && !config.giDiagnostic)
                {
                    const bool first = !s.contact.device;
                    if (first)
                        s.contact = s.arena.Keep(gpu.CreateTexture({(s.width+1)/2, (s.height+1)/2, Format::RGBA32Float,
                                                                   "Local GI and coverage", true}));
                    detail = {target.hdr, s.diffuse, s.contact, first};
                }
                ddgi->Record(cmd, uniforms, receivers, work.gpu, detail, finishPass);
            }
            else if (splitRC)
                splitRC->Record(cmd, uniforms, receivers, config.quarterResolution, finishPass);
            else if (reference)
            {
                Check(cmd.Bind(estimate, std::array{args, depth, normal, Binding{rays->hits}, Binding{rays->trace},
                                                    Binding{s.irradiance}, Binding{rays->canopy}}));
                Check(cmd.Dispatch((s.width + 7) / 8, (s.height + 7) / 8));
            }
            else if (patches)
            {
                const auto old = history[frame % 2], next = history[1 - frame % 2];
                if (!frame)
                    Check(cmd.Barrier(old, Access::Undefined, Access::ComputeRead));
                Check(cmd.Barrier(next, frame ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                Check(cmd.Barrier(owners, frame ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                if (!frame)
                    Check(cmd.Barrier(hits, Access::Undefined, Access::ComputeRead));
                Check(cmd.Barrier(proposals, frame ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                Check(cmd.Barrier(winners, frame ? Access::ComputeRead : Access::Undefined, Access::ComputeWrite));
                Check(cmd.Bind(clear, std::array{Binding{owners}, Binding{winners}}));
                Check(cmd.Dispatch(capacity / 64));
                Check(cmd.Barrier(winners, Access::ComputeWrite, Access::ComputeWrite));
                Check(cmd.Barrier(owners, Access::ComputeWrite, Access::ComputeWrite));
                Check(cmd.Bind(keys, std::array{args, depth, normal, Binding{owners}}));
                Check(cmd.Dispatch(x, y));
                Check(cmd.Barrier(owners, Access::ComputeWrite, Access::ComputeWrite));
                Check(cmd.Bind(place, std::array{args, depth, normal, Binding{owners}}));
                Check(cmd.Dispatch(x, y));
                Check(cmd.Barrier(owners, Access::ComputeWrite, Access::ComputeRead));
                Check(cmd.Bind(estimate, std::array{args, depth, normal, Binding{owners}, Binding{old}, Binding{next},
                                                    Binding{rays->hits}, Binding{rays->trace}, Binding{hits},
                                                    Binding{winners}, Binding{proposals}, Binding{rays->canopy}}));
                Check(cmd.Dispatch(capacity / 64));
                Check(cmd.Barrier(next, Access::ComputeWrite, Access::ComputeRead));
                Check(cmd.Barrier(proposals, Access::ComputeWrite, Access::ComputeRead));
                Check(cmd.Barrier(winners, Access::ComputeWrite, Access::ComputeRead));
                if (reuse)
                {
                    Check(cmd.Barrier(hits, Access::ComputeRead, Access::ComputeWrite));
                    Check(cmd.Bind(updateHits, std::array{args, Binding{winners}, Binding{proposals}, Binding{hits}}));
                    Check(cmd.Dispatch(capacity / 128));
                    Check(cmd.Barrier(hits, Access::ComputeWrite, Access::ComputeRead));
                }
                Check(cmd.Bind(gather, std::array{args, depth, normal, Binding{next}, Binding{s.irradiance}}));
                Check(cmd.Dispatch(x, y));
                if (config.view != LightingView::Patches)
                {
                    Check(cmd.Barrier(s.irradiance, Access::ComputeWrite, Access::ComputeRead));
                    Check(cmd.Barrier(s.scratch, scratchAccess, Access::ComputeWrite));
                    Check(cmd.Bind(filter, std::array{args, depth, normal, Binding{s.irradiance}, Binding{s.scratch}}));
                    Check(cmd.Dispatch(x, y));
                    Check(cmd.Barrier(s.scratch, Access::ComputeWrite, Access::ComputeRead));
                    Check(cmd.Barrier(s.irradiance, Access::ComputeRead, Access::ComputeWrite));
                    Check(cmd.Bind(wide, std::array{args, depth, normal, Binding{s.scratch}, Binding{s.irradiance}}));
                    Check(cmd.Dispatch(x, y));
                    scratchAccess = Access::ComputeRead;
                }
            }
            if (patches || reference || cascades)
                Check(cmd.Barrier(s.irradiance, Access::ComputeWrite, Access::FragmentRead));
            if (local)
            {
                // Reuse the patch filter scratch space. Other modes only
                // allocate a single plane, on demand for traced lights.
                if (!s.scratch.device)
                    s.scratch = s.arena.Keep(gpu.CreateTexture({(s.width + step - 1) / step,
                                                               (s.height + step - 1) / step, Format::RGBA32Float,
                                                               "Traced local light", true}));
                Check(cmd.Barrier(s.scratch, scratchAccess, Access::ComputeWrite));
                const std::array directInputs{
                    args, depth, normal, Binding{rays->trace}, Binding{s.scratch}, Binding{rays->canopy}, Binding{rays->hits}};
                Check(cmd.Bind(directLocal, std::span(directInputs).first(hardware ? 6 : 7)));
                Check(cmd.Dispatch(interleave ? (x + 1) / 2 : x, y));
                scratchAccess = Access::ComputeWrite;
            }
            if (retrace)
            {
                // A previous miss only schedules work. All rays use the
                // current full-resolution receiver. The second scratch
                // plane is free after the spatial filter.
                Check(cmd.Barrier(s.oldLight, Access::FragmentRead, Access::ComputeRead));
                Check(cmd.Barrier(s.scratch, scratchAccess, Access::ComputeWrite));
                Check(cmd.Bind(repair, std::array{args, depth, normal, Binding{s.oldLight}, Binding{rays->hits},
                                                  Binding{rays->trace}, Binding{s.scratch}, Binding{rays->canopy}}));
                Check(cmd.Dispatch(x, y));
                Check(cmd.Barrier(s.oldLight, Access::ComputeRead, Access::FragmentRead));
                scratchAccess = Access::ComputeWrite;
            }
            if (local || retrace)
            {
                Check(cmd.Barrier(s.scratch, Access::ComputeWrite, Access::FragmentRead));
                scratchAccess = Access::FragmentRead;
            }
            Check(cmd.Barrier(s.normal, Access::ComputeRead, Access::FragmentRead));
            Check(cmd.Barrier(target.depth, Access::ComputeRead, Access::FragmentRead));
            Check(cmd.Barrier(uniforms, Access::ComputeRead, Access::VertexRead));
            Check(cmd.Barrier(s.lit, s.first ? Access::Undefined : Access::FragmentRead, Access::ColorAttachment));
            if (indoor)
            {
                if (s.first)
                {
                    Check(cmd.Barrier(s.oldNormal, Access::Undefined, Access::FragmentRead));
                    Check(cmd.Barrier(s.oldLight, Access::Undefined, Access::FragmentRead));
                }
                Check(cmd.Barrier(s.newLight, s.first ? Access::Undefined : Access::FragmentRead, Access::ColorAttachment));
                Check(cmd.BeginAttachments(std::array{G::ColorAttachment{s.lit}, G::ColorAttachment{s.newLight}}));
            }
            else
                Check(cmd.BeginRendering(s.lit));
            std::array inputs{args, depth, normal, Binding{s.diffuse}, Binding{target.hdr},
                              Binding{atlas && !hybrid ? atlas->texture : s.irradiance}, Binding{s.scratch},
                              Binding{s.oldLight}, Binding{s.oldNormal}, Binding{}};
            const bool useScratch = local || retrace;
            if (!useScratch && indoor)
            {
                inputs[6] = Binding{s.oldLight};
                inputs[7] = Binding{s.oldNormal};
            }
            auto count = (useScratch ? 7 : 6) + (indoor ? 2 : 0);
            if (hybrid)
                inputs[count++] = Binding{audit.device ? s.audit : atlas->texture};
            Check(cmd.Bind(useScratch ? composeLocal : compose, std::span(inputs).first(count)));
            Check(cmd.SetIndexBuffer(fullscreen));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            Check(cmd.Barrier(s.lit, Access::ColorAttachment, Access::FragmentRead));
            if (indoor)
            {
                Check(cmd.Barrier(s.newLight, Access::ColorAttachment, Access::FragmentRead));
                std::swap(s.oldLight, s.newLight);
                std::swap(s.oldNormal, s.normal);
            }
            s.first = false;
            ++frame;
            return s.lit;
        }
    };
} // namespace
