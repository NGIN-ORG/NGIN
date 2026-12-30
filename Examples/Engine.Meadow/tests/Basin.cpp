#include "Basin.hpp"
#include <NGIN/Renderer/Terrain/Tile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <vector>

namespace
{
    using namespace Meadow;

    void Check(bool ok, const char* message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }

    // L1 and L2 retain discrete rocks but omit the loose gravel. For each
    // connected component, at least one vertex must enter the bank.
    void RockContact(const Model& rock)
    {
        std::vector<unsigned> parent(rock.vertices.size());
        std::iota(parent.begin(), parent.end(), 0u);
        auto find = [&](unsigned i) {
            while (parent[i] != i)
            {
                parent[i] = parent[parent[i]];
                i = parent[i];
            }
            return i;
        };
        for (std::size_t i = 0; i < rock.indices.size(); i += 3)
        {
            const auto first = find(rock.indices[i]);
            parent[find(rock.indices[i + 1])] = first;
            parent[find(rock.indices[i + 2])] = first;
        }
        std::vector<bool> grounded(rock.vertices.size());
        for (unsigned i = 0; i < rock.vertices.size(); ++i)
        {
            const auto& v = rock.vertices[i];
            if (v.y <= BasinHeight(v.x, v.z))
                grounded[find(i)] = true;
        }
        for (const auto i : rock.indices)
            Check(grounded[find(i)], "Rock detached from cliff or bank");
    }

    auto Sample(Tile tile, std::size_t& peak) -> Geometry
    {
        Geometry world;
        BuildBasin(tile, world);
        Check(!world.models.empty() && world.models.front().id == 115, "Missing soil");
        std::size_t count = 0;
        for (const auto& model : world.models)
        {
            Check(model.id != 106, "Grass cards still included in a terrain tile");
            Check(model.worldSpace && !model.indices.empty() && model.indices.size() % 3 == 0, "Invalid triangle set");
            count += model.vertices.size();
            for (auto i : model.indices)
                Check(i < model.vertices.size(), "Invalid terrain index");
            for (const auto& v : model.vertices)
            {
                Check(std::isfinite(v.x + v.y + v.z + v.nx + v.ny + v.nz + v.u + v.v + v.wind + v.r + v.g + v.b),
                      "Non-finite terrain");
                if (model.id == 117)
                    Check(v.y == 0 && v.r >= 0, "River level or depth drift");
                if (model.id == 115)
                    Check(v.u >= 0 && v.u <= 1 && v.v >= 0 && v.v <= 1 && v.wind <= 0 && v.wind >= -1,
                          "Invalid path, soil or density weight");
                if (model.id == 116)
                    Check(v.u >= 0 && v.u <= 1, "Invalid moss weight");
                if (model.id == 107)
                    Check(!tile.level && v.wind >= 0 && v.wind <= 1.5f, "Invalid ground cover");
                if (model.id == 101)
                    Check(tile.level <= 1 && v.wind == 0, "Fallen branches must stay still");
                if (model.id == 121)
                    Check(tile.level <= 1 && v.wind == 0 && std::hypot(v.u - .5f, v.v - .5f) < .501f,
                          "Invalid trunk section UV");
            }
            if (model.id == 116 && tile.level)
                RockContact(model);
            if (model.id == 120)
            {
                Check(!tile.level && model.vertices.size() % 9 == 0, "Broken leaf patch");
                for (std::size_t k = 0; k < model.vertices.size(); k += 9)
                {
                    const auto* p = model.vertices.data() + k;
                    const auto u = int(p->u * 3), v = int(p->v * 2);
                    for (unsigned j = 0; j < 9; ++j)
                    {
                        Check(p[j].u > 0 && p[j].u < 1 && p[j].v > 0 && p[j].v < 1 && int(p[j].u * 3) == u &&
                                  int(p[j].v * 2) == v,
                              "Leaf crossed atlas cell");
                        if (j >= 3)
                            Check(p[j].v < p[j - 3].v, "Leaf points toward root");
                    }
                    Check(p->wind == 0 && p[4].wind >= 0 && p[8].wind >= p[4].wind, "Instability at leaf anchor");
                }
            }
        }
        peak = std::max(peak, count);
        return world;
    }

