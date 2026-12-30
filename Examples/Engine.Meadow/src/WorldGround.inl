// Included in Basin.cpp alongside the legacy Valley, terrain and plant primitives.
namespace
{
    auto Elevation(float x, float z, const Landscape& edits, NGIN::Scene::Surface* surface = nullptr) -> float
    {
        const auto& w = edits.world;
        float h{};
        auto base = [&](float u, float v) {
            switch (w.base)
            {
                case NGIN::Scene::BaseTerrain::Basin: return Valley(u).Height(v);
                case NGIN::Scene::BaseTerrain::Hills: return NGIN::Scene::WorldElevation(w.seed, w.relief, u, v);
                default: return 0.f;
            }
        };
        const auto e = edits.SampleWorld(x, z, base, &h);
        if (surface) *surface = e;
        return h;
    }
}

auto GroundAt(float x, float z, const Landscape& edits) -> GroundPlane
{
    const float i = std::floor(x), j = std::floor(z), u = x - i, v = z - j;
    const float a = Elevation(i, j, edits), c = Elevation(i + 1, j + 1, edits);
    if (u > v)
    {
        const float b = Elevation(i + 1, j, edits);
        return {TriangleHeight(a, b, c, 0, u, v), b - a, c - b};
    }
    const float d = Elevation(i, j + 1, edits);
    return {TriangleHeight(a, 0, c, d, u, v), c - d, d - a};
}

auto SampleGround(float x, float z, const Landscape& edits) -> WorldVertex
{
    NGIN::Scene::Surface e;
    const float h = Elevation(x, z, edits, &e);
    const V n = Normal(V{Elevation(x - 1, z, edits) - Elevation(x + 1, z, edits), 2,
                         Elevation(x, z - 1, edits) - Elevation(x, z + 1, edits)});
    if (edits.world.base == NGIN::Scene::BaseTerrain::Basin && h < 0 && !e.route)
        e.water = 1;
    const float moss = Noise(.13f * x, .09f * z);
    const float stone = std::max(e.rock, (1 - e.grass - e.soil) * Smooth(.84f, .55f, n.Y()));
    const float bank = e.water * Smooth(1.7f, 0, h - e.waterHeight);
    const float soil = std::max(e.soil, (1 - e.grass) * Smooth(.23f, .98f, moss) * .68f);
    const float vitality = .88f + .24f * moss + .15f * Noise(x * .52f, z * .46f);
    const float cover = e.exclude ? 0.f : std::clamp(vitality * e.cover * (1 - stone) * (1 - soil), 0.f, 1.f);
    // Directed terrain encodes stone, shoreline and warmth in the three
    // colour channels. The material shader decodes them before applying PBR.
    return {h, cover, e.road, soil, e.water, e.waterHeight, e.exclude ? 0.f : e.fern,
            n.X(), n.Y(), n.Z(), stone, bank, .5f + .5f * Noise(x * .035f, z * .027f)};
}

void BuildWorldGround(const Tile& tile, Geometry& geometry, GrassGrid* grid, std::span<const WorldVertex> data)
{
    if (data.size() != 33 * 33) throw std::invalid_argument("Expected a complete 33 by 33 ground page");
    const auto first = geometry.models.size();
    geometry.models.reserve(first + 5);
    auto layer = [&](unsigned id) -> Model& {
        auto& m = geometry.models.emplace_back();
        m.id = id;
        m.worldSpace = true;
        return m;
    };
    auto& soil = layer(115);
    auto& water = layer(117);
    const float step = tile.size / 32;
    GrassGrid local;
    Plot plot{grid ? *grid : local, false, nullptr};
    soil.vertices.reserve(1350);
    soil.indices.reserve(6912);
    for (unsigned j = 0; j <= 32; ++j)
        for (unsigned i = 0; i <= 32; ++i)
        {
            const auto& s = data[j * 33 + i];
            plot.grid.samples[j][i] = {s.height, s.density};
            Put(soil, V{tile.x + step * i, s.height, tile.z + step * j}, V{s.nx, s.ny, s.nz},
                V{s.red, s.green, s.blue}, 2 + s.path, s.soil, -s.density);
        }

    auto tri = [&](unsigned a, unsigned b, unsigned c) {
        soil.indices.insert(soil.indices.end(), {a, b, c});
        if (std::max({data[a].water, data[b].water, data[c].water}) <= 0) return;
        // Wet vertices follow the authored profile. Sink the dry end of a
        // bank below the terrain so the depth test cuts the shoreline.
        for (unsigned i : {a, b, c})
        {
            const auto& v = soil.vertices[i];
            const auto& s = data[i];
            const float y = s.water > 0 ? s.waterHeight : s.height - .3f;
            const auto k = Put(water, V{v.x, y, v.z}, Up,
                               V{std::max(0.f, y - v.y), .36f * (1 - s.water), .64f}, v.z / 6, v.x);
            water.indices.push_back(k);
        }
    };
    for (unsigned j = 0; j < 32; ++j)
        for (unsigned i = 0; i < 32; ++i)
        {
            const unsigned k = j * 33 + i;
            tri(k, k + 1, k + 34);
            tri(k, k + 34, k + 33);
        }
    auto skirt = [&](unsigned a, unsigned b) {
        auto p = soil.vertices[a], q = soil.vertices[b];
        p.y -= 6 + step * 1.6f;
        q.y -= 6 + step * 1.6f;
        const auto k = unsigned(soil.vertices.size());
        soil.vertices.push_back(p);
        soil.vertices.push_back(q);
        Quad(soil, a, b, k + 1, k);
    };
    for (unsigned i = 0; i < 32; ++i)
    {
        skirt(i, i + 1);
        skirt(1057 + i, 1056 + i);
        skirt(33 * (i + 1), 33 * i);
        skirt(33 * i + 32, 33 * (i + 1) + 32);
    }

    if (!tile.level)
    {
        auto& flowers = layer(107);
        auto& leaves = layer(120);
        auto& rocks = layer(116);
        for (int j = 0; j < 32; ++j)
            for (int i = 0; i < 32; ++i)
            {
                const auto& s = data[j * 33 + i];
                if (s.path || s.water || (!s.density && !s.fern && s.red < .25f)) continue;
                Dice rng{Seed(int(tile.x) + i, int(tile.z) + j) ^ 0x54f39873u};
                const float u = i + rng.Next(), v = j + rng.Next();
                const V root{tile.x + u, plot.GroundAt(u, v) - .015f, tile.z + v};
                const float patch = Noise(.29f * root.X(), .37f * root.Z());
                if (rng.Next() < s.fern)
                    Fern(flowers, root, rng.Next(0, Tau), rng.Next(.52f, .95f));
                else if (rng.Next() < s.density * Smooth(-.2f, .6f, patch) * .56f)
                    Blossom(flowers, rng, root, rng.Next(.32f, .67f));
                else if (rng.Next() < .08f * s.density)
                    Rosette(leaves, rng, root, rng.Next(0, Tau));
                else if (rng.Next() < .018f + .18f * s.red)
                {
                    const float r = rng.Next(.1f, .48f) * (.36f + s.red);
                    Stone(rocks, rng, root, V{r, r * .78f, r * .84f}, .13f, .85f);
                }
            }
    }
    auto& models = geometry.models;
    models.erase(std::remove_if(models.begin() + first, models.end(),
                                [](const Model& m) { return m.indices.empty(); }), models.end());
}
