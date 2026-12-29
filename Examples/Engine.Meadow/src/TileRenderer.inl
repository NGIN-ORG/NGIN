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
        Tile area;
        std::unique_ptr<GrassGrid> grass;

        LandscapePage(G::Device& device, G::CommandRecorder& cmd, const TilePayload& src)
            : storage(device), count(unsigned(src.indices.size())), center(src.center), half(src.half),
              canopy(src.canopy), area(src.area), grass(src.grass ? std::make_unique<GrassGrid>(*src.grass) : nullptr)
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

    // History belongs to the viewport. Never share it between the reflected
    // camera and the direct view, or carry it across a resize or camera cut.
    struct TemporalView
    {
        Storage arena;
        G::Texture motion;
        std::array<G::Texture, 2> history{};
        unsigned width, height, frame{};
        Camera previous{};
        Row jitter{};

        TemporalView(G::Device& device, unsigned w, unsigned h) : arena(device), width(w), height(h)
        {
            motion = arena.Keep(device.CreateTexture({w, h, Format::RGBA16Float, "Basin motion vectors"}));
            for (auto& image : history)
                image = arena.Keep(device.CreateTexture({w, h, Format::RGBA16Float, "Basin temporal history"}));
        }

        void SetCamera(const Camera& c, std::vector<Row>& masks)
        {
            constexpr std::array<std::array<float, 2>, 8> sequence = {{{0, -.166667f},
                                                                       {-.25f, .166667f},
                                                                       {.25f, -.388889f},
                                                                       {-.375f, -.055556f},
                                                                       {.125f, .277778f},
                                                                       {-.125f, -.277778f},
                                                                       {.375f, .055556f},
                                                                       {-.4375f, .388889f}}};
            const auto offset = sequence[frame % sequence.size()];
            const Vec forward{c.forward[0], c.forward[1], c.forward[2]};
            bool valid = frame && std::abs(previous.eye[3] - c.eye[3]) <= .2f &&
                         Dot(forward, previous.forward) > .92f && previous.sun == c.sun &&
                         previous.weather == c.weather && previous.params == c.params;
            for (int i = 0; i < 3; ++i)
                valid &= std::abs(previous.eye[i] - c.eye[i]) < 15.f;
            masks[1] = previous.eye;
            masks[2] = valid ? previous.forward : Row{};
            masks[3] = previous.right;
            masks[4] = previous.up;
            jitter = {2 * offset[0] / width, 2 * offset[1] / height, 0, 0};
            masks[5] = jitter;
            previous = c;
        }

        void Begin(G::CommandRecorder& cmd, const Targets& target)
        {
            Check(cmd.Barrier(motion, frame ? Access::FragmentRead : Access::Undefined, Access::ColorAttachment));
            const std::array attachments{G::ColorAttachment{.target = target.hdr, .preserve = true},
                                         G::ColorAttachment{motion}};
            Check(cmd.BeginAttachments(attachments, {target.depth, 0}));
        }

        auto Resolve(G::CommandRecorder& cmd, const Targets& target, G::Pipeline filter, G::Buffer fullscreen,
                     G::Texture radiance, const Slot& slot) -> G::Texture
        {
            const auto prior = history[frame % 2], next = history[1 - frame % 2];
            Check(cmd.Barrier(motion, Access::ColorAttachment, Access::FragmentRead));
            if (!frame)
            {
                Check(cmd.Barrier(prior, Access::Undefined, Access::ColorAttachment));
                Check(cmd.BeginRendering(prior));
                Check(cmd.EndRendering());
                Check(cmd.Barrier(prior, Access::ColorAttachment, Access::FragmentRead));
            }
            Check(cmd.Barrier(next, frame ? Access::FragmentRead : Access::Undefined, Access::ColorAttachment));
            Check(cmd.BeginRendering(next));
            const std::array resources{Binding{radiance}, Binding{target.depth}, Binding{motion}, Binding{prior},
                                       Binding{.filter = G::Filter::Linear}, Binding{slot.camera.gpu},
                                       Binding{slot.tileMasks.gpu}};
            Check(cmd.Bind(filter, resources));
            Check(cmd.SetIndexBuffer(fullscreen));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            Check(cmd.Barrier(next, Access::ColorAttachment, Access::FragmentRead));
            ++frame;
            return next;
        }
    };

