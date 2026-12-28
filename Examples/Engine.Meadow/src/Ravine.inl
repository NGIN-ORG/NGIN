// The River Tarn. Lengths are metres. The channel runs east across X.
// Signed distances are positive on the meadow bank, negative on limestone.
namespace Meadow
{
    namespace
    {
        auto Rise(float a, float b, float x) -> float
        {
            const float k = std::clamp((x - a) / (b - a), 0.f, 1.f);
            return k * k * (3.f - 2.f * k);
        }

        auto Patch(float x, float z) -> float
        {
            auto hash = [](int i, int j) {
                unsigned n = unsigned(i) * 0x9e3779b9u + unsigned(j) * 0xafd56bc1u;
                n ^= n >> 16;
                n *= 0x7feb352du;
                n ^= n >> 15;
                return float(n >> 8) * (2.f / 16777216.f) - 1.f;
            };
            const int i = int(std::floor(x)), j = int(std::floor(z));
            const float u = Rise(0, 1, x - i), v = Rise(0, 1, z - j);
            return std::lerp(std::lerp(hash(i, j), hash(i + 1, j), u), std::lerp(hash(i, j + 1), hash(i + 1, j + 1), u),
                             v);
        }

        struct Channel
        {
            float x, z, width, cliff, wall, offset;

            explicit Channel(float column) : x(column)
            {
                z = -34.f + 10.f * std::sin(x * .039f) + 2.8f * std::sin(x * .103f);
                // Turn the river behind a spur beyond the walkable valley.
                // A straight cut through every distant ridge exposed the horizon.
                const float bend = Rise(114, 320, std::abs(x));
                z += bend * (88.f + 35.f * std::sin(.014f * x));
                width = 8.6f + 1.8f * std::sin(x * .084f) + .58f * Patch(x * .21f, 4) + .27f * Patch(x * .74f, 8);
                cliff = 1.f - Rise(9, 43, std::abs(x - 6.f));
                cliff = std::max(cliff, .70f * Rise(48, 85, std::abs(x)));
                wall = cliff * (21.f + 4.3f * Patch(x * .062f, 12.7f) + 1.68f * Patch(x * .39f, 71));
                offset = 8.f + 2.94f * Patch(x * .067f, 5.3f) + 1.32f * Patch(x * .37f, 225);
            }

            // v = distance from the centre of the water. Use a single function
            // for the tessellation, ground camera, water depth and plant roots.
            auto Height(float v) const -> float
            {
                const float d = std::abs(v) - width;
                const float t = z + v;
                if (d < 0)
                    return std::max(-2.6f + .47f * Patch(x * .26f, t * .29f), d * .58f);
                const float b = Patch(x * .049f, t * .051f);
                const float c = Patch(x * .181f, t * .183f);
                float y = .17f * std::min(d, 57.f);
                if (v > 0)
                    y += (16.f + 2.f * b) * Rise(7, 47, d);
                else
                {
                    const float seam = .25f * Patch(x * .59f, t * .87f);
                    const float f = Rise(offset - 1.6f, offset + 2.6f, d + seam);
                    // Keep the broken edge at the lip. Propagating every
                    // metre-wide fracture up the hill creates vertical flutes.
                    const float plateau = 13.f + 5.3f * cliff + 1.8f * b;
                    y += std::lerp(wall * f + (1 - cliff) * 11.f * Rise(7, 60, d), plateau, Rise(12, 52, d));
                }
                y += Rise(0, 9, d) * (.48f * c + .08f * Patch(x * .863f, t * .823f) + 1.23f * b);
                // Beyond the walkable section form overlapping, non-concentric
                // ridges that continue all the way around the viewer.
                const float range = std::max(std::abs(x), std::abs(v));
                const float high = Rise(36, 138, d);
                const float far = Rise(112, 875, range);
                const float strata = .57f * Patch(x * .009f, t * .01f) + .34f * Patch(x * .02f, t * .019f) + .09f * b;
                const float ridge = Patch(x * .0041f, t * .0051f);
                y += high * (8.f + 27.f * strata + (12.f + far * 30.f) * (1 - ridge * ridge));
                y += far * high * (61.f + 62.f * Patch(x * .0021f, t * .0023f) + 11.f * strata);
                return y;
            }
        };

