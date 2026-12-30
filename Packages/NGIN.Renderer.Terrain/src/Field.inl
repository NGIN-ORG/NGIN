// Included beside LandscapePage. The terrain owns the samples. A frame
// carries only those grids touched by visible patches and shadow casters.
struct Field
{
    static constexpr unsigned Bands = 4, Patch = 8;
    G::Pipeline direct{}, temporal{}, shadow{}, receiver{};
    G::Buffer indices{};
    std::array<G::DrawIndexedArguments, Bands> ranges{};
    std::array<std::vector<Row>, Bands> patches;
    std::vector<Row> rows;
    std::array<Row, Bands> bands{};
    float density{};
    std::vector<Row> detailPatches;

    static constexpr std::array layout{View,
                                BindingLayout{1, BindingType::ReadBuffer, sizeof(Row)},
                                BindingLayout{2, BindingType::ReadBuffer, sizeof(Row)},
                                Color,
                                CastBindings[4],
                                LitBindings[6],
                                LitBindings[7],
                                LitBindings[8],
                                LitBindings[10],
                                LitBindings[12]};

    void Init(Storage& arena, G::CommandRecorder& cmd, auto code, auto pipeline, float amount)
    {
        density = amount;
        if (!density)
            return;
        direct = pipeline({.vertex = code("Field.vs"),
                           .fragment = code("Field.ps"),
                           .bindings = layout,
                           .colorFormat = Format::RGBA16Float,
                           .label = "Meadow grass",
                           .depth = G::DepthMode::GreaterEqual});
        const std::array extra{G::ColorTarget{Format::RGBA16Float}};
        receiver = pipeline({.vertex = code("Field.vs"),
                             .fragment = code("GrassGI.ps"),
                             .bindings = layout,
                             .colorFormat = Format::RGBA16Float,
                             .label = "Grass GI",
                             .depth = G::DepthMode::GreaterEqual,
                             .additionalColors = ReceiverTargets});
        temporal = pipeline({.vertex = code("Field.vs"),
                             .fragment = code("FieldMotion.ps"),
                             .bindings = layout,
                             .colorFormat = Format::RGBA16Float,
                             .label = "Meadow grass motion",
                             .depth = G::DepthMode::GreaterEqual,
                             .additionalColors = extra});
        shadow = pipeline({.vertex = code("FieldShade.vs"),
                           .fragment = code("FieldShade.ps"),
                           .bindings = std::span(layout).first(5),
                           .colorFormat = Format::NoColor,
                           .label = "Meadow grass shadows",
                           .depth = G::DepthMode::LessEqual,
                           .maskedDepth = true});
        // Group zero uses two tapering segments ending in a point. Groups
        // one and two use masked tufts. The shadow group shares group one's
        // anchors, since the near cascade cannot resolve a single blade.
        std::vector<unsigned> words;
        constexpr float across[]{136, 29, 12, 29};
        constexpr float reach[]{22, 70, 165, 48};
        for (unsigned b = 0; b < Bands; ++b)
        {
            auto side = std::max(1u, unsigned(std::round(across[b] * std::sqrt(density))));
            bands[b] = {0, float(side), reach[b], density};
            auto& args = ranges[b];
            args.firstIndex = unsigned(words.size());
            for (unsigned k = 0; k < side * side; ++k)
            {
                const auto i = (b << 20) + k * (b ? 4 : 5);
                words.insert(words.end(), {i, i + 1, i + 2, i + 1, i + 3, i + 2});
                if (!b)
                    words.insert(words.end(), {i + 2, i + 3, i + 4});
            }
            args.indexCount = unsigned(words.size()) - args.firstIndex;
        }
        indices = arena.Upload(cmd, std::as_bytes(std::span(words)), Access::IndexRead, "Grass templates");
    }

