#pragma once

#include <NGIN/Assets/Material.hpp>
#include <NGIN/Utilities/Expected.hpp>
#include <NGIN/Utilities/Optional.hpp>
#include <span>
#include <string_view>

namespace NGIN::Assets
{
    struct AssetId
    {
        UInt64 value{};
        auto operator==(const AssetId&) const -> bool = default;
    };

    struct TextureView
    {
        UInt64 revision;
        UInt32 width, height;
        std::span<const Byte> rgba8;
    };

    struct Material
    {
        MaterialParameters parameters;
        AssetId normal, orm;
        MaterialTemplate shading{MaterialTemplate::Palette};
        UInt32 reserved{};
    };

    struct MeshView
    {
        UInt64 revision;
        AssetId texture;
        UInt32 vertexCount, indexCount;
        // Interleaved XYZ UV floats and triangle-list UInt32 indices, little endian.
        std::span<const Byte> vertices, indices;
        Material material{};
    };

    // All views borrow immutable storage. Keep it alive until the last view expires.
    class PackView
    {
    public:
        [[nodiscard]] static auto Open(std::span<const Byte> bytes) noexcept
            -> Utilities::Expected<PackView, std::string_view>;
        [[nodiscard]] auto Texture(AssetId id) const noexcept -> Utilities::Optional<TextureView>;
        [[nodiscard]] auto Mesh(AssetId id) const noexcept -> Utilities::Optional<MeshView>;
        [[nodiscard]] auto Count() const noexcept -> UIntSize;
        // All cooked IDs in ascending order, including unreferenced assets.
        [[nodiscard]] auto IdAt(UIntSize index) const noexcept -> Utilities::Optional<AssetId>;

    private:
        explicit PackView(std::span<const Byte> bytes) noexcept : m_bytes(bytes) {}
        std::span<const Byte> m_bytes;
    };
}