        // One nonuniform grid follows the river. No skirts or T-junctions.
        // Longitudinal spacing widens outside the 256 m course.
        void Valley(Model& meadow, Model& cliff)
        {
            constexpr int X = 380, Z = 244;
            constexpr int stride = 2 * X + 1;
            const auto idx = [](int i, int j) { return (j + Z) * stride + i + X; };
            auto coordinate = [](int i, float rate, int dense) {
                float t = float(std::abs(i)), extra = std::max(t - dense, 0.f);
                return std::copysign(t * rate + extra * extra * .097f, float(i));
            };
            std::vector<V> points(stride * (2 * Z + 1));
            for (int i = -X; i <= X; ++i)
            {
                const Channel ch(coordinate(i, .47f, 265));
                for (int j = -Z; j <= Z; ++j)
                {
                    float d = coordinate(j, .37f, 131);
                    points[idx(i, j)] = V{ch.x, ch.Height(d), ch.z + d};
                }
            }

            // Smooth across the limestone boundary even though each material
            // owns separate vertex storage.
            constexpr unsigned missing = ~0u;
            std::array<std::vector<unsigned>, 2> remap;
            for (auto& table : remap)
                table.resize(points.size(), missing);
            for (int i = -X; i < X; ++i)
            {
                const Channel ch(points[idx(i, 0)].X());
                for (int j = -Z; j < Z; ++j)
                {
                    const V p = points[idx(i, j)];
                    const float depth = ch.z - p.Z() - ch.width;
                    const bool outcrop = depth > ch.offset - 3.1f && depth < ch.offset + 3.35f && ch.cliff > .14f;
                    auto& m = outcrop ? cliff : meadow;
                    auto put = [&](int a, int b) {
                        auto& k = remap[outcrop][idx(a, b)];
                        if (k != missing)
                            return k;
                        const V pos = points[idx(a, b)];
                        const auto x = pos.X(), y = pos.Y(), z = pos.Z();
                        const V tx = points[idx(std::min(X, a + 1), b)] - points[idx(std::max(-X, a - 1), b)];
                        const V tz = points[idx(a, std::min(Z, b + 1))] - points[idx(a, std::max(-Z, b - 1))];
                        const V n = Unit(NGIN::Math::Cross(tz, tx));
                        const float moss = Patch(x * .097f, z * .119f);
                        const float broad = Patch(x * .023f, z * .027f);
                        const float stone = Rise(.42f, .11f, n.Y());
                        V c;
                        if (outcrop)
                        {
                            const float layers =
                                .95f + .12f * std::sin(y * 4 + x * .32f) + .15f * Patch(x * .49f, y * .81f);
                            const float ao = .53f + .47f * Rise(1, 11, y);
                            c = V{.254f, .239f, .214f} * (layers * ao);
                        }
                        else
                        {
                            const float gravel = Patch(x * .79f, z * .86f);
                            const float bank = y + .53f * moss + .22f * gravel;
                            const float turf = Rise(.14f, 1.08f, bank);
                            float wood = Rise(48, 114, std::max(std::abs(x), std::abs(z))) *
                                         Rise(-.37f, .32f, broad + .32f * moss);
                            const auto green =
                                (V{.083f, .147f, .019f} + V{.019f, .017f, .005f} * broad) *
                                ((1 - .61f * wood) * (.82f + .27f * moss + .12f * Patch(x * .7f, z * .59f)));
                            const float amount = turf * (1 - stone);
                            const float dry = Rise(.03f, .47f, y + .105f * gravel);
                            const float sand = (.76f + .22f * moss + .17f * gravel) * (.41f + .59f * dry);
                            c = green * amount + V{.18f, .143f, .09f} * ((1 - amount) * sand);
                        }
                        k = Add(m, pos, n, c);
                        return k;
                    };
                    const unsigned k = put(i, j), l = put(i + 1, j), r = put(i + 1, j + 1), s = put(i, j + 1);
                    Quad(m, k, l, r, s);
                }
            }
        }

