// Bind the shared light grid only on passes that use it. Keeping separate
// shader variants also leaves the ordinary landscape shaders' register use
// unchanged when there are no local lights.
namespace
{
    using NGIN::Renderer::LocalMode;
    using NGIN::Renderer::IndirectMode;
    using NGIN::Renderer::Antialias;
    using SceneLight = NGIN::Scene::Light;

    auto Fixtures(const Lighting& lighting) -> std::array<SceneLight, 4>
    {
        std::array<SceneLight, 4> result{};
        for (unsigned i = 0; i < result.size(); ++i)
        {
            const auto& source = lighting.lights[i];
            auto& light = result[i];
            light.id = i + 1;
            light.color = source.intensity;
            light.position = source.position;
            light.radius = source.radius;
            light.range = lighting.sphereEmitters ? 32.f : source.range;
            light.enabled = light.range > 0 && std::ranges::max(light.color) > 0;
            if (!light.enabled)
                light.range = std::max(1.f, light.radius);
            light.shadow = light.enabled;
            // The analytic lamp path stores intensity/pi, whereas a globe
            // stores emitted radiance. Convert the globe by its projected area.
            light.intensity = std::numbers::pi_v<float> *
                              (lighting.sphereEmitters ? lighting.emission * light.radius * light.radius
                                                       : lighting.lamps);
        }
        return result;
    }

    auto TransportLights(Lighting lighting, const Weather& weather) -> Lighting
    {
        lighting.tracedLocal = weather.localMode == LocalMode::Traced;
        if (lighting.indirect == IndirectMode::Off)
            lighting.view = lighting.tracedLocal ? LightingView::Direct : LightingView::Ambient;
        if (weather.localMode == LocalMode::Off)
            lighting.lights = {};
        else if (!weather.localLights.empty())
        {
            // The existing incident-light estimator has four isotropic slots.
            // Clustered direct light keeps every point and spot in scene order.
            lighting.lights = {};
            lighting.sphereEmitters = false;
            lighting.lamps = 1;
            unsigned used = 0;
            for (const auto& source : weather.localLights)
            {
                if (!source.enabled || source.intensity <= 0 || source.spot)
                    continue;
                auto& lamp = lighting.lights[used++];
                lamp.position = source.position;
                lamp.range = source.range;
                lamp.radius = source.radius;
                for (unsigned k = 0; k < 3; ++k)
                    lamp.intensity[k] = source.color[k] * source.intensity / std::numbers::pi_v<float>;
                if (used == lighting.lights.size())
                    break;
            }
        }
        return lighting;
    }

    struct ClusteredPass
    {
        enum class Surface
        {
            Object,
            Tile,
            Grass,
            MeshTile
        };
        Storage arena;
        NGIN::Renderer::Lighting grid;
        NGIN::Renderer::LightBindings bindings{};
        std::array<std::array<G::Pipeline, 3>, 4> pipelines{};
        std::shared_ptr<const NGIN::Scene::Landscape> recipe;
        using Cell = std::array<int, 2>;
        std::set<Cell> cells;
        bool geometry{};

        explicit ClusteredPass(G::Device& device) : arena(device), grid(device) {}

        // Rebuild caster geometry only when a light crosses into a different
        // group of tiles or the landscape changes. Architecture stays at full
        // precision, including the chapel doors. Lamp shells would shadow the
        // light at their centre, so omit them as well as porous leaf cards.
        void Casters(const RayScene& architecture, const StreamSettings* world,
                     std::shared_ptr<const NGIN::Scene::Landscape> edits, std::span<const SceneLight> lights,
                     unsigned budget)
        {
            std::set<Cell> requested;
            unsigned count = 0;
            for (const auto& light : lights)
            {
                if (count == budget)
                    break;
                if (!light.enabled || light.intensity <= 0 || !light.shadow)
                    continue;
                ++count;
                if (!world)
                    continue;
                // Bound CPU work to at most nine 32 m cells per shadow slot.
                const float extent = std::min(31.f, light.range + 3.f);
                const auto cell = [](float p) { return int(std::floor(p / 32)); };
                const auto& p = light.position;
                for (int z = cell(p[2] - extent); z <= cell(p[2] + extent); ++z)
                    for (int x = cell(p[0] - extent); x <= cell(p[0] + extent); ++x)
                        requested.insert({x, z});
            }
            if (!count)
            {
                if (geometry)
                    grid.SetGeometry({});
                geometry = false;
                return;
            }
            if (geometry && requested == cells && recipe == edits)
                return;
            std::vector<Point> vertices;
            vertices.reserve(architecture.triangles.size() * 3);
            for (const auto& t : architecture.triangles)
            {
                if (t.emissive)
                    continue;
                vertices.push_back(t.a);
                for (const auto& edge : {t.edge1, t.edge2})
                    vertices.push_back({t.a[0] + edge[0], t.a[1] + edge[1], t.a[2] + edge[2]});
            }
            for (const auto& [x, z] : requested)
            {
                // Use the stable terrain and trunk proxies from the GI scene.
                // Exclude the river and cutouts from the opaque atlas.
                const Meadow::Tile tile{x * 32.f, z * 32.f, 32, 1};
                Geometry land;
                BuildBasin(tile, land, nullptr, world->chapel, edits.get());
                CanopyGrid empty;
                auto& bark = land.models.emplace_back();
                BuildCanopyProxy(tile, &bark, empty, world->size == LandscapeSize::Stress, world->chapel, edits.get());
                for (const auto& model : land.models)
                {
                    if (model.id == 117)
                        continue;
                    for (auto index : model.indices)
                    {
                        const auto& p = model.vertices[index];
                        vertices.push_back({p.x, p.y, p.z});
                    }
                }
            }
            grid.SetGeometry(vertices);
            geometry = true;
            cells = std::move(requested);
            recipe = std::move(edits);
        }

