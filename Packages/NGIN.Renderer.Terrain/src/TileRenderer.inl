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

        auto Visible(const Camera& c, Pass pass) const -> bool
        {
            Vec delta{center[0] - c.eye[0], center[1] - c.eye[1], center[2] - c.eye[2]};
            if (pass != Pass::Direct && pass != Pass::Mirror)
            {
                const auto reach = pass == Pass::Wide ? c.cascades[2]
                                   : pass == Pass::Detail ? c.cascades[3] : c.shadow[3];
                const auto range = pass == Pass::Wide ? 5 * reach : c.cascades[1];
                // Project the wind-expanded box onto the three light axes.
                // Include a texel of guard space for snapping the centre.
                const auto intersects = [&](Row axis, float span) {
                    for (int i = 0; i < 3; ++i)
                        span += std::abs(axis[i]) * half[i];
                    return std::abs(Dot(delta, axis)) <= span;
                };
                if (!intersects(c.sun, .5f * range))
                    return false;
                const auto r = Unit({c.sun[2], 0, -c.sun[0]});
                const Row up{c.sun[1] * r[2], c.sun[2] * r[0] - c.sun[0] * r[2], -c.sun[1] * r[0], 0};
                const auto extent = reach + 2 * reach / std::min(c.resolution[3], 2048.f);
                return intersects({r[0], 0, r[2], 0}, extent) && intersects(up, extent);
            }
            if (pass == Pass::Mirror)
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
        G::Texture motion, diagnostic{};
        std::array<G::Texture, 2> history{};
        unsigned width, height, frame{};
        Camera previous{};
        Row jitter{};

        TemporalView(G::Device& device, unsigned w, unsigned h, bool inspect) : arena(device), width(w), height(h)
        {
            if (inspect)
                diagnostic = arena.Keep(device.CreateTexture({w, h, Format::RGBA8, "Basin history inspection"}));
            motion = arena.Keep(device.CreateTexture({w, h, Format::RGBA16Float, "Basin motion vectors"}));
            for (auto& image : history)
                image = arena.Keep(device.CreateTexture({w, h, Format::RGBA16Float, "Basin temporal history"}));
        }

        void SetCamera(const Camera& c, std::vector<Row>& masks, const StreamConfig& settings)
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
            masks[5] = {jitter[0], jitter[1], float(settings.reactive), float(settings.historyView)};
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
            if (diagnostic.device)
            {
                Check(cmd.Barrier(diagnostic, frame ? Access::FragmentRead : Access::Undefined, Access::ColorAttachment));
                Check(cmd.BeginAttachments(std::array{G::ColorAttachment{next}, G::ColorAttachment{diagnostic}}));
            }
            else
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
            if (diagnostic.device)
            {
                Check(cmd.Barrier(diagnostic, Access::ColorAttachment, Access::FragmentRead));
                return diagnostic;
            }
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
        StreamConfig settings;
        std::unique_ptr<TileProvider> stream;
        StreamStats stats;
        Camera camera{};
        std::vector<Row> masks;
        struct PageDraw
        {
            const LandscapePage* page;
            float distance2;
        };
        std::vector<PageDraw> draws;
        std::array<StreamEye, 2> views{};
        unsigned viewCount{1};
        bool first{true}, settling{}, refresh{};
        float previous{}, delta{};
        bool cull{true};

        static constexpr BindingLayout vertices{1, BindingType::ReadBuffer, sizeof(TileVertex)};
        static constexpr BindingLayout fades{2, BindingType::ReadBuffer, sizeof(Row)};
        static constexpr BindingLayout leaves{12, BindingType::SampledTexture};
        static constexpr std::array shadow{View, vertices, fades, Color, CastBindings[4], LitBindings[5], leaves};
        static constexpr std::array color{View,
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
                                   LitBindings[12],
                                   BindingLayout{15, BindingType::SampledTexture, 0, Surfaces::Count},
                                   BindingLayout{42, BindingType::ReadBuffer, 4}};

        TileRenderer(G::Device& gpu, const std::filesystem::path& kit, StreamConfig config,
                     std::unique_ptr<TileProvider> source, const Model& crownMap, const Model& bladesMap)
            : device(gpu), arena(gpu), settings(std::move(config)), stream(std::move(source)), masks(stream->Capacity() + 6)
        {
            settings.mesh &= SupportsTileMesh(gpu.Info());
            auto code = [&](std::string_view name) { return SC::FindShader(name, SC::FormatFor(gpu.Info().api), SC::TerrainShaders()); };
            auto pipeline = [&](G::PipelineDesc spec) {
                Check(SC::ValidatePipeline(spec, gpu.Info().api, SC::TerrainShaders()));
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
                const std::array debugTarget{G::ColorTarget{Format::RGBA8}};
                filter = pipeline({.vertex = code("Reconstruct.vs"),
                                   .fragment = code(settings.historyView ? "InspectHistory.ps" : "Reconstruct.ps"),
                                   .bindings = inputs,
                                   .colorFormat = Format::RGBA16Float,
                                   .label = "Basin history rejection",
                                   .additionalColors = std::span(debugTarget).first(settings.historyView ? 1 : 0)});
            }
            auto cmd = Check(device.Record(G::Queue::Graphics, "Landscape material kit"));
            field.Init(arena, cmd, code, pipeline, settings.grass);
            crown = Texture(arena, cmd, crownMap.albedo, false, true);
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
                    history = std::make_unique<TemporalView>(device, w, h, settings.historyView != 0);
                history->SetCamera(view, masks, settings);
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
                const auto done = stream->Step(std::span(views).first(viewCount), 0, install, true);
                if (uploads)
                {
                    Check(device.Wait(Check(device.Submit(Check(uploads->Close())))));
                    Check(device.Collect());
                }
                if (done || (first && settings.cold && !frame.settle && !stream->Draws().empty()))
                    break;
                if (std::chrono::steady_clock::now() - start > std::chrono::seconds(60))
                    throw std::runtime_error("Landscape pages did not settle");
                if (!uploads)
                    stream->WaitForPage();
            }
            first = false;
            refresh = false;
        }

        void Update(G::CommandRecorder& cmd, Slot& slot, LightingView lighting)
        {
            if (!settling)
                stream->Step(
                    std::span(views).first(viewCount), delta,
                    [&](const TilePayload& src) { return std::make_unique<LandscapePage>(device, cmd, src); }, false);
            stats = stream->Stats();
            stats.surfaceBytes = surfaces.bytes;
            field.Prepare(cmd, slot, camera, stream->Draws());
            masks[0] = camera.eye;
            // Tile surface flags. Bit 0 isolates direct light. Bit 1
            // supersamples ambiguous leaf cutouts in the camera pass.
            masks[0][3] = float(unsigned(lighting == LightingView::Direct) | (unsigned(settings.leafAA) << 1));
            draws.clear();
            for (const auto& selected : stream->Draws())
            {
                masks[6 + selected.index] = {selected.lower, selected.upper, float(selected.level), selected.error};
                const auto* page = static_cast<const LandscapePage*>(selected.storage);
                float distance2 = 0;
                for (int i = 0; i < 3; ++i)
                {
                    const auto d = std::max(0.f, std::abs(page->center[i] - camera.eye[i]) - page->half[i]);
                    distance2 += d * d;
                }
                draws.push_back({page, distance2});
            }
            // Draw near terrain first to reject hidden fragments before
            // evaluating materials and shadows. LOD masks retain their
            // original indices and disjoint intervals, independent of order.
            std::ranges::sort(draws, {}, &PageDraw::distance2);
            slot.tileMasks.Update(slot.arena, cmd, std::as_bytes(std::span(masks)), sizeof(Row));
        }

        auto Draw(G::CommandRecorder& cmd, const Slot& slot, const Targets& target, Pass pass,
                  ClusteredPass* local) -> std::uint64_t
        {
            const bool main = pass == Pass::Direct;
            const bool shade = !main && pass != Pass::Mirror;
            const auto view = pass == Pass::Wide     ? slot.farCamera.gpu
                              : pass == Pass::Detail ? slot.detailCamera.gpu
                              : pass == Pass::Mirror ? slot.mirrorCamera.gpu
                                                     : slot.camera.gpu;
            const Binding repeat{.filter = G::Filter::Linear,
                                 .sampling = {std::min(4u, std::max(1u, device.Info().maxAnisotropy)), true}};
            std::uint64_t triangles = 0;
            for (const auto& draw : draws)
            {
                const auto& page = *draw.page;
                if (cull && !page.Visible(camera, pass))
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
                                               Binding{target.detail ? target.detailShadow : target.shadow},
                                               Binding{.mipChains = surfaces.maps},
                                               Binding{page.mesh}};
                    const bool clustered = main && page.groups;
                    const auto pipeline = receivers && main ? (clustered ? meshGI : groundGI)
                                          : history && main ? (clustered ? meshMotion : motion)
                                                            : (clustered ? mesh : direct);
                    if (local)
                    {
                        const auto kind = clustered ? ClusteredPass::Surface::MeshTile : ClusteredPass::Surface::Tile;
                        local->Bind(cmd, kind, history && main, receivers && main, color, resources);
                    }
                    else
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
            if (main || pass == Pass::Near || pass == Pass::Detail)
                triangles += field.Draw(cmd, slot, target, grass, pass, bool(history), receivers, stats, local);
            return triangles;
        }
    };
} // namespace
