#pragma once

#include "Tile.hpp"
#include <NGIN/Graphics/Types.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace NGIN::Renderer::Terrain
{
    struct TileMesh
    {
        static constexpr unsigned Vertices = 64, Triangles = 64, Lanes = 32;
        std::vector<unsigned> words;
        unsigned groups{};
    };

    [[nodiscard]] inline auto SupportsTileMesh(const NGIN::Graphics::DeviceInfo& info, unsigned groups = 1) -> bool
    {
        const auto& limits = info.meshLimits;
        return info.meshShaders && info.maxMeshVertices >= TileMesh::Vertices &&
               info.maxMeshPrimitives >= TileMesh::Triangles && limits.maxInvocations >= TileMesh::Lanes &&
               limits.maxSize[0] >= TileMesh::Lanes && limits.maxSize[1] && limits.maxSize[2] && groups &&
               groups <= limits.maxGroups[0] && limits.maxGroups[1] && limits.maxGroups[2] &&
               groups <= limits.maxTotalGroups;
    }

    // Keep source triangle order (including coplanar foliage) so that either path
    // can consume the same page. One descriptor per meshlet precedes a pool of
    // vertex references and packed local triangles. No duplicate vertex payload.
    [[nodiscard]] inline auto BuildTileMesh(std::span<const TileVertex> vertices, std::span<const unsigned> indices)
        -> TileMesh
    {
        constexpr unsigned header = 8;
        // Even entirely disconnected triangles fit at least 21 per full group.
        constexpr unsigned minimum = std::min(TileMesh::Vertices / 3, TileMesh::Triangles);
        const auto triangles = indices.size() / 3;
        const auto maxGroups = triangles / minimum + (triangles % minimum != 0);
        if (indices.size() % 3 || maxGroups * header + 4ull * triangles > std::numeric_limits<unsigned>::max())
            throw std::runtime_error("Invalid landscape meshlet index count");

        TileMesh result;
        auto& words = result.words;
        words.reserve(maxGroups * header + triangles + std::min(indices.size(), vertices.size() * 2));
        words.resize(maxGroups * header);
        constexpr std::uint8_t missing = 255;
        std::vector<std::uint8_t> local(vertices.size(), missing);
        std::array<unsigned, TileMesh::Vertices> source;
        std::array<unsigned, TileMesh::Triangles> packed;
        std::size_t next = 0;
        while (next < indices.size())
        {
            std::array<float, 3> low, high;
            low.fill(std::numeric_limits<float>::max());
            high.fill(std::numeric_limits<float>::lowest());
            unsigned count = 0, faces = 0;
            while (next < indices.size() && faces < TileMesh::Triangles)
            {
                const auto* ids = indices.data() + next;
                unsigned needed = 0;
                for (int i = 0; i < 3; ++i)
                {
                    if (ids[i] >= vertices.size())
                        throw std::runtime_error("Landscape meshlet index out of bounds");
                    if (local[ids[i]] == missing && (i == 0 || ids[i] != ids[0]) && (i < 2 || ids[i] != ids[1]))
                        ++needed;
                }
                if (count + needed > TileMesh::Vertices)
                    break;
                unsigned corners = 0;
                for (int i = 0; i < 3; ++i)
                {
                    auto& slot = local[ids[i]];
                    if (slot == missing)
                    {
                        slot = static_cast<std::uint8_t>(count);
                        source[count++] = ids[i];
                        const auto& v = vertices[ids[i]].v;
                        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
                            throw std::runtime_error("Invalid landscape meshlet position");
                        const std::array position{v.x, v.y, v.z};
                        for (int j = 0; j < 3; ++j)
                        {
                            low[j] = std::min(low[j], position[j]);
                            high[j] = std::max(high[j], position[j]);
                        }
                    }
                    corners |= unsigned(slot) << (8 * i);
                }
                packed[faces++] = corners;
                next += 3;
            }

            // Ground cover may sink during the transition to coarse cells.
            low[1] -= 1.5f;
            const auto base = header * result.groups++;
            for (int i = 0; i < 3; ++i)
            {
                words[base + i] = std::bit_cast<unsigned>(.5f * (low[i] + high[i]));
                // Include wind displacement and roundoff in the conservative bounds.
                words[base + 3 + i] = std::bit_cast<unsigned>(.5f * (high[i] - low[i]) + .5f);
            }
            words[base + 6] = unsigned(words.size());
            words[base + 7] = count | (faces << 8);
            words.insert(words.end(), source.begin(), source.begin() + count);
            words.insert(words.end(), packed.begin(), packed.begin() + faces);
            for (unsigned i = 0; i < count; ++i)
                local[source[i]] = missing;
        }
        return result;
    }
} // namespace NGIN::Renderer::Terrain