        void Prepare(G::CommandRecorder& cmd, const Camera& camera, std::span<const SceneLight> lights,
                     const Weather& weather, unsigned slot)
        {
            const auto xyz = [](Row v) { return Vec{v[0], v[1], v[2]}; };
            NGIN::Renderer::LightView view{xyz(camera.eye), xyz(camera.forward), xyz(camera.right), xyz(camera.up),
                                           camera.forward[3], camera.right[3], weather.localShadowSize,
                                           weather.softLocalShadows};
            bindings = grid.Prepare(cmd, lights, view, slot, weather.localShadowBudget);
        }

        template <std::size_t N>
        void Bind(G::CommandRecorder& cmd, Surface surface, bool motion, bool gi,
                  const std::array<BindingLayout, N>& layout, const std::array<Binding, N>& resources)
        {
            const bool mesh = surface == Surface::MeshTile;
            // The page mesh buffer is the final binding in the terrain layout.
            const auto count = N - (surface == Surface::Tile ? 1 : 0);
            const unsigned pass = gi ? 2 : motion ? 1 : 0;
            auto& pipeline = pipelines[unsigned(surface)][pass];
            if (!pipeline.device)
            {
                const auto index = mesh ? unsigned(Surface::Tile) : unsigned(surface);
                constexpr const char* vertex[]{"Meadow.vs", "Tile.vs", "Field.vs"};
                constexpr const char* fragment[][3]{
                    {"ClusterMeadow.ps", "ClusterStoneMotion.ps", "ClusterStoneGI.ps"},
                    {"ClusterTile.ps", "ClusterTileMotion.ps", "ClusterGroundGI.ps"},
                    {"ClusterField.ps", "ClusterFieldMotion.ps", "ClusterGrassGI.ps"}};
                auto code = [&](std::string_view name) {
                    return SC::FindShader(name, SC::FormatFor(arena.device.Info().api));
                };
                std::array<BindingLayout, N + 2> inputs{};
                std::copy_n(layout.begin(), count, inputs.begin());
                inputs[count] = {43, BindingType::SampledTexture};
                inputs[count + 1] = {44, BindingType::SampledTexture};
                G::PipelineDesc desc{.fragment = code(fragment[index][pass]),
                                     .bindings = std::span(inputs).first(count + 2),
                                     .colorFormat = Format::RGBA16Float,
                                     .label = "Meadow clustered forward",
                                     .depth = G::DepthMode::GreaterEqual,
                                     .additionalColors = std::span(ReceiverTargets).first(gi ? 3 : motion ? 1 : 0)};
                if (mesh)
                    desc.mesh = code("Tile.ms");
                else
                    desc.vertex = code(vertex[index]);
                Check(SC::ValidatePipeline(desc, arena.device.Info().api));
                pipeline = arena.Keep(arena.device.CreatePipeline(desc));
            }
            std::array<Binding, N + 2> args{};
            std::copy_n(resources.begin(), count, args.begin());
            args[count] = Binding{bindings.lights};
            args[count + 1] = Binding{bindings.atlas};
            Check(cmd.Bind(pipeline, std::span(args).first(count + 2)));
        }
    };
} // namespace