#include "Field.inl"

    struct TileRenderer
    {
        G::Device& device;
        Storage arena;
        G::Pipeline direct{}, caster{}, mesh{}, motion{}, meshMotion{}, filter{};
        G::Pipeline groundGI{}, meshGI{};
        bool receivers{};
        std::unique_ptr<TemporalView> history;
        Chain crown, leaf, grass;
        Surfaces surfaces;
        Field field;
        StreamSettings settings;
        TileStream stream;
        StreamStats stats;
        Camera camera{};
        std::vector<Row> masks;
        std::array<StreamEye, 2> views{};
        unsigned viewCount{1};
        bool first{true}, settling{}, refresh{};
        float previous{}, delta{};
        bool cull{true};

        TileRenderer(G::Device& gpu, const std::filesystem::path& kit, StreamSettings config)
            : device(gpu), arena(gpu), settings(config), stream([&] {
                  settings.mesh &= SupportsTileMesh(gpu.Info());
                  return settings;
              }()),
              masks(stream.Capacity() + 6)
        {
            constexpr BindingLayout vertices{1, BindingType::ReadBuffer, sizeof(TileVertex)};
            constexpr BindingLayout fades{2, BindingType::ReadBuffer, sizeof(Row)};
            constexpr BindingLayout leaves{12, BindingType::SampledTexture};
            constexpr std::array shadow{View, vertices, fades, Color, CastBindings[4], LitBindings[5], leaves};
            constexpr std::array color{View,
                                       vertices,
                                       fades,
                                       Color,
                                       CastBindings[4],
                                       LitBindings[6],
                                       LitBindings[7],
                                       LitBindings[8],
                                       LitBindings[9],
                                       LitBindings[10],
                                       LitBindings[11],
                                       leaves,
                                       BindingLayout{15, BindingType::SampledTexture, 0, Surfaces::Count},
                                       BindingLayout{42, BindingType::ReadBuffer, 4}};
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
                               .bindings = std::span(color).first(color.size() - 1),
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
            groundGI = pipeline({.vertex = code("Tile.vs"),
                                 .fragment = code("GroundGI.ps"),
                                 .bindings = std::span(color).first(color.size() - 1),
                                 .colorFormat = Format::RGBA16Float,
                                 .label = "Landscape GI",
                                 .depth = G::DepthMode::GreaterEqual,
                                 .additionalColors = ReceiverTargets});
            if (settings.mesh)
                meshGI = pipeline({.fragment = code("GroundGI.ps"),
                                   .bindings = color,
                                   .colorFormat = Format::RGBA16Float,
                                   .label = "Mesh landscape GI",
                                   .depth = G::DepthMode::GreaterEqual,
                                   .mesh = code("Tile.ms"),
                                   .additionalColors = ReceiverTargets});
            if (settings.temporal && !settings.authored)
            {
                const std::array extra{G::ColorTarget{Format::RGBA16Float}};
                motion = pipeline({.vertex = code("Tile.vs"),
                                   .fragment = code("TileMotion.ps"),
                                   .bindings = std::span(color).first(color.size() - 1),
                                   .colorFormat = Format::RGBA16Float,
                                   .label = "Landscape indexed motion",
                                   .depth = G::DepthMode::GreaterEqual,
                                   .additionalColors = extra});
                if (settings.mesh)
                    meshMotion = pipeline({.fragment = code("TileMotion.ps"),
                                           .bindings = color,
                                           .colorFormat = Format::RGBA16Float,
                                           .label = "Landscape mesh motion",
                                           .depth = G::DepthMode::GreaterEqual,
                                           .mesh = code("Tile.ms"),
                                           .additionalColors = extra});
                const std::array inputs{BindingLayout{0, BindingType::SampledTexture},
                                        BindingLayout{1, BindingType::SampledTexture},
                                        BindingLayout{2, BindingType::SampledTexture}, Color, CastBindings[4],
                                        BindingLayout{5, BindingType::ReadBuffer, sizeof(Camera)},
                                        BindingLayout{6, BindingType::ReadBuffer, sizeof(Row)}};
                filter = pipeline({.vertex = code("Reconstruct.vs"),
                                   .fragment = code("Reconstruct.ps"),
                                   .bindings = inputs,
                                   .colorFormat = Format::RGBA16Float,
                                   .label = "Basin history rejection"});
            }
            auto trees = TreeKit(kit);
            Model bladesMap;
            GrassMap(bladesMap);
            auto cmd = Check(device.Record(G::Queue::Graphics, "Landscape material kit"));
            field.Init(arena, cmd, code, pipeline, settings.grass);
            crown = Texture(arena, cmd, trees.models.back().albedo, false, true);
            grass = Texture(arena, cmd, bladesMap.albedo, false, true);
            Check(device.Wait(Check(device.Submit(Check(cmd.Close())))));
            surfaces.Load(arena, kit.parent_path(), settings.textureMiB);
            leaf = std::move(surfaces.textures.back());
        }

        void Prepare(const Camera& view, const Frame& frame)
        {
            camera = view;
            cull = frame.weather.cullRegions;
            if (settings.temporal && !settings.authored && !frame.settle && !frame.debug && frame.weather.quality)
            {
                const auto w = unsigned(view.resolution[0] * view.resolution[2]),
                           h = unsigned(view.resolution[1] * view.resolution[2]);
                if (!history || history->width != w || history->height != h)
                    history = std::make_unique<TemporalView>(device, w, h);
                history->SetCamera(view, masks);
            }
            else
            {
                history.reset();
                masks[2] = masks[5] = {};
            }
            views[0] = {frame.eye, view.resolution[1] / (2 * frame.tanHalfFov)};
            viewCount = frame.secondView ? 2 : 1;
            views[1] = {frame.secondEye, views[0].pixelsPerRadian};
            delta = std::max(.004f, std::abs(frame.seconds - previous));
            previous = frame.seconds;
            settling = first || frame.settle || refresh;
            if (!settling)
                return;
            // Settle initial coverage and edited pages in bounded batches.
            // Never display adjacent pages from different terrain recipes.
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
                const auto done = stream.Step(std::span(views).first(viewCount), 0, install, true);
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
            refresh = false;
        }

        void Update(G::CommandRecorder& cmd, Slot& slot)
        {
            if (!settling)
                stream.Step(
                    std::span(views).first(viewCount), delta,
                    [&](const TilePayload& src) { return std::make_unique<LandscapePage>(device, cmd, src); }, false);
            stats = stream.Stats();
            stats.surfaceBytes = surfaces.bytes;
            field.Prepare(cmd, slot, camera, stream.Draws());
            masks[0] = camera.eye;
            for (const auto& selected : stream.Draws())
                masks[6 + selected.index] = {selected.lower, selected.upper, float(selected.level), selected.error};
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
                                               Binding{.mipChain = surfaces.maps[Surfaces::OakLeaf]},
                                               Binding{.mipChain = leaf}};
                    Check(cmd.Bind(caster, resources));
                }
                else
                {
                    const std::array resources{Binding{view},
                                               Binding{page.vertices},
                                               Binding{slot.tileMasks.gpu},
                                               Binding{.mipChain = crown},
                                               repeat,
                                               Binding{target.shadow},
                                               Binding{target.farShadow},
                                               Binding{target.transmittance},
                                               Binding{main && target.mirror ? target.reflection : target.clouds},
                                               Binding{.filter = G::Filter::Linear},
                                               Binding{target.clouds},
                                               Binding{.mipChain = leaf},
                                               Binding{.mipChains = surfaces.maps},
                                               Binding{page.mesh}};
                    const bool clustered = main && page.groups;
                    const auto pipeline = receivers && main ? (clustered ? meshGI : groundGI)
                                          : history && main ? (clustered ? meshMotion : motion)
                                                            : (clustered ? mesh : direct);
                    Check(cmd.Bind(pipeline, std::span(resources).first(resources.size() - (clustered ? 0u : 1u))));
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
            if (main || nearSun)
                triangles += field.Draw(cmd, slot, target, grass, nearSun, bool(history), receivers, stats);
            return triangles;
        }
    };
} // namespace