    void GrassPlacement()
    {
        Check(GrassDensity(0, -35) == 0 && GrassDensity(-72, 88) == 0, "Grass in water or on trail");
        Check(GrassDensity(0, 16) > .4f, "Lookout pasture is bare");
        for (const Tile tile : {Tile{-96, 64, 32, 0}, Tile{0, 0, 32, 0}, Tile{-32, -64, 32, 0}, Tile{0, -64, 64, 1},
                                Tile{-128, -128, 128, 2}, Tile{-512, -512, 1024, 5}})
        {
            Geometry world;
            GrassGrid grid{};
            BuildBasin(tile, world, &grid);
            const auto& ground = world.models.front();
            const float step = tile.size / 32;
            for (unsigned x = 0; x <= 32; ++x)
                for (unsigned z = 0; z <= 32; ++z)
                {
                    const auto& sample = grid.samples[z][x];
                    const float px = tile.x + x * step, pz = tile.z + z * step;
                    const Vertex *lo = nullptr, *hi = nullptr;
                    for (const auto& v : ground.vertices)
                        if (v.x == px)
                        {
                            if (v.z <= pz && (!lo || v.z > lo->z || (v.z == lo->z && v.y > lo->y)))
                                lo = &v;
                            if (v.z >= pz && (!hi || v.z < hi->z || (v.z == hi->z && v.y > hi->y)))
                                hi = &v;
                        }
                    Check(hi && lo, "Grass sample beyond terrain");
                    const float t = lo == hi ? 0 : (pz - lo->z) / (hi->z - lo->z);
                    Check(std::abs(sample.height - std::lerp(lo->y, hi->y, t)) < .0001f,
                          "Grass sample detached from terrain triangle");
                    const float density = -std::lerp(lo->wind, hi->wind, t);
                    Check(std::abs(sample.density - density) < .0001f || (tile.level && sample.density == 0),
                          "Invalid supported density");
                    if (!tile.level)
                        Check(std::abs(sample.density - GrassDensity(px, pz)) < .0001f, "Grass density mismatch");
                }
            const auto& m = world.models.front();
            for (unsigned k = 0; k < m.indices.size(); k += 3)
            {
                const auto& a = m.vertices[m.indices[k]];
                const auto& b = m.vertices[m.indices[k + 1]];
                const auto& c = m.vertices[m.indices[k + 2]];
                if ((a.x == b.x && a.x == c.x) || (a.z == b.z && a.z == c.z))
                    continue;
                const float x = ((a.x + b.x + c.x) / 3 - tile.x) / step, z = ((a.z + b.z + c.z) / 3 - tile.z) / step;
                const int i = std::clamp(int(x), 0, 31), j = std::clamp(int(z), 0, 31);
                auto at = [&](float GrassSample::* field) {
                    const auto& s = grid.samples;
                    const float p = s[j][i].*field, q = s[j][i + 1].*field, r = s[j + 1][i + 1].*field,
                                t = s[j + 1][i].*field;
                    const float u = x - i, v = z - j;
                    return p + (u > v ? u * (q - p) + v * (r - q) : u * (r - t) + v * (t - p));
                };
                Check(at(&GrassSample::density) == 0 || at(&GrassSample::height) <= (a.y + b.y + c.y) / 3 + .12f,
                      "Grass above unsupported river ledge");
            }
        }
    }

    void PersistentDetail()
    {
        // Every parent trunk and rock vertex must still exist in the union
        // of the four child tiles even after adding twigs and loose gravel.
        std::size_t peak{};
        for (auto anchor : {std::array{-128.f, 64.f}, std::array{0.f, -64.f}})
        {
            const auto parent = Sample({anchor[0], anchor[1], 64, 1}, peak);
            std::set<std::array<float, 4>> children;
            for (float dx : {0.f, 32.f})
                for (float dz : {0.f, 32.f})
                {
                    const auto child = Sample({anchor[0] + dx, anchor[1] + dz, 32, 0}, peak);
                    for (const auto& model : child.models)
                        if (model.id == 116 || model.id == 101 || model.id == 121)
                            for (const auto& v : model.vertices)
                                children.insert({float(model.id), v.x, v.y, v.z});
                }
            bool wood = false, moss = false, cap = false;
            for (const auto& model : parent.models)
                if (model.id == 116 || model.id == 101 || model.id == 121)
                    for (const auto& v : model.vertices)
                    {
                        Check(children.contains({float(model.id), v.x, v.y, v.z}),
                              "Rock or deadwood moved on refinement");
                        wood |= model.id == 101;
                        cap |= model.id == 121;
                        moss |= model.id == 116 && v.u > .5f;
                    }
            Check(moss && ((wood && cap) || anchor[1] < 0), "Missing moss or trail deadwood");
        }
    }