        // Build a fractured perimeter instead of stacking rectangular blocks.
        // The narrow dark lip underneath a bed marks a fresh break in the stone.
        void Stratum(Model& rock, Dice& rng, V centre, V color, float length, float run, float height)
        {
            constexpr int sides = 9;
            const float twist = rng.Float(-.37f, .37f), h = height * .5f;
            const float ledge = std::min(.29f, h * .47f);
            const float shear = rng.Float(-.54f, .41f);
            std::array<V, sides> bottom, high, top;
            for (int j = 0; j < sides; ++j)
            {
                const float a = Tau * j / sides + twist, width = rng.Float(.73f, 1.14f);
                const float u = std::cos(a) * width, v = std::sin(a) * width;
                const V rim{length * .73f * u - run * .34f * v, .17f * length * u + ledge * rng.Float(-.81f, .81f),
                            1.79f * v + run * .61f * u};
                bottom[j] = centre + rim * rng.Float(.72f, 1.21f) + V{-.19f * h, -h, -shear * h};
                high[j] = centre + rim + V{.19f * h, h - ledge, shear * h};
                top[j] = centre + rim * rng.Float(.53f, .92f) + V{.19f * h, h, shear * h};
            }
            auto face = [&](V a, V b, V c, V d, float light) {
                const V normal = Unit(NGIN::Math::Cross(b - a, c - a));
                const unsigned k = Add(rock, a, normal, color * (light * .74f));
                Add(rock, b, normal, color * light);
                Add(rock, c, normal, color * light);
                Add(rock, d, normal, color * (light * .74f));
                Quad(rock, k, k + 1, k + 2, k + 3);
            };
            const unsigned cap = Add(rock, centre + Up * h, Up, color * .87f);
            const unsigned foot = Add(rock, centre - Up * h, Up * (-1.f), color * .28f);
            for (int j = 0; j < sides; ++j)
            {
                const int next = (j + 1) % sides;
                const unsigned base = unsigned(rock.vertices.size());
                face(bottom[j], high[j], high[next], bottom[next], rng.Float(.81f, 1.08f));
                face(high[j], top[j], top[next], high[next], rng.Float(.8f, 1.13f));
                rock.indices.insert(rock.indices.end(), {cap, base + 6, base + 5, foot, base, base + 3});
            }
        }

        // Tilted limestone benches, displaced independently along each stratum.
        // Broken edges let the continuously meshed rock wall show through.
        void Benches(Model& rock)
        {
            Dice rng{44871}, fractures{13836};
            for (float x = -139.f; x < 139.f;)
            {
                const float length = rng.Float(.47f, 3.17f);
                x += length;
                Channel ch(x);
                if (ch.wall < 4)
                    continue;
                const float ledge = rng.Float(-.34f, 2.26f);
                const float run = rng.Float(-1.32f, 1.32f);
                const float top = ch.wall + rng.Float(-1.91f, 1.8f);
                float foot = 1.28f;
                while (foot < top - .1f)
                {
                    const float high = std::min(top, foot + .21f + 3.38f * std::pow(rng.Float(), 1.77f));
                    const float tone = rng.Float(.53f, 1.24f) * (.39f + .61f * Rise(1, 12, foot));
                    const V face = V{.281f, .26f, .233f} * tone;
                    const float z = ch.z - ch.width - ch.offset + ledge + rng.Float(-.43f, .39f) - .11f * (foot - 7.f);
                    Stratum(rock, fractures, V{x, (high + foot) * .5f, z}, face, length, run, high - foot + .1f);
                    foot = high;
                }
            }
            for (int i = 0; i < 3140; ++i)
            {
                const float x = i < 2048 ? rng.Float(-128, 128) : rng.Float(-34, 56);
                const Channel ch(x);
                const float side = rng.Float() < .65f ? -1.f : 1.f;
                const float d = side * (ch.width + rng.Float(-2.6f, side > 0 ? 4.6f : 8.f));
                const float r = .054f + std::pow(rng.Float(), 4.f) * (side < 0 ? 1.64f : .97f);
                const float y = ch.Height(d);
                Boulder(rock, rng, V{x, y - .14f * r, ch.z + d}, V{r, r * rng.Float(.48f, 1.1f), r * .81f},
                        V{.198f, .178f, .148f} * rng.Float(.47f, 1.52f), 8);
            }
        }

