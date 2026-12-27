#include "../src/Route.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace
{
    namespace fs = std::filesystem;
    using namespace Forest;

    // A v1 preview mesh samples a color ramp at texel centers. All templates
    // share one RGB555 palette. Game lighting and wind remain renderer policy.
    void Palette(const fs::path& path)
    {
        std::ofstream out(path);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << R"({"version":1,"id":3999,"kind":"rgba8","width":256,"height":128,"rgba8":[)";
        for (unsigned i = 0; i < 32768; ++i)
        {
            if (i) out << ',';
            for (unsigned shift : {0, 5, 10}) out << ((i >> shift) & 31) * 255 / 31 << ',';
            out << 255;
        }
        out << "]}\n";
        out.close();
    }

    struct MeshWriter
    {
        Site site;
        std::ofstream out;
        unsigned count{};

        static void Triangle(void* context, Vec3 a, Vec3 b, Vec3 c, Vec3 color, unsigned material, Vec3)
        {
            auto& writer = *static_cast<MeshWriter*>(context);
            const auto center = (a + b + c) * (1.f / 3.f);
            if (writer.site == Woodland)
            {
                // The editor's 32 m reference omits the grass and wildflower
                // layer. Keep the terrain, canopy and rock silhouettes intact.
                if (std::abs(center.x) > 16 || std::abs(center.z + 5.5f) > 16 ||
                    material == 3 || material == 5 || material == FernLeaf) return;
            }
            const auto channel = [](float x) { return unsigned(std::clamp(x, 0.f, 1.f) * 31 + .5f); };
            const auto texel = channel(color.x) | channel(color.y) << 5 | channel(color.z) << 10;
            const auto u = (float(texel % 256) + .5f) / 256;
            const auto v = (float(texel / 256) + .5f) / 128;
            for (auto p : {a, b, c})
            {
                if (writer.count++) writer.out << ',';
                writer.out << p.x << ',' << p.y << ',' << p.z << ',' << u << ',' << v;
            }
        }

        void Write(const Grove& grove)
        {
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out.precision(8);
            out << R"({"version":1,"id":)" << unsigned(site) << R"(,"kind":"mesh","texture":3999,"vertices":[)";
            Route::BuildSite(site, grove, Triangle, this);
            out << R"(],"indices":[)";
            for (unsigned i = 0; i < count; ++i)
            {
                if (i) out << ',';
                out << i;
            }
            out << "]}\n";
            out.close();
        }
    };
}

int main(int argc, char** argv)
try
{
    if (argc != 2) throw std::runtime_error("Specify the route asset output directory");
    const fs::path directory(argv[1]);
    fs::create_directories(directory);
    Palette(directory / "palette.asset.json");
    const Grove grove;
    for (auto site : {Woodland, Gate, Crossing, Lantern, Shrine, Brook})
    {
        MeshWriter writer{site, std::ofstream(directory / (std::to_string(unsigned(site)) + ".asset.json"))};
        writer.Write(grove);
    }
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
