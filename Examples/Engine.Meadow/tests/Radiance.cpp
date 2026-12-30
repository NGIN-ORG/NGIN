#include <NGIN/Renderer/Terrain/Radiance.hpp>
#include "../src/Geometry.hpp"
#include <cassert>
#include <cmath>
#include <stdexcept>

int main()
{
    Meadow::Geometry data;
    auto& m = data.models.emplace_back();
    m.worldSpace = true;
    m.id = 217;
    for (unsigned i = 0; i < 17; ++i)
    {
        float x = float((13 * i) % 17);
        for (auto v : {Meadow::Point{x, 0, 0}, Meadow::Point{x + 1, 0, 0}, Meadow::Point{x, 1, 0}})
            m.vertices.push_back({v[0], v[1], v[2], 0, 0, 1, 0, 0, x / 17, 0, 1, 0});
        m.indices.insert(m.indices.end(), {3 * i, 3 * i + 1, 3 * i + 2});
    }
    m.indices.insert(m.indices.end(), {0, 0, 0});
    NGIN::Renderer::Terrain::RayScene tree;
    tree.Append(data);
    m.id = 300;
    tree.Append(data);
    tree.Build();
    auto vertices = tree.Vertices();
    assert(vertices.size() == 51 && tree.nodes.front().next == tree.nodes.size() * 8);
    // Follow the same escape links used in the compute fallback.
    for (unsigned i = 0; i < 17; ++i)
    {
        unsigned hits = 0;
        for (unsigned k = 0; k < tree.nodes.size();)
        {
            auto node = tree.nodes.at(k);
            assert((node.next >> 3) > k && (node.next >> 3) <= tree.nodes.size());
            bool skip = i + .5f < node.lower[0] || i + .5f > node.upper[0];
            if (!skip)
                for (unsigned j = 0; j < (node.next & 7); ++j)
                {
                    const auto id = node.first + j;
                    auto t = tree.triangles.at(id);
                    assert(vertices.at(id * 3) == t.a && vertices.at(id * 3 + 2)[1] == 1 && t.normal[2] == 1);
                    if (t.a[0] == float(i))
                    {
                        assert(std::abs(t.red - float(i) / 17) < .00001f);
                        ++hits;
                    }
                }
            k = skip || (node.next & 7) ? node.next >> 3 : k + 1;
        }
        assert(hits == 1);
    }
    m.id = 210;
    m.indices.pop_back();
    try
    {
        tree.Append(data);
    }
    catch (const std::runtime_error&)
    {
        return 0;
    }
    return 1;
}