        // Pockets of sedge and washed gravel extend into the shallows.
        // Sort by elevation and patch density so open shingle still shows
        // through. Separate streams keep the waterline stable across edits.
        void Waterline(Model& grass, Model& rock)
        {
            Dice sedge{713}, shingle{2941};
            for (int i = 0; i < 1450; ++i)
            {
                const float x = sedge.Float(-45, 54);
                const Channel ch(x);
                const float side = sedge.Float() < .31f ? -1.f : 1.f;
                const float z = ch.z + side * (ch.width + sedge.Float(-.28f, 3.2f));
                const float patch = Patch(x * .247f, z * .32f) + .56f * Patch(x * .77f, z * .85f);
                if (patch < .06f)
                    continue;
                const float h = sedge.Float(.38f, .92f) * (.55f + .64f * patch);
                const V c = V{.11f, .149f, .029f} * sedge.Float(.36f, .93f);
                for (int j = 0; j < 14; ++j)
                {
                    const float u = x + sedge.Float(-.18f, .18f);
                    const float v = z + sedge.Float(-.15f, .15f);
                    const float angle = sedge.Float(0, Tau), length = h * sedge.Float(.43f, 1.17f);
                    const float width = sedge.Float(.007f, .019f);
                    const float bend = h * sedge.Float(.13f, .64f);
                    Blade(grass, V{u, RavineGround(u, v) - .04f, v}, angle, length, width, bend, c);
                }
            }
            for (int i = 0; i < 1350; ++i)
            {
                const float x = shingle.Float(-23, 40);
                const Channel ch(x);
                const float side = shingle.Float() < .49f ? -1.f : 1.f;
                const float z = ch.z + side * (ch.width + shingle.Float(-.5f, 1.8f));
                const float y = ch.Height(z - ch.z);
                if (Patch(x * .247f, z * .32f) > .14f)
                    continue;
                const float r = shingle.Float(.027f, .18f);
                const float tone = shingle.Float(.46f, 1.09f) * (.42f + .58f * Rise(0, .27f, y));
                Boulder(rock, shingle, V{x, y - .014f, z}, V{r, r * .46f, r * .84f}, V{.181f, .165f, .128f} * tone, 6);
            }
        }

        void StreamBed(Model& water)
        {
            constexpr int slices = 42;
            for (int i = 0; i <= 1400; ++i)
            {
                const float s = float(i - 700), outer = std::max(std::abs(s) - 480.f, 0.f);
                const float x = s * .37f + std::copysign(outer * outer * .026f, s);
                const Channel ch(x);
                for (int j = -slices; j <= slices; ++j)
                {
                    const float t = 1.13f * j / slices, d = t * ch.width;
                    const float depth = std::max(0.f, -ch.Height(d));
                    const float ripple = Patch(x * .66f, d * .77f) * .5f + .5f;
                    const float foam = Rise(.61f, .9f, std::abs(t)) * (.32f + .68f * ripple);
                    const unsigned k = Add(water, V{x, 0, ch.z + d}, Up, V{depth, foam, 8 / ch.width});
                    water.vertices.back().u = t;
                    water.vertices.back().v = x;
                    if (i && j > -slices)
                        Quad(water, k - 2 * slices - 2, k - 1, k, k - 2 * slices - 1);
                }
            }
        }

