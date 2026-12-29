#include <NGIN/Renderer/SurfacePatches.hpp>
#include <limits>
#include <stdexcept>

namespace
{
    using NGIN::Renderer::SurfacePatches;
    using Point = SurfacePatches::Point;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Up(std::size_t) -> Point { return {0, 1, 0}; }

    void TestLayout()
    {
        // Fixed and moving copies of the same floor patch need distinct
        // samples. Their combined table must handle negative coordinates.
        const std::array geometry{
            Point{-1, 0, -1}, Point{1, 0, -1}, Point{1, 0, 1},
            Point{-1, 0, -1}, Point{1, 0, 1}, Point{-1, 0, 1}
        };
        auto coarse = SurfacePatches::Build(geometry, {}, .25f, Up);
        auto fine = SurfacePatches::Build(geometry, geometry, .125f, Up);
        Check(coarse.count == 64 && fine.count == 512, "Surface density or motion separation");
        const auto& table = fine.records;
        Check(table.size() % SurfacePatches::Width == 0, "Surface upload alignment");
        const auto [spacing, mask, offset, count] = table[0];
        Check(spacing == .125f && count == fine.count && offset == mask + 2, "Surface header");
        unsigned seen = 0, moving = 0;
        for (unsigned i = 1; i < unsigned(offset); i++)
        {
            const auto begin = unsigned(table[i][0]), end = unsigned(table[i][1]);
            Check(begin == seen && begin <= end && end <= fine.count, "Surface bucket overlap");
            for (unsigned j = begin; j < end; j++)
            {
                const auto& pos = table.at(unsigned(offset) + 2 * j);
                const auto& n = table.at(unsigned(offset) + 2 * j + 1);
                Check(pos[1] == 0 && n[1] == 1, "Anchor must stay on the surface");
                moving += unsigned(pos[3]);
            }
            seen = end;
        }
        Check(seen == fine.count && moving == 256, "Dropped a mesh group");
    }

    void TestCorner()
    {
        const std::array corner{
            Point{0, 0, 0}, Point{.05f, 0, 0}, Point{0, 0, .05f},
            Point{0, 0, 0}, Point{0, .05f, 0}, Point{0, 0, .05f}
        };
        auto layout = SurfacePatches::Build(corner, {}, .25f, [](std::size_t i) {
            return i == 0 ? Point{0, 1, 0} : Point{1, 0, 0};
        });
        Check(layout.count == 2, "Wall and floor normals were merged");
    }

    void TestParallelPlanes()
    {
        // A prop above a floor. A single representative in this cell would
        // discard one receiver and leave a dark spot underneath the prop.
        const std::array contact{
            Point{0, 0, 0}, Point{.02f, 0, 0}, Point{0, 0, .02f},
            Point{0, .04f, 0}, Point{.02f, .04f, 0}, Point{0, .04f, .02f}
        };
        auto layout = SurfacePatches::Build(contact, {}, .08f, Up);
        Check(layout.count == 2, "Two surfaces in contact must retain separate anchors");
        const auto start = unsigned(layout.records[0][2]);
        Check(std::abs(layout.records[start + 2][1] - layout.records[start][1]) == .04f,
              "Merged distinct receiver planes");
    }

    void TestBadInput()
    {
        const auto reject = [](std::span<const Point> vertices, float spacing) {
            try { (void)SurfacePatches::Build(vertices, {}, spacing, Up); }
            catch (const std::invalid_argument&) { return; }
            throw std::runtime_error("Bad patch inputs accepted");
        };
        std::array points{Point{}, Point{1, 0, 0}, Point{0, 0, 1}};
        reject({}, .1f);
        reject(std::span(points).first(2), .1f);
        reject(points, 0.f);
        reject(points, -.5f);
        reject(points, .000001f);
        reject(points, std::numeric_limits<float>::quiet_NaN());
        points[1][0] = std::numeric_limits<float>::infinity();
        reject(points, .1f);
    }
}

int main()
{
    TestLayout();
    TestCorner();
    TestParallelPlanes();
    TestBadInput();
}
