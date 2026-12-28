#include "Sponza.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace Meadow
{
    auto LoadSponza(const std::filesystem::path& file) -> Geometry
    {
        static_assert(std::endian::native == std::endian::little && sizeof(unsigned) == 4 && sizeof(float) == 4);
        std::ifstream input(file, std::ios::binary);
        auto read = [&](void* dest, std::size_t count) {
            if (!input.read(static_cast<char*>(dest), count))
                throw std::runtime_error("Missing or truncated Sponza asset");
        };
        char magic[8];
        read(magic, sizeof(magic));
        if (std::string_view(magic, sizeof(magic)) != "SPONZA01")
            throw std::runtime_error("Unsupported Sponza asset");

        Geometry scene;
        unsigned vertices = 0, indices = 0;
        for (unsigned i = 0; i < 25; ++i)
        {
            unsigned header[4];
            read(header, sizeof(header));
            const auto [id, nv, ni, maps] = header;
            if (id != (i < 22 ? 200 + i : 300 + i - 22) || !nv || nv > 24110 || !ni || ni > 94308 || ni % 3 ||
                (maps != 0 && maps != 1 && maps != 3) || (id >= 300 && !maps))
                throw std::runtime_error("Invalid Sponza material record");
            auto& mesh = scene.models.emplace_back();
            mesh.id = id;
            mesh.worldSpace = true;
            std::vector<std::array<float, 8>> source(nv);
            read(source.data(), source.size() * sizeof(source.front()));
            mesh.vertices.reserve(nv);
            for (const auto& p : source)
            {
                const auto [x, y, z, nx, ny, nz, u, v] = p;
                const float length2 = nx * nx + ny * ny + nz * nz;
                if (!(std::abs(x) < 20 && std::abs(y) < 15 && std::abs(z) < 12 && std::abs(u) < 33 &&
                      std::abs(v) < 8 && length2 > .99f && length2 < 1.01f))
                    throw std::runtime_error("Invalid Sponza vertex");
                mesh.vertices.push_back({x, y, z, nx, ny, nz, u, v, 1, 1, 1, 0});
            }
            std::vector<std::uint16_t> references(ni);
            read(references.data(), ni * sizeof(std::uint16_t));
            for (auto index : references)
                if (index >= nv)
                    throw std::runtime_error("Invalid Sponza index");
            mesh.indices.assign(references.begin(), references.end());
            auto texture = [&](std::vector<unsigned char>& output) {
                output.resize(512 * 512 * 4);
                read(output.data(), output.size());
            };
            if (maps & 1)
                texture(mesh.albedo);
            if (maps & 2)
                texture(mesh.normal);
            vertices += nv;
            indices += ni;
        }
        if (vertices != 184406 || indices != 262267 * 3 || input.peek() != EOF)
            throw std::runtime_error("Unexpected Sponza content");
        return scene;
    }
    void AddSponzaEmitters(Geometry& scene, Lighting& lighting)
    {
        // Use the same positions, radii and linear radiances for the visible
        // lamps and their solid angles. Leave the imported atrium untouched.
        lighting.sphereEmitters = true;
        lighting.lights = {LocalLight{{-5.8f, 1.22f, 3.14f}, 0, {5.f, .24f, .045f}, .39f},
                           LocalLight{{-4.1f, 1.22f, 4.91f}, 0, {.035f, 1.38f, 6.f}, .39f},
                           LocalLight{{.35f, 1.22f, 3.32f}, 0, {.04f, 3.35f, 1.36f}, .39f},
                           LocalLight{{3.4f, 1.22f, 4.91f}, 0, {5.f, 1.07f, .05f}, .39f}};
        Model stone, glass;
        stone.worldSpace = glass.worldSpace = true;
        stone.id = 222;
        glass.id = 401;
        constexpr unsigned sides = 48;
        for (const auto& lamp : lighting.lights)
        {
            // Revolve the profile of a stepped limestone stand and its globe.
            auto ring = [&](Model& m, float y, float radius, float ny, Point color, bool connect)
            {
                const auto first = unsigned(m.vertices.size());
                const float radial = std::sqrt(std::max(0.f, 1 - ny * ny));
                for (unsigned i = 0; i < sides; ++i)
                {
                    const float phi = i * 2.f * std::numbers::pi_v<float> / sides;
                    const float x = std::cos(phi), z = std::sin(phi);
                    m.vertices.push_back({lamp.position[0] + radius * x, y, lamp.position[2] + radius * z, radial * x,
                                          ny, radial * z, 0, 0, color[0], color[1], color[2], 0});
                    if (connect)
                    {
                        const auto a = first + i, b = first + (i + 1) % sides;
                        m.indices.insert(m.indices.end(), {a - sides, a, b, b, b - sides, a - sides});
                    }
                }
            };
            const Point ivory{.54f, .49f, .41f}, bronze{.22f, .13f, .048f};
            ring(stone, -.04f, .355f, 0, ivory, false);
            ring(stone, .065f, .355f, 0, ivory, true);
            ring(stone, .095f, .315f, .78f, ivory, true);
            ring(stone, .13f, .275f, .48f, ivory, true);
            ring(stone, .145f, .275f, 0, bronze, true);
            ring(stone, .17f, .235f, .4f, bronze, true);
            ring(stone, .21f, .215f, .2f, ivory, true);
            ring(stone, .67f, .195f, 0, ivory, true);
            ring(stone, .71f, .245f, -.6f, ivory, true);
            ring(stone, .74f, .285f, -.65f, ivory, true);
            ring(stone, .78f, .29f, 0, bronze, true);
            ring(stone, .82f, .29f, 0, bronze, true);
            ring(stone, .87f, .21f, .86f, bronze, true);
            ring(stone, .88f, 0, 1, bronze, true);
            for (unsigned i = 0; i <= 24; ++i)
            {
                const float t = std::numbers::pi_v<float> * (float(i) / 24 - .5f);
                ring(glass, lamp.position[1] + lamp.radius * std::sin(t), lamp.radius * std::cos(t), std::sin(t),
                     lamp.intensity, i != 0);
            }
        }
        scene.models.push_back(std::move(stone));
        scene.models.push_back(std::move(glass));
    }
} // namespace Meadow