        // Project two narrow silhouettes through the trunk. At the near
        // stand add curved foliage clusters around it. Each cluster only
        // samples the leafy part of the cutout. Its bulged centre breaks
        // up flat intersections on approach and during the overhead turn.
        void ForestCrown(Model& m, Dice& rng, V root, float scale, V tint, bool near)
        {
            const float twist = rng.Float(0, Tau), width = 7.11f * scale * rng.Float(.71f, 1.1f);
            const float h = 10.667f * scale;
            for (int j = 0; j < 2; ++j)
            {
                const float theta = twist + Tau * .25f * j;
                const V across{std::cos(theta), 0, std::sin(theta)};
                const unsigned k = unsigned(m.vertices.size());
                for (int v = 0; v < 4; ++v)
                {
                    const V side = across * (v % 2 ? 1.f : -1.f);
                    const float t = float(v / 2);
                    const V offset = side * (width * (near ? .67f : 1.f)) + Up * (h * t * (near ? .78f : 1.f));
                    Add(m, root + offset, Unit(side + Up * t), tint * (.38f + .52f * t), .078f * t);
                    m.vertices.back().u = float(v % 2);
                    m.vertices.back().v = 1 - t;
                }
                Quad(m, k, k + 1, k + 3, k + 2);
            }
            if (!near)
                return;
            Dice branch{rng.seed};
            // Stagger the two leading boughs and tip them in opposite
            // directions. A single level cap reads as an umbrella on the ridge.
            for (int j = 0; j < 7; ++j)
            {
                const bool leader = j >= 5;
                const float angle = twist + j * 2.39996f;
                const V axis{std::cos(angle), 0, std::sin(angle)};
                const V right{axis.Z(), 0, -axis.X()};
                const float tilt = leader ? branch.Float(.52f, 1.14f) : branch.Float(-.18f, .81f);
                const V outward = axis * std::cos(tilt) + Up * std::sin(tilt);
                const V tangent = Up * std::cos(tilt) - axis * std::sin(tilt);
                const float reach = width * (leader ? branch.Float(.07f, .23f) : branch.Float(.28f, .47f));
                const float y = h * (leader ? branch.Float(.657f, .771f) : branch.Float(.43f, .67f));
                const V centre = root + axis * reach + Up * y;
                const float r = width * (leader ? branch.Float(.34f, .45f) : branch.Float(.36f, .58f));
                const float depth = branch.Float(.26f, .49f);
                const V light = tint * branch.Float(.84f, 1.14f);
                const unsigned k = Add(m, centre + outward * (r * depth), Unit(outward + Up * .30f), light, .084f);
                m.vertices.back().u = .50f;
                m.vertices.back().v = .35f;
                constexpr int count = 7;
                for (int i = 0; i < count; ++i)
                {
                    const float a = Tau * i / count + angle, u = std::cos(a), v = std::sin(a);
                    const V span = right * u + tangent * v;
                    const V normal = Unit(span + outward * .51f + Up * .38f);
                    Add(m, centre + span * (r * branch.Float(.74f, 1.17f)), normal, light * (.77f + .24f * span.Y()),
                        .092f + .027f * span.Y());
                    m.vertices.back().u = .50f + .499f * u;
                    m.vertices.back().v = .35f - .349f * v;
                    m.indices.insert(m.indices.end(), {k, k + 1 + i, k + 1 + (i + 1) % count});
                }
            }
        }

        void Stands(Model& m, const Geometry& g)
        {
            BakeSilhouette(m, g);
            Dice rng{4187};
            for (int ring = 0; ring < 2; ++ring)
            {
                const float extent = ring ? 516.f : 168.f;
                const float cell = ring ? 6.7f : 3.37f;
                for (float a = -extent; a < extent; a += cell)
                    for (float b = -extent; b < extent; b += cell)
                    {
                        const float x = a + rng.Float(.06f, .94f) * cell, z = b + rng.Float(.06f, .94f) * cell;
                        if (ring && std::max(std::abs(x), std::abs(z)) < 167.f)
                            continue;
                        const Channel ch(x);
                        const float v = z - ch.z, d = std::abs(v) - ch.width;
                        if (d < 1.6f || (v < 0 && d < ch.offset + 4.f && d > ch.offset - 4.f))
                            continue;
                        if (std::abs(x) < 26 && d < 6.f)
                            continue;
                        // The open pasture runs down to the near waterline.
                        if (v > 0 && std::abs(x + .16f * (z - 10)) < 23 + 8 * Patch(x * .13f, z * .13f) && z < 39 &&
                            d > 5)
                            continue;
                        float opening = Patch(x * .023f, z * .027f) + .32f * Patch(x * .097f, z * .119f);
                        if (opening < -.27f && std::abs(x) > 23.f && rng.Float() > .047f)
                            continue;
                        const float y = ch.Height(v);
                        if (y < .1f)
                            continue;
                        const float light = rng.Float(.59f, 1.02f);
                        const V tint =
                            V{rng.Float(.81f, 1.18f), rng.Float(.74f, 1.06f), rng.Float(.92f, 1.56f)} * light;
                        // Neighbouring trees share growth conditions. Mix
                        // young patches and mature stands into each hillside.
                        const float growth = 1.f + .29f * Patch(x * .049f, z * .063f);
                        float scale = rng.Float(.52f, 1.24f) * growth * (ring ? 1.27f : 1.f);
                        if (d < 6)
                            scale *= .66f;
                        ForestCrown(m, rng, V{x, y - .39f, z}, scale, tint, !ring);
                    }
            }
            // Secondary scrub at the woodland edge and stone shelves. Root
            // these clusters individually so they follow the bank's irregularity.
            for (int i = 0; i < 870; ++i)
            {
                float x = rng.Float(-75, 75);
                const Channel ch(x);
                const float d =
                    i < 390 ? ch.width + rng.Float(.61f, 5.6f) : -(ch.width + ch.offset + rng.Float(3.49f, 8.4f));
                if (d > 0 && (std::abs(x) < 7.f || Patch(x * .143f, d * .1f) < -.12f))
                    continue;
                const float y = ch.Height(d);
                const float scale = rng.Float(.13f, .39f) * (d > 0 ? .69f : 1.f);
                ForestCrown(m, rng, V{x, y - scale * 2.7f, ch.z + d}, scale, V{.88f, .83f, .73f}, true);
            }
        }