    auto Edge(const Model& m, bool alongZ, float axis) -> std::vector<Vertex>
    {
        std::vector<Vertex> edge;
        for (const auto& v : m.vertices)
            if ((alongZ ? v.x : v.z) == axis && std::abs(v.y - BasinHeight(v.x, v.z)) < .001f)
                edge.push_back(v);
        return edge;
    }

    void Seam(const Geometry& a, const Geometry& b, bool alongZ, float axis)
    {
        const auto first = Edge(a.models[0], alongZ, axis), second = Edge(b.models[0], alongZ, axis);
        Check(first.size() >= 33 && first.size() == second.size(), "Missing bank or terrain edge");
        for (std::size_t i = 0; i < first.size(); ++i)
            Check(!std::memcmp(&first[i], &second[i], sizeof(Vertex)), "Mismatched adjacent terrain vertices");
    }

    // Both sides are piecewise linear. Test every break point on each side
    // against the height interval actually covered by the opposite skirt.
    void MixedSeam(const Geometry& a, const Geometry& b, bool alongZ, float axis)
    {
        struct Interval
        {
            float low, high;
        };
        auto profile = [&](const Geometry& g) {
            std::map<float, Interval> edge;
            for (const auto& v : g.models.front().vertices)
                if ((alongZ ? v.x : v.z) == axis)
                {
                    auto& s = edge.try_emplace(alongZ ? v.z : v.x, Interval{v.y, v.y}).first->second;
                    s.low = std::min(s.low, v.y);
                    s.high = std::max(s.high, v.y);
                }
            Check(edge.size() >= 33, "Incomplete edge profile");
            return edge;
        };
        auto overlaps = [](const auto& source, const auto& other) {
            unsigned samples = 0;
            for (const auto& [x, strip] : source)
            {
                if (x < other.begin()->first || x > other.rbegin()->first)
                    continue;
                const auto right = other.lower_bound(x);
                const auto left = right == other.begin() ? right : std::prev(right);
                const float f = right == left ? 0 : (x - left->first) / (right->first - left->first);
                const float bottom = std::lerp(left->second.low, right->second.low, f);
                const float top = std::lerp(left->second.high, right->second.high, f);
                Check(top >= strip.low && bottom <= strip.high, "Open edge between different detail levels");
                ++samples;
            }
            Check(samples >= 17, "Neighbour profiles do not meet");
        };
        const auto first = profile(a), second = profile(b);
        overlaps(first, second);
        overlaps(second, first);
    }

    void Routes()
    {
        for (const auto shot : {"trail", "bank", "alpine", "lookout"})
        {
            const auto eye = BasinCamera(shot, 0, true);
            Check(eye.y > std::max(0.f, BasinHeight(eye.x, eye.z)) + 1.4f, "Camera below the surface");
        }
        for (const bool large : {false, true})
        {
            auto last = BasinCamera("flight", 0, large);
            float maxSpeed = 0, maxClimb = 0, previousClimb = 0;
            for (int i = 1; i <= 5400; ++i)
            {
                const auto eye = BasinCamera("flight", i / 5400.f, large);
                Check(std::abs(eye.x) < (large ? 1500 : 500) && std::abs(eye.z) < (large ? 2500 : 500),
                      "Flight left map");
                Check(eye.y >= std::max(0.f, BasinHeight(eye.x, eye.z)) + 1.6f, "Ground intersection");
                Check(std::abs(eye.yaw - last.yaw) < .02f && std::abs(eye.pitch - last.pitch) < .02f, "Camera cut");
                maxSpeed = std::max(maxSpeed, 60 * std::hypot(eye.x - last.x, eye.z - last.z));
                const float climb = 60 * (eye.y - last.y);
                Check(std::abs(climb - previousClimb) < .5f, "Abrupt vertical correction");
                previousClimb = climb;
                maxClimb = std::max(maxClimb, std::abs(climb));
                last = eye;
            }
            Check(maxSpeed < (large ? 205 : 80), "Camera discontinuity");
            std::cout << (large ? "Reach" : "Sector") << " 5400 poses, peak horizontal / vertical speed " << maxSpeed
                      << " / " << maxClimb << " m/s\n";
        }
    }

