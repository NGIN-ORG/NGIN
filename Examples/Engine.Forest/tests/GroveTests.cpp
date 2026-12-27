#include "../src/Grove.hpp"

#include <bit>
#include <cstdio>
#include <stdexcept>

namespace
{
    using namespace Forest;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    struct Stats
    {
        unsigned counts[9]{}, triangles = 0, signature = 0, anchoredBlades = 0;

        static void Visit(void* data, Vec3 a, Vec3 b, Vec3 c, Vec3 tint, unsigned material, Vec3 growth)
        {
            auto& stats = *static_cast<Stats*>(data);
            const auto n = Cross(b - a, c - a);
            Check(std::isfinite(n.x + n.y + n.z) && n.x * n.x + n.y * n.y + n.z * n.z > 0, "Invalid triangle");
            Check(material < 9, "Unexpected material ID");
            if (material == 0 || material == 6) Check(n.y > 0, "Terrain winding");
            for (float weight : {growth.x, growth.y, growth.z})
                Check(weight >= 0 && weight <= 1, "Growth weight range");
            if (material == 3 && growth.x == 0 && growth.y == 1 && growth.z == 0)
            {
                Check(b.y > a.y && b.y > c.y, "Grass roots must be below flexible tips");
                ++stats.anchoredBlades;
            }
            ++stats.counts[material];
            ++stats.triangles;
            for (const auto p : {a, b, c, tint, growth})
                for (const float v : {p.x, p.y, p.z})
                    stats.signature = (stats.signature ^ std::bit_cast<unsigned>(v)) * 16777619u;
        }
    };

    auto Inspect(const Grove& grove, bool voxel) -> Stats
    {
        Stats stats;
        grove.BuildGrove(voxel, Stats::Visit, &stats);
        return stats;
    }
}

int main()
{
    try
    {
        Grove grove;
        const auto woods = Inspect(grove, false), blocks = Inspect(grove, true);
        std::printf("Grove triangles %u, voxel triangles %u\n", woods.triangles, blocks.triangles);
        Check(woods.triangles < 260000 && blocks.triangles < 260000, "Demo triangle budget");
        for (int i = 0; i < 7; ++i) Check(woods.counts[i], "Missing material");
        Check(woods.counts[8], "Missing cut wood");
        Check(woods.anchoredBlades >= 54000, "Missing anchored grass");
        Check(!woods.counts[7] && blocks.counts[7] == blocks.triangles && blocks.triangles, "World isolation");
        Check(!grove.Undo() && !grove.Redo(), "New world history");
        const auto x = Trail(6), y = grove.Ground(x, 6, true);
        const Vec3 eye{x, y + 2, 6}, down{0, -1, 0};
        Check(!grove.EditVoxel(eye, {}, false), "Zero ray");
        Check(!grove.EditVoxel({x, y + 12, 6}, down, false), "Out of reach");
        Check(!grove.EditVoxel({x, y + .02f, 6}, down, true), "Cannot place inside camera");
        Check(grove.EditVoxel(eye, down, false) && grove.Ground(x, 6, true) < y, "Excavation");
        Check(grove.Undo() && grove.Ground(x, 6, true) == y, "Undo excavation");
        Check(grove.Redo() && grove.Ground(x, 6, true) < y, "Redo excavation");
        Check(grove.Undo() && grove.EditVoxel(eye, down, true) && grove.Ground(x, 6, true) > y, "New placement");
        Check(!grove.Redo(), "An edit invalidates redo");
        Check(Inspect(grove, true).signature != blocks.signature, "Edited block mesh");
        Check(Inspect(grove, false).signature == woods.signature, "Edits affected the original grove");
        grove.ResetVoxels();
        Check(!grove.Undo() && Inspect(grove, true).signature == blocks.signature, "Reset voxel field");
        for (int i = 0; i < 260; ++i)
        {
            Check(grove.EditVoxel(eye, down, false), "History excavation");
            Check(grove.EditVoxel(eye, down, true), "History placement");
        }
        int retained = 0;
        while (grove.Undo()) ++retained;
        Check(retained == 512 && grove.Ground(x, 6, true) == y, "Bounded edit history");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