        // Broad leaves with a folded midrib break up the grass silhouette.
        // A separate seed keeps the six-blade clumps stable during edits.
        void Understory(Model& grass, Model& flowers)
        {
            Dice rng{57109};
            for (int i = 0; i < 1950; ++i)
            {
                const float x = rng.Float(-14.f, 15.f), z = rng.Float(3.f, 23.f);
                const V root{x, RavineGround(x, z) - .009f, z};
                const float angle = rng.Float(0, Tau);
                const float patch = Patch(x * .21f, z * .26f);
                if (patch < -.12f || std::abs(x) > 8.f)
                {
                    for (int j = 0; j < 7; ++j)
                    {
                        const float phi = angle + j * 2.39996f, span = rng.Float(.12f, .29f);
                        const float h = rng.Float(.12f, .36f);
                        const V axis{std::cos(phi), 0, std::sin(phi)};
                        const V side = V{axis.Z(), 0, -axis.X()} * (span * .20f);
                        const V base = root + axis * (span * .17f) + Up * (h * .55f);
                        const V tip = root + axis * span + Up * (h * .89f);
                        const V centre = root + axis * (span * .53f) + Up * h;
                        const V n = Unit(Up + axis * .41f);
                        const V c = V{.052f, .155f, .021f} * rng.Float(.57f, 1.12f);
                        const unsigned k = Add(grass, root, n, c * .38f);
                        Add(grass, base - side * .24f, n, c * .57f, .14f);
                        Add(grass, base + side * .24f, n, c * .53f, .14f);
                        Add(grass, centre - side, Unit(n + side * 7.f), c, .32f);
                        Add(grass, centre - Up * .018f, n, c * 1.14f, .32f);
                        Add(grass, centre + side, Unit(n - side * 7.f), c * .84f, .32f);
                        Add(grass, tip, Unit(n + axis * .36f), c * 1.15f, .45f);
                        grass.indices.insert(grass.indices.end(),
                                             {k, k + 1, k + 2, k + 1, k + 3, k + 4, k + 1, k + 4, k + 2, k + 2, k + 4,
                                              k + 5, k + 3, k + 6, k + 4, k + 4, k + 6, k + 5});
                    }
                }
                else if (patch > .16f)
                {
                    const V axis{std::cos(angle), 0, std::sin(angle)};
                    const V side{axis.Z(), 0, -axis.X()};
                    const V c = V{.31f, .221f, .056f} * rng.Float(.56f, 1.34f);
                    const float h = rng.Float(.32f, .68f);
                    const V spike = root + Up * h + axis * .105f;
                    const V n = Unit(Up + axis);
                    const unsigned k = Add(flowers, root - side * .002f, n, c * .42f);
                    Add(flowers, root + side * .002f, n, c * .42f);
                    Add(flowers, spike + side * .001f, n, c * .76f, .72f);
                    Add(flowers, spike - side * .001f, n, c * .76f, .72f);
                    Quad(flowers, k, k + 1, k + 2, k + 3);
                    for (int j = 0; j < 8; ++j)
                    {
                        const float t = j / 8.f;
                        const V p = spike + (Up * .086f + axis * .059f) * t;
                        const V offset = side * ((j % 2 ? 1.f : -1.f) * (.018f - .014f * t));
                        const V q = p + Up * .018f + axis * .015f + offset;
                        const unsigned a = Add(flowers, p, n, c * .63f, .72f + t * .16f);
                        Add(flowers, q - side * .005f, n, c, .74f + t * .16f);
                        Add(flowers, q + axis * .011f + Up * .015f, n, c * 1.29f, .76f + t * .16f);
                        Add(flowers, q + side * .005f, n, c, .74f + t * .16f);
                        Quad(flowers, a, a + 1, a + 2, a + 3);
                    }
                }
            }
        }

