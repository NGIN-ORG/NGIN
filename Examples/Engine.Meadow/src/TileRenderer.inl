// Project-local renderer internals, included in Renderer.cpp after the
// existing resource ownership, camera, target and binding definitions.
namespace
{
    struct LandscapePage final : TileStorage
    {
        Storage storage;
        G::Buffer vertices{}, indices{}, mesh{};
        unsigned count{}, groups{};
        Vec center, half;
        CanopyStats canopy;

        LandscapePage(G::Device& device, G::CommandRecorder& cmd, const TilePayload& src)
            : storage(device), count(unsigned(src.indices.size())), center(src.center), half(src.half),
              canopy(src.canopy)
        {
            vertices =
                storage.Upload(cmd, std::as_bytes(std::span(src.vertices)), Access::VertexRead, "Landscape vertices");
            indices =
                storage.Upload(cmd, std::as_bytes(std::span(src.indices)), Access::IndexRead, "Landscape indices");
            if (src.mesh.groups && SupportsTileMesh(device.Info(), src.mesh.groups))
            {
                groups = src.mesh.groups;
                mesh = storage.Upload(cmd, std::as_bytes(std::span(src.mesh.words)), Access::VertexRead,
                                      "Landscape clusters");
            }
        }

        auto Visible(const Camera& c, bool direct, bool nearSun, bool wideSun) const -> bool
        {
            Vec delta{center[0] - c.eye[0], center[1] - c.eye[1], center[2] - c.eye[2]};
            if (nearSun || wideSun)
            {
                const auto radius = std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
                const auto reach = wideSun ? 300.f : c.shadow[3];
                const auto depth = Dot(delta, c.sun);
                const auto extent = 1.42f * reach + radius;
                const auto length2 = delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2];
                return std::abs(depth) < reach * 2.5f + radius && length2 - depth * depth < extent * extent;
            }
            if (!direct)
                delta[1] -= 2 * center[1];
            auto plane = [&](Row axis, float scale, float sign) {
                float extent = 0;
                for (int i = 0; i < 3; ++i)
                {
                    axis[i] = sign * axis[i] + scale * c.forward[i];
                    extent += std::abs(axis[i]) * half[i];
                }
                return Dot(delta, axis) + extent >= 0;
            };
            const auto v = c.forward[3], h = v * c.right[3];
            return plane(c.forward, 0, 1) && plane(c.right, h, -1) && plane(c.right, h, 1) && plane(c.up, v, -1) &&
                   plane(c.up, v, 1);
        }
    };

    struct TileRenderer
    {
        G::Device& device;
        Storage arena;
        G::Pipeline direct{}, caster{}, mesh{};
        Chain crown, leaf, bark, grass;
        StreamSettings settings;
        TileStream stream;
        StreamStats stats;
        Camera camera{};
        std::vector<Row> masks;
        std::array<StreamEye, 2> views{};
        bool first{true}, settling{};
        float previous{}, delta{};
        bool cull{true};

        TileRenderer(G::Device& gpu, const std::filesystem::path& kit, StreamSettings config)
            : device(gpu), arena(gpu), settings(config), stream([&] {
                  settings.mesh &= SupportsTileMesh(gpu.Info());
                  return settings;
              }()),
              masks(stream.Capacity())
        {
            constexpr BindingLayout vertices{1, BindingType::ReadBuffer, sizeof(TileVertex)};
            constexpr BindingLayout fades{2, BindingType::ReadBuffer, sizeof(Row)};
            constexpr BindingLayout leaves{12, BindingType::SampledTexture};
            constexpr BindingLayout blades{13, BindingType::SampledTexture};
            constexpr std::array shadow{View, vertices, fades, Color, CastBindings[4], leaves, blades};
            constexpr std::array color{View,           vertices,        fades,
                                       Color,          CastBindings[4], LitBindings[5],
                                       LitBindings[6], LitBindings[7],  LitBindings[8],
                                       LitBindings[9], LitBindings[10], LitBindings[11],
                                       leaves,         blades,          BindingLayout{14, BindingType::ReadBuffer, 4}};
            auto code = [&](std::string_view name) { return SC::FindShader(name, SC::FormatFor(gpu.Info().api)); };
            auto pipeline = [&](G::PipelineDesc spec) {
                Check(SC::ValidatePipeline(spec, gpu.Info().api));
                return arena.Keep(gpu.CreatePipeline(spec));
            };
            caster = pipeline({.vertex = code("TileShade.vs"),
                               .fragment = code("TileShade.ps"),
                               .bindings = shadow,
                               .colorFormat = Format::NoColor,
                               .label = "Landscape shadows",
                               .depth = G::DepthMode::LessEqual,
                               .maskedDepth = true});
            direct = pipeline({.vertex = code("Tile.vs"),
                               .fragment = code("Tile.ps"),
                               .bindings = std::span(color).first(14),
                               .colorFormat = Format::RGBA16Float,
                               .label = "Landscape indexed",
                               .depth = G::DepthMode::GreaterEqual});
            if (settings.mesh)
                mesh = pipeline({.fragment = code("Tile.ps"),
                                 .bindings = color,
                                 .colorFormat = Format::RGBA16Float,
                                 .label = "Landscape meshlets",
                                 .depth = G::DepthMode::GreaterEqual,
                                 .mesh = code("Tile.ms")});
            auto trees = TreeKit(kit);
            Model bladesMap;
            GrassMap(bladesMap);
            auto cmd = Check(device.Record(G::Queue::Graphics, "Landscape material kit"));
            bark = Texture(arena, cmd, trees.models[0].albedo, false, false);
            leaf = Texture(arena, cmd, trees.models[1].albedo, false, true);
            crown = Texture(arena, cmd, trees.models.back().albedo, false, true);
            grass = Texture(arena, cmd, bladesMap.albedo, false, true);
            Check(device.Wait(Check(device.Submit(Check(cmd.Close())))));
        }

        void Prepare(const Camera& view, const Frame& frame)
        {
            camera = view;
            cull = frame.weather.cullRegions;
            views[0] = {frame.eye, view.resolution[1] / (2 * frame.tanHalfFov)};
            delta = std::abs(frame.seconds - previous);
            previous = frame.seconds;
            settling = first || frame.settle;
            if (!settling)
                return;
            // Do the initial upload in bounded batches. Interactive frame
            // updates below never block on a CPU worker.
            const auto start = std::chrono::steady_clock::now();
            for (;;)
            {
                std::unique_ptr<G::CommandRecorder> uploads;
                auto install = [&](const TilePayload& src) {
                    if (!uploads)
                        uploads = std::make_unique<G::CommandRecorder>(
                            Check(device.Record(G::Queue::Graphics, "Landscape initial pages")));
                    return std::make_unique<LandscapePage>(device, *uploads, src);
                };
                const auto done = stream.Step(std::span(views).first(1), 0, install, true);
                if (uploads)
                {
                    Check(device.Wait(Check(device.Submit(Check(uploads->Close())))));
                    Check(device.Collect());
                }
                if (done || (first && settings.cold && !frame.settle && !stream.Draws().empty()))
                    break;
                if (std::chrono::steady_clock::now() - start > std::chrono::seconds(60))
                    throw std::runtime_error("Landscape pages did not settle");
                if (!uploads)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            first = false;
        }

        void Update(G::CommandRecorder& cmd, Slot& slot)
        {
            if (!settling)
                stream.Step(
                    std::span(views).first(1), delta,
                    [&](const TilePayload& src) { return std::make_unique<LandscapePage>(device, cmd, src); }, false);
            stats = stream.Stats();
            masks[0] = camera.eye;
            for (const auto& selected : stream.Draws())
                masks[selected.index] = {selected.lower, selected.upper, float(selected.level), selected.error};
            slot.tileMasks.Update(slot.arena, cmd, std::as_bytes(std::span(masks)), sizeof(Row));
        }

        auto Draw(G::CommandRecorder& cmd, const Slot& slot, const Targets& target, bool main, bool nearSun,
                  bool wideSun) -> std::uint64_t
        {
            const bool shade = nearSun || wideSun;
            const auto view = wideSun ? slot.farCamera.gpu : main || nearSun ? slot.camera.gpu : slot.mirrorCamera.gpu;
            const Binding repeat{.filter = G::Filter::Linear,
                                 .sampling = {std::min(4u, std::max(1u, device.Info().maxAnisotropy)), true}};
            std::uint64_t triangles = 0;
            for (const auto& selected : stream.Draws())
            {
                const auto& page = static_cast<const LandscapePage&>(*selected.storage);
                if (cull && !page.Visible(camera, main, nearSun, wideSun))
                    continue;
                if (shade)
                {
                    const std::array resources{Binding{view},
                                               Binding{page.vertices},
                                               Binding{slot.tileMasks.gpu},
                                               Binding{.mipChain = crown},
                                               repeat,
                                               Binding{.mipChain = leaf},
                                               Binding{.mipChain = grass}};
                    Check(cmd.Bind(caster, resources));
                }
                else
                {
                    const std::array resources{Binding{view},
                                               Binding{page.vertices},
                                               Binding{slot.tileMasks.gpu},
                                               Binding{.mipChain = crown},
                                               repeat,
                                               Binding{.mipChain = bark},
                                               Binding{target.shadow},
                                               Binding{target.farShadow},
                                               Binding{target.transmittance},
                                               Binding{main && target.mirror ? target.reflection : target.clouds},
                                               Binding{.filter = G::Filter::Linear},
                                               Binding{target.clouds},
                                               Binding{.mipChain = leaf},
                                               Binding{.mipChain = grass},
                                               Binding{page.mesh}};
                    const bool clustered = main && page.groups;
                    Check(cmd.Bind(clustered ? mesh : direct, std::span(resources).first(clustered ? 15 : 14)));
                }
                if (main)
                {
                    ++stats.visible;
                    stats.individual += page.canopy.individual;
                    stats.proxies += page.canopy.proxies;
                    stats.submitted += page.count / 3;
                    stats.meshGroups += page.groups;
                }
                if (main && page.groups)
                    Check(cmd.DispatchMesh(page.groups));
                else
                {
                    Check(cmd.SetIndexBuffer(page.indices));
                    Check(cmd.DrawIndexed({page.count, 1, 0, 0, 0}));
                }
                ++stats.draws;
                triangles += page.count / 3;
            }
            return triangles;
        }
    };
} // namespace