    void Rebuild(Tile tile)
    {
        std::size_t peak{};
        const auto a = Sample(tile, peak);
        (void)Sample({-32, -64, 32, 0}, peak);
        const auto b = Sample(tile, peak);
        Check(a.models.size() == b.models.size(), "Terrain material count changed");
        for (std::size_t i = 0; i < a.models.size(); ++i)
        {
            const auto& m = a.models[i];
            const auto& n = b.models[i];
            Check(m.id == n.id && m.indices == n.indices && m.vertices.size() == n.vertices.size(),
                  "Rebuilt terrain topology changed");
            Check(!std::memcmp(m.vertices.data(), n.vertices.data(), m.vertices.size() * sizeof(Vertex)),
                  "Rebuilt terrain changed");
        }
    }
} // namespace

int main()
try
{
    Routes();
    GrassPlacement();
    PersistentDetail();
    Rebuild({0, 0, 32, 0});
    Rebuild({-128, -128, 128, 2});
    Check(BasinHeight(0, -35) < 0 && BasinWoods(0, -35) == 0, "Invalid channel");
    Check(BasinWoods(0, 16) == 0 && BasinWoods(-72, 88) == 0, "Obstructed landing");
    float high = -1;
    for (int z = -2480; z <= 2480; z += 40)
        for (int x = -1480; x <= 1480; x += 40)
        {
            float y;
            const auto cover = BasinWoods(float(x), float(z), y);
            Check(cover >= 0 && cover <= 1 && y == BasinHeight(float(x), float(z)),
                  "Terrain disagrees with tree anchors");
            high = std::max(high, y);
        }
    Check(high > 150, "Expected distant high ground");
    std::cout << "Highest sampled ground " << high << " m\n";
    for (unsigned level = 0; level <= 5; ++level)
    {
        const float side = float(32u << level);
        std::size_t peak{};
        for (auto anchor : std::array<std::array<float, 2>, 6>{
                 {{0, -35}, {46, 12}, {-72, 88}, {495, 647}, {-1007, -1652}, {-1450, 1944}}})
        {
            const float x = std::floor((anchor[0] + 512) / side) * side - 512;
            const float z = std::floor((anchor[1] + 512) / side) * side - 512;
            const auto a = Sample({x, z, side, level}, peak);
            if (x + side < 1536)
                Seam(a, Sample({x + side, z, side, level}, peak), true, x + side);
            if (z + side < 2560)
                Seam(a, Sample({x, z + side, side, level}, peak), false, z + side);
            if (level)
            {
                std::size_t nextPeak{};
                for (int half : {0, 1})
                {
                    const float step = side * .5f;
                    if (x + side < 1536)
                        MixedSeam(a, Sample({x + side, z + step * half, step, level - 1}, nextPeak), true, x + side);
                    if (z + side < 2560)
                        MixedSeam(a, Sample({x + step * half, z + side, step, level - 1}, nextPeak), false, z + side);
                }
            }
        }
        std::cout << "L" << level << " peak terrain vertices " << peak << "\n";
        Check(peak < (level == 0   ? 26000
                      : level == 1 ? 16000
                      : level == 2 ? 14000
                                   : 4096),
              "Unexpected tile complexity");
    }
    Model blades;
    GrassMap(blades);
    Check(blades.albedo.size() == 512 * 512 * 4, "Grass mask shape");
    unsigned coverage = 0;
    for (unsigned i = 3; i < blades.albedo.size(); i += 4)
        coverage += blades.albedo[i] > 109;
    Check(coverage > 20000 && coverage < 166000, "Grass mask coverage out of range");
    std::cout << "Grass mask " << coverage << "/262144 covered. Basin checks passed.\n";
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