    void Prepare(G::CommandRecorder& cmd, Slot& slot, const Camera& camera, std::span<const TileView> selected)
    {
        if (!density)
            return;
        rows.resize(Bands);
        detailPatches.clear();
        for (auto& batch : patches)
            batch.clear();
        for (const auto& part : selected)
        {
            const auto& page = static_cast<const LandscapePage&>(*part.storage);
            if (!page.grass)
                continue;
            const auto& t = page.area;
            const unsigned step = 1u << t.level;
            const auto& grid = page.grass->samples;
            unsigned header = 0;
            for (unsigned z = 0; z < 32; z += Patch / step)
                for (unsigned x = 0; x < 32; x += Patch / step)
                {
                    const float px = t.x + x * step, pz = t.z + z * step;
                    const float dx = px + 4 - camera.eye[0], dz = pz + 4 - camera.eye[2];
                    const auto farEdge = bands[2][2] + 7.f;
                    if (dx * dx + dz * dz > farEdge * farEdge)
                        continue;
                    float lo = grid[z][x].height, hi = lo, cover = 0;
                    for (unsigned j = z; j <= z + Patch / step; ++j)
                        for (unsigned i = x; i <= x + Patch / step; ++i)
                        {
                            const auto& s = grid[j][i];
                            lo = std::min(lo, s.height);
                            hi = std::max(hi, s.height);
                            cover = std::max(cover, s.density);
                        }
                    if (cover < .001f)
                        continue;
                    const float dy = (hi + lo) * .5f - camera.eye[1];
                    const float dy0 = std::max(0.f, std::abs(dy) - (hi - lo) * .5f);
                    const float distance = std::sqrt(dx * dx + dz * dz + dy0 * dy0);
                    const float nearest = distance - 7.f;
                    if (nearest >= bands[2][2])
                        continue;
                    Vec delta{dx, dy, dz};
                    const float radius = 7 + (hi - lo) * .5f;
                    const float depth = Dot(delta, camera.forward);
                    const float v = camera.forward[3], h = v * camera.right[3];
                    const bool visible = depth >= -radius &&
                                         std::abs(Dot(delta, camera.right)) <= h * depth + radius * (1 + h) &&
                                         std::abs(Dot(delta, camera.up)) <= v * depth + radius * (1 + v);
                    if (!visible && nearest >= bands[3][2])
                        continue;
                    if (!header)
                    {
                        header = unsigned(rows.size());
                        rows.push_back({t.x, t.z, float(step), float(part.index)});
                        // Pack two adjacent height/density pairs into one float4.
                        static_assert(sizeof(GrassGrid) == 33 * 33 * 2 * sizeof(float));
                        rows.resize(rows.size() + (33 * 33 + 1) / 2);
                        std::memcpy(rows.data() + header + 1, page.grass.get(), sizeof(GrassGrid));
                    }
                    Row patch{px, pz, float(header), distance};
                    if (visible)
                    {
                        if (nearest < bands[0][2])
                            patches[0].push_back(patch);
                        if (nearest < bands[1][2])
                            patches[1].push_back(patch);
                        if (distance + radius > 26)
                            patches[2].push_back(patch);
                    }
                    if (nearest < bands[3][2])
                    {
                        // Draw just the prefix of this batch in the tighter shadow map.
                        const float reach = 1.42f * camera.cascades[3] + radius;
                        const float sun = Dot(delta, camera.sun);
                        if (camera.cascades[3] && dx * dx + dy * dy + dz * dz - sun * sun < reach * reach)
                            detailPatches.push_back(patch);
                        else
                            patches[3].push_back(patch);
                    }
                }
        }
        for (unsigned b = 0; b < Bands; ++b)
        {
            auto& batch = patches[b];
            std::sort(batch.begin(), batch.end(), [](auto& a, auto& b) { return a[3] < b[3]; });
            if (b == 3)
                batch.insert(batch.begin(), detailPatches.begin(), detailPatches.end());
            rows[b] = bands[b];
            rows[b][0] = float(rows.size());
            ranges[b].instanceCount = unsigned(batch.size());
            rows.insert(rows.end(), batch.begin(), batch.end());
        }
        slot.field.Update(slot.arena, cmd, std::as_bytes(std::span(rows)), sizeof(Row));
    }

    auto Draw(G::CommandRecorder& cmd, const Slot& slot, const Targets& target, const Chain& grass, Pass pass,
              bool motion, bool gi, StreamStats& stats, ClusteredPass* local) const -> std::uint64_t
    {
        if (!density)
            return 0;
        const bool shade = pass != Pass::Direct;
        const std::array resources{Binding{pass == Pass::Detail ? slot.detailCamera.gpu : slot.camera.gpu},
                                   Binding{slot.field.gpu},
                                   Binding{slot.tileMasks.gpu},
                                   Binding{.mipChain = grass},
                                   Binding{.filter = G::Filter::Linear},
                                   Binding{target.shadow},
                                   Binding{target.farShadow},
                                   Binding{target.transmittance},
                                   Binding{.filter = G::Filter::Linear},
                                   Binding{target.detail ? target.detailShadow : target.shadow}};
        std::uint64_t count = 0;
        for (unsigned b = shade ? 3 : 0; b < (shade ? 4u : 3u); ++b)
        {
            auto args = ranges[b];
            if (pass == Pass::Detail)
                args.instanceCount = unsigned(detailPatches.size());
            if (!args.instanceCount)
                continue;
            if (!count)
            {
                if (local && !shade)
                    local->Bind(cmd, ClusteredPass::Surface::Grass, motion, gi, layout, resources);
                else
                    Check(cmd.Bind(shade    ? shadow
                                   : gi     ? receiver
                                   : motion ? temporal
                                            : direct,
                                   std::span(resources).first(shade ? 5 : resources.size())));
                Check(cmd.SetIndexBuffer(indices));
            }
            Check(cmd.DrawIndexed(args));
            count += std::uint64_t(args.indexCount / 3) * args.instanceCount;
            ++stats.draws;
        }
        if (!shade)
        {
            stats.grassTriangles = count;
            stats.submitted += count;
        }
        return count;
    }
};