        void Sward(Model& grass, Model& flowers)
        {
            Dice rng{711};
            grass.vertices.reserve(1360000);
            grass.indices.reserve(2514000);
            for (int i = 0; i < 42000; ++i)
            {
                float x = rng.Float(-21, 21), z = rng.Float(-9, 33);
                if (i < 18500)
                {
                    x = rng.Float(-11, 11);
                    z = rng.Float(7, 22);
                }
                else if (i < 23300)
                {
                    x = rng.Float(-22, 13);
                    const Channel ch(x);
                    z = ch.z + ch.width + rng.Float(.28f, 7.5f) + 1.4f * Patch(x * .23f, 1.8f);
                }
                else
                {
                    x += rng.Float(-3.7f, 3.7f) + 3.6f * Patch(x * .19f, z * .22f);
                    z += rng.Float(-5.4f, 5.4f) + 5.9f * Patch(x * .17f, z * .214f);
                }
                const float cover = Patch(x * .57f, z * .64f);
                const float vigor = Patch(x * .137f, z * .162f);
                float h = rng.Float(.16f, .48f) * (.96f + .42f * cover + .20f * vigor);
                const float blades = std::min(1.f, .7f + .46f * vigor);
                const V color = V{.059f + .037f * blades, .137f + .043f * blades, .016f} * rng.Float(.59f, 1.19f);
                for (int j = 0; j < 6; ++j)
                {
                    const float u = x + rng.Float(-.16f, .16f), v = z + rng.Float(-.16f, .16f);
                    const float phase = rng.Float(0, Tau), width = rng.Float(.005f, .016f);
                    const float bend = h * rng.Float(.25f, .91f), length = h * rng.Float(.62f, 1.19f);
                    Blade(grass, V{u, RavineGround(u, v) - .025f, v}, phase, length, width, bend, color);
                }
                if (cover > -.16f && rng.Float() < .11f)
                    Blossom(flowers, rng, V{x, RavineGround(x, z) - .014f, z}, h + .08f);
            }
            Understory(grass, flowers);
        }
    } // namespace

    auto LoadRavine(const std::filesystem::path& trees) -> Geometry
    {
        Geometry g;
        LoadTrees(g, trees);
        for (unsigned id : {115u, 116u, 106u, 107u, 114u, 117u})
        {
            auto& surface = g.models.emplace_back();
            surface.id = id;
            surface.worldSpace = true;
        }
        Valley(g.models[4], g.models[5]);
        Benches(g.models[5]);
        Sward(g.models[6], g.models[7]);
        Waterline(g.models[6], g.models[5]);
        Stands(g.models[8], g);
        StreamBed(g.models[9]);
        return g;
    }

    auto RavineGround(float x, float z) -> float
    {
        const Channel stream(x);
        return stream.Height(z - stream.z);
    }

