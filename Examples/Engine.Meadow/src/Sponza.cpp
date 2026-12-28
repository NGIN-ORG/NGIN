#include "Sponza.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string_view>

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
} // namespace Meadow
