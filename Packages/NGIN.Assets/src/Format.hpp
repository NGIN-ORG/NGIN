#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Hashing/FNV.hpp>
#include <bit>
#include <cstring>
#include <limits>

namespace NGIN::Assets::Format
{
    constexpr UInt32 Magic = 0x5041474e; // NGAP
    constexpr UInt32 Version = 1;
    constexpr UInt32 VertexStride = 5 * sizeof(F32);

    enum class Kind : UInt32 { Texture = 1, Mesh = 2, MaterialMesh = 3 };
    static_assert(sizeof(Material) == 72 && std::is_trivially_copyable_v<Material>);

    // All fields are fixed width, with no padding. Read with memcpy even on
    // aligned storage: a mapped file doesn't contain live C++ objects.
    struct Header
    {
        UInt32 magic, version, count, checksum;
    };

    struct Entry
    {
        UInt64 id, revision, texture;
        UInt32 offset, size;
        Kind kind;
        UInt32 first, second; // width and height, or vertex and index counts
        UInt32 checksum;
    };

    static_assert(std::endian::native == std::endian::little);
    static_assert(sizeof(F32) == 4 && std::numeric_limits<F32>::is_iec559);
    static_assert(sizeof(Header) == 16 && sizeof(Entry) == 48);

    inline auto Checksum(std::span<const Byte> bytes) noexcept -> UInt32
    {
        return Hashing::FNV1a32(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    template<typename T>
    auto Read(std::span<const Byte> bytes, UIntSize offset) noexcept -> T
    {
        T value;
        std::memcpy(&value, bytes.data() + offset, sizeof(T));
        return value;
    }

    inline auto Find(std::span<const Byte> bytes, UInt64 id) noexcept -> Utilities::Optional<Entry>
    {
        UIntSize left = 0, right = Read<Header>(bytes, 0).count;
        while (left < right)
        {
            const auto middle = left + (right - left) / 2;
            const auto entry = Read<Entry>(bytes, sizeof(Header) + middle * sizeof(Entry));
            if (entry.id == id) return entry;
            if (entry.id < id) left = middle + 1;
            else right = middle;
        }
        return {};
    }
}