    auto RavineObjects() -> NGIN::World::Snapshot
    {
        NGIN::World::Snapshot s;
        auto place = [&](unsigned id, NGIN::Math::AffineMatrix3D pose, V rgb) {
            NGIN::World::Instance obj;
            obj.id = s.objects.Size() + 1;
            obj.mesh.value = id;
            obj.previous = obj.current = pose;
            obj.tint.channels = {rgb.X(), rgb.Y(), rgb.Z(), 1.f};
            s.objects.PushBack(obj);
        };
        for (unsigned id : {115u, 116u, 106u, 107u, 114u, 117u})
            place(id, {}, V{1, 1, 1});
        Dice rng{7221};
        auto tree = [&](float x, float z, float scale, bool hazel = false) {
            float a = rng.Float(0, Tau);
            float d = std::sin(a) * scale, b = std::cos(a) * scale;
            const double y = RavineGround(x, z) - .15f;
            const NGIN::Math::AffineMatrix3D mat{b, 0, d, x, 0, scale, 0, y, -d, 0, b, z};
            const unsigned id = hazel ? 103 : 101;
            place(id, mat, V{1, 1, 1});
            const float green = rng.Float(.72f, 1.f);
            place(id + 1, mat, V{rng.Float(.62f, .98f), green, rng.Float(.74f, 1.f)});
        };
        tree(8.f, 9.f, 1.08f);
        tree(13.f, 13.f, 1.2f);
        tree(10.f, 18.f, .82f);
        tree(14.f, 3.f, .89f);
        tree(-14.f, 5.f, 1.03f);
        tree(-18.f, 14.f, 1.16f);
        tree(-8.f, 22.f, .99f);
        tree(1.f, 27.f, 1.24f);
        tree(9.f, 24.f, .85f);
        tree(-16.f, -11.f, 1.19f);
        tree(18.f, -9.f, 1.02f);
        for (int i = 0; i < 17; ++i)
        {
            const float x = rng.Float(9, 17) * (i % 2 ? -1 : 1);
            const float z = rng.Float(-3, 24), scale = rng.Float(.42f, 1.02f);
            tree(x, z, scale, true);
        }
        for (float x : {-17.f, -11.f, 12.f, 19.f})
        {
            const Channel c(x);
            tree(x, c.z + c.width + 1.6f, .87f);
            tree(x + 2, c.z + c.width + 2, .65f, true);
        }
        for (float x : {-16.f, -5.f, 9.f, 22.f})
        {
            const Channel c(x);
            tree(x, c.z - c.width - 3.1f, .63f);
            tree(x + 1.6f, c.z - c.width - 2.6f, .68f, true);
        }
        return s;
    }

    auto RavineCamera(std::string_view shot, float progress) -> NGIN::Scene::CameraKey
    {
        using K = NGIN::Scene::CameraKey;
        const K view{0, -1.26f, RavineGround(-1.26f, 16) + 1.62f, 16, .025f, -.107f, 1.05f};
        if (shot == "ravine")
            return view;
        if (shot == "ridge")
            return {0, -47, 74, 47, .51f, -.31f, 1.f};
        if (shot == "river")
            return {0, -2.8f, 1.17f, -29.4f, 1.32f, .09f, 1.16f};
        if (shot == "shade")
            return {0, 5.8f, RavineGround(5.8f, 8.95f) + 1.62f, 8.95f, 1.09f, .12f, 1.1f};

        // Climb out of shade and bank across the river. Keep angles unwrapped
        // so that the reversal always follows the same direction.
        const std::array keys{K{0, 5.8f, RavineGround(5.8f, 8.95f) + 1.62f, 8.95f, 1.09f, .12f, 1.05f},
                              view,
                              K{0, -7, 31, 8, -.012f, -.29f, 1.05f},
                              K{0, -19, 44, -17, .95f, -.48f, 1.05f},
                              K{0, -12, 56, -48, 1.64f, -.54f, 1.05f},
                              K{0, 24, 71, -53, 2.44f, -.55f, 1.05f},
                              K{0, 38, 86, -20, 3.78f, -.63f, 1.05f},
                              K{0, 25, 70, 21, 5.32f, -.63f, 1.05f},
                              K{0, 2, 43, 22, 6.11f, -.45f, 1.05f},
                              K{0, -3, RavineGround(-3, 15) + 1.65f, 15, 6.43f, -.1f, 1.05f}};
        const float u = std::clamp(progress, 0.f, 1.f) * (keys.size() - 1);
        const auto i = std::min(keys.size() - 2, std::size_t(u));
        const float k = u - float(i);
        auto curve = [&](float K::* member) {
            const float a = keys[i].*member, b = keys[i + 1].*member;
            const float before = keys[i ? i - 1 : i].*member, after = keys[std::min(i + 2, keys.size() - 1)].*member;
            return std::lerp(a, b, k * k * (3 - 2 * k)) +
                   .5f * k * (1 - k) * ((1 - k) * (b - before) - k * (after - a));
        };
        const float x = curve(&K::x), z = curve(&K::z);
        const float y = std::max(curve(&K::y), RavineGround(x, z) + 1.62f);
        return {0, x, y, z, curve(&K::yaw), curve(&K::pitch), curve(&K::fov)};
    }
} // namespace Meadow
