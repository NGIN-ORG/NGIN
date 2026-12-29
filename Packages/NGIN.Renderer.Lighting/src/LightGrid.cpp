#include "LightGrid.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace NGIN::Renderer::Detail
{
    namespace
    {
        constexpr float Radians = std::numbers::pi_v<float> / 180.f;

        auto Dot(const auto& a, const auto& b) -> float
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        auto Scale(const auto& p, float s) -> Point
        {
            return {p[0] * s, p[1] * s, p[2] * s};
        }

        auto Difference(const auto& a, const auto& b) -> Point
        {
            return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
        }

        auto Unit(Point v) -> Point
        {
            // Rescale before normalising small authored direction vectors.
            const float m = std::max({std::abs(v[0]), std::abs(v[1]), std::abs(v[2])});
            if (!(m > 0)) throw std::invalid_argument("Invalid light direction");
            for (float& x : v) x /= m;
            return Scale(v, 1 / std::sqrt(Dot(v, v)));
        }

        auto Cross(Point a, Point b) -> Point
        {
            return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        }

        auto Pack(Point p, float w) -> Row
        {
            return {p[0], p[1], p[2], w};
        }

        auto Valid(const LightView& view) -> bool
        {
            const auto unit = [](Point p) { return std::abs(Dot(p, p) - 1) < .001f; };
            return std::ranges::all_of(view.eye, [](float x) { return std::isfinite(x); }) &&
                   unit(view.right) && unit(view.up) && unit(view.forward) &&
                   std::abs(Dot(view.forward, view.up)) < .001f && std::abs(Dot(view.forward, view.right)) < .001f &&
                   std::abs(Dot(view.right, view.up)) < .001f && view.aspect > 0 && view.tanHalfFov > 0 &&
                   std::isfinite(1.f / view.tanHalfFov) && std::isfinite(1.f / (view.tanHalfFov * view.aspect)) &&
                   std::isfinite(view.tanHalfFov * view.aspect);
        }

        // Test the full light sphere against the two planes of each tile.
        // Over-inclusion for spots is conservative, even with no opaque depth.
        template<unsigned N> struct Planes
        {
            std::array<Point, N + 1> planes;
            Planes(Point axis, Point forward, float slope)
            {
                for (unsigned i = 0; i <= N; ++i)
                    planes[i] = Unit(Difference(axis, Scale(forward, (2.f * i / N - 1) * slope)));
            }

            auto Range(Point center, float radius) const -> std::pair<unsigned, unsigned>
            {
                unsigned lo = 0, hi = N;
                while (lo < N && Dot(center, planes[lo + 1]) > radius) ++lo;
                while (hi > lo && Dot(center, planes[hi - 1]) < -radius) --hi;
                return {lo, hi};
            }
        };

        // First slice starts at the eye, last extends indefinitely.
        auto Slice(float z) -> unsigned
        {
            return unsigned(std::clamp(std::floor(2 * std::log2(std::max(z, .125f))) + 5.f, 0.f, 15.f));
        }

        // Size against all requested casters, even when a circuit is off.
        // Toggling a light must not change the resolution of the others.
        struct Layout
        {
            unsigned side, columns, rows;
        };

        auto Plan(std::span<const Scene::Light> lights, unsigned budget, unsigned requested) -> Layout
        {
            if (requested != 512 && requested != 1024 && requested != 2048)
                throw std::invalid_argument("Invalid shadow resolution");
            unsigned cubes = 0, spots = 0;
            for (const auto& light : lights)
            {
                if (!light.shadow) continue;
                if (!light.spot || light.outer > 60)
                    ++cubes;
                else
                    ++spots;
            }
            cubes = std::min(cubes, budget);
            const unsigned faces = cubes * 6 + std::min(spots, budget - cubes);
            if (requested > TileSide && faces && faces <= 24)
            {
                const unsigned side = faces <= 6 ? requested : 1024;
                // At most six 2048 tiles or twenty-four 1024 tiles.
                const unsigned columns = std::min(faces, faces <= 6 ? 3u : faces <= 16 ? 4u : 6u);
                return {side, columns, (faces + columns - 1) / columns};
            }
            return {TileSide, 6, (budget + 1) / 2 * 2};
        }

        void AddFaces(std::vector<Face>& faces, const Scene::Light& light, Point direction, unsigned slot,
                      bool cube, Layout layout)
        {
            constexpr std::array<Point, 6> axes{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0},
                                                 {0, 0, 1}, {0, 0, -1}}};
            const bool packed = layout.side > TileSide;
            const float guard = 1 - 8.f / layout.side;
            const float scale = cube ? guard : guard / std::max(.01f, std::tan(light.outer * Radians));
            const float side = cube || packed ? layout.side : 2 * TileSide;
            const float width = float(layout.columns * layout.side);
            const float height = float(layout.rows * layout.side);
            for (unsigned i = 0; i < (cube ? 6u : 1u); ++i)
            {
                const auto f = cube ? axes[i] : direction;
                const auto axis = std::abs(f[1]) < .99f ? Point{0, 1, 0} : Point{0, 0, 1};
                const auto right = Unit(Cross(axis, f));
                const auto up = Cross(f, right);
                const auto index = unsigned(faces.size());
                const auto x = packed ? index % layout.columns : slot % 2 * 3 + i % 3;
                const auto y = packed ? index / layout.columns : slot / 2 * 2 + i / 3;
                const float left = float(x * layout.side), top = float(y * layout.side);
                const Row projection{(2 * left + side) / width - 1, 1 - (2 * top + side) / height,
                                     side / width, side / height};
                faces.push_back({Pack(light.position, light.range), Pack(Scale(right, scale), left),
                                 Pack(Scale(up, scale), top), Pack(f, side), projection});
            }
        }
    }

    auto Face::Rect() const -> Graphics::Rect
    {
        return {unsigned(right[3]), unsigned(up[3]), unsigned(forward[3]), unsigned(forward[3])};
    }

    auto Bounds::Visible(const Face& face, Point offset) const -> bool
    {
        Point relative, nearest;
        for (unsigned k = 0; k < 3; ++k)
        {
            relative[k] = (center[k] + offset[k]) - face.origin[k];
            nearest[k] = std::max(std::abs(relative[k]) - extent[k], 0.f);
        }
        if (Dot(nearest, nearest) > face.origin[3] * face.origin[3]) return false;
        const auto inside = [&](const auto& plane) {
            const auto r = extent[0] * std::abs(plane[0]) + extent[1] * std::abs(plane[1]) +
                           extent[2] * std::abs(plane[2]);
            return Dot(relative, plane) + r >= -.0001f;
        };
        return inside(face.forward) && inside(Difference(face.forward, face.right)) &&
               inside(Difference(face.forward, face.up)) &&
               inside(Difference(face.forward, Scale(face.right, -1))) &&
               inside(Difference(face.forward, Scale(face.up, -1)));
    }

    void LightGrid::Build(std::span<const Scene::Light> lights, const LightView& view,
                          unsigned shadowBudget, bool bruteForce)
    {
        if (shadowBudget > ShadowLimit || !Valid(view) || !Scene::ValidLights(lights))
            throw std::invalid_argument("Invalid clustered lighting inputs");
        const auto active = [](const Scene::Light& light) { return light.enabled && light.intensity > 0; };
        stats = {};
        faces.clear();
        const auto count = unsigned(std::ranges::count_if(lights, active));
        const auto groups = (count + 63) / 64;
        const auto layout = Plan(lights, shadowBudget, view.shadowResolution);
        atlasWidth = layout.columns * layout.side;
        atlasHeight = layout.rows * layout.side;
        data.assign(Masks + Cells * groups, Row{});
        data[0] = Pack(view.eye, float(count));
        data[1] = Pack(view.forward, float(groups));
        data[2] = Pack(view.right, 1 / (view.tanHalfFov * view.aspect));
        data[3] = Pack(view.up, 1 / view.tanHalfFov);
        data[4] = {float(bruteForce), 0, 0, 0};
        const Planes<TilesX> horizontal(view.right, view.forward, view.tanHalfFov * view.aspect);
        const Planes<TilesY> vertical(view.up, view.forward, view.tanHalfFov);
        const auto depthScale = std::sqrt(Dot(view.forward, view.forward));
        std::array<unsigned short, Cells> occupancy{};
        for (const auto& light : lights)
        {
            if (!active(light)) continue;
            const auto index = stats.lights++;
            const auto start = Records + 4 * index;
            const auto direction = light.spot ? Unit(light.direction) : Point{0, -1, 0};
            const float cosine = light.spot ? std::cos(light.outer * Radians) : -1;
            data[start] = Pack(light.position, light.range);
            data[start + 1] = Pack(Scale(light.color, light.intensity), light.radius);
            data[start + 2] = Pack(direction, cosine);
            data[start + 3] = {std::cos(light.inner * Radians), 0, 0, 0};

            if (light.shadow && stats.shadowed < shadowBudget)
            {
                const bool cube = !light.spot || light.outer > 60;
                data[start + 3][1] = float(faces.size());
                data[start + 3][2] = cube ? 2.f : 1.f;
                data[start + 3][3] = view.contactHardening ? light.radius : 0;
                AddFaces(faces, light, direction, stats.shadowed++, cube, layout);
            }
            else if (light.shadow)
                ++stats.unshadowed;

            const auto p = Difference(light.position, view.eye);
            const float z = Dot(p, view.forward);
            const float radius = light.range * 1.0001f + .0001f;
            const auto depthRadius = radius * depthScale;
            if (z + depthRadius <= 0) continue;
            const auto [x0, x1] = horizontal.Range(p, radius);
            const auto [y0, y1] = vertical.Range(p, radius);
            const auto end = Slice(z + depthRadius);
            const auto bit = float(1u << (index % 16));
            for (unsigned k = Slice(z - depthRadius); k <= end; ++k)
                for (unsigned j = y0; j < y1; ++j)
                    for (unsigned i = x0; i < x1; ++i)
                    {
                        const auto cell = i + TilesX * (j + TilesY * k);
                        data[Masks + cell * groups + index / 64][(index / 16) % 4] += bit;
                        ++occupancy[cell];
                        ++stats.memberships;
                    }
        }
        stats.peak = std::ranges::max(occupancy);
        stats.occupied = Cells - unsigned(std::ranges::count(occupancy, 0));
        stats.maskBytes = unsigned(Cells * groups * sizeof(Row));
        stats.faces = unsigned(faces.size());
        if (faces.empty())
            atlasWidth = atlasHeight = 1;
        else
            stats.shadowResolution = layout.side;
        for (unsigned i = 0; i < stats.faces; ++i)
        {
            data[8 + 3 * i] = faces[i].right;
            data[9 + 3 * i] = faces[i].up;
            data[10 + 3 * i] = faces[i].forward;
        }
    }
}
