#pragma once

#include "BakedWorld.hpp"
#include <NGIN/Hashing/FNV.hpp>
#include <bit>
#include <span>
#include <type_traits>

namespace Meadow::Archive
{
    namespace fs = std::filesystem;
    using Bytes = std::vector<unsigned char>;
    using View = std::span<const unsigned char>;
    using Digest = std::uint64_t;
    static_assert(std::endian::native == std::endian::little && sizeof(unsigned) == 4 && sizeof(float) == 4);

    // One 128 m chunk stores a coarse 33x33 surface and all tree records
    // first. The sixteen high-resolution ground grids follow in row order.
    // The pinned 1024 m horizon ring stores only its coarse surface.
    constexpr unsigned Format = 1, Producer = 1;
    constexpr unsigned GroundBytes = 33 * 33 * 13 * 4, TreeBytes = 40;
    constexpr unsigned MaxTrees = 64 + 4 * 8; // 8x8 generated sites + authored quota
    constexpr unsigned MaxChunkBytes = GroundBytes * 17 + MaxTrees * 16 * TreeBytes;
    struct Area
    {
        int x{}, z{};
        bool horizon{};
        [[nodiscard]] auto Count() const -> unsigned { return horizon ? 1u : 16u; }
        [[nodiscard]] auto X(unsigned i) const -> int { return x + int(i % 4) * 32; }
        [[nodiscard]] auto Z(unsigned i) const -> int { return z + int(i / 4) * 32; }
    };

    struct Leaf
    {
        Digest inputs{}, ground{};
        unsigned trees{};
    };

    struct Chunk
    {
        Area area;
        Digest summary{};
        std::array<Leaf, 16> leaves{};
        [[nodiscard]] auto Prefix() const -> unsigned;
        [[nodiscard]] auto Size() const -> unsigned { return Prefix() + (area.horizon ? 0u : 16 * GroundBytes); }
        [[nodiscard]] auto File(const fs::path& folder) const -> fs::path;
    };

    struct Index
    {
        fs::path folder;
        WorldRevision revision;
        std::vector<Chunk> chunks;
        [[nodiscard]] auto HalfX() const -> int { return revision.reach ? 1536 : 512; }
        [[nodiscard]] auto HalfZ() const -> int { return revision.reach ? 2560 : 512; }
    };

    [[nodiscard]] inline auto Hash(View bytes) -> Digest
    {
        return NGIN::Hashing::FNV1a64(bytes.data(), bytes.size());
    }

    // Only fixed-width scalar values enter the stream. Vector lengths and
    // booleans are encoded as uint32, independent of the host ABI.
    inline void Append(Bytes& bytes, auto... fields)
    {
        const auto write = [&]<class T>(T field) {
            static_assert(std::is_arithmetic_v<T> && (sizeof(T) == 4 || sizeof(T) == 8));
            const auto* p = reinterpret_cast<const unsigned char*>(&field);
            bytes.insert(bytes.end(), p, p + sizeof(T));
        };
        (write(fields), ...);
    }

    [[nodiscard]] auto Layout(const fs::path& path, WorldRevision revision) -> Index;
    [[nodiscard]] auto Encode(const Index& index) -> Bytes;
    [[nodiscard]] auto Decode(const fs::path& path, View bytes) -> Index;
    [[nodiscard]] auto Load(const fs::path& path) -> Index;
    [[nodiscard]] auto Unpack(const fs::path& folder, const Chunk& chunk) -> std::vector<BakedPage>;
    [[nodiscard]] auto Pack(Chunk& chunk, std::span<const BakedPage> pages) -> Bytes;
    void Validate(const Index& index);
}
