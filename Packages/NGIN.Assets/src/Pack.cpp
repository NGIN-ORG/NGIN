#include "Format.hpp"

#include <cmath>

namespace NGIN::Assets
{
    using namespace Format;

    auto PackView::Open(std::span<const Byte> bytes) noexcept -> Utilities::Expected<PackView, std::string_view>
    {
        using Error = Utilities::Unexpected<std::string_view>;
        if (bytes.size() < sizeof(Header)) return Error("Truncated asset pack header");
        if (bytes.size() > UINT32_MAX) return Error("Asset pack exceeds version 1 size limit");
        const auto header = Read<Header>(bytes, 0);
        if (header.magic != Magic) return Error("Invalid asset pack magic");
        if (header.version != Version) return Error("Unsupported asset pack version");
        if (!header.count || header.count > (bytes.size() - sizeof(Header)) / sizeof(Entry))
            return Error("Invalid asset table size");

        UIntSize offset = sizeof(Header) + header.count * sizeof(Entry);
        if (Checksum(bytes.subspan(sizeof(Header), offset - sizeof(Header))) != header.checksum)
            return Error("Asset table checksum mismatch");

        UInt64 previous = 0;
        for (UIntSize i = 0; i < header.count; ++i)
        {
            const auto entry = Read<Entry>(bytes, sizeof(Header) + i * sizeof(Entry));
            if (entry.id <= previous) return Error("Asset IDs must be positive, unique and sorted");
            previous = entry.id;
            if (entry.offset != offset || entry.size > bytes.size() - offset || !entry.first || !entry.second)
                return Error("Invalid asset chunk bounds");
            const auto payload = bytes.subspan(offset, entry.size);
            if (Checksum(payload) != entry.checksum) return Error("Asset payload checksum mismatch");
            offset += entry.size;
            if (entry.kind == Kind::Texture)
            {
                if (entry.texture || entry.size % 4 || UInt64(entry.first) * entry.second != entry.size / 4)
                    return Error("Invalid RGBA8 texture dimensions or dependency");
            }
            else if (entry.kind == Kind::Mesh || entry.kind == Kind::MaterialMesh)
            {
                const auto vertexBytes = UInt64(entry.first) * VertexStride;
                const auto end = vertexBytes + UInt64(entry.second) * sizeof(UInt32);
                if (entry.second % 3 || end + (entry.kind == Kind::MaterialMesh ? sizeof(Material) : 0) != entry.size)
                    return Error("Invalid indexed triangle mesh size");
                if (entry.kind == Kind::MaterialMesh)
                {
                    const auto surface = Read<Material>(payload, UIntSize(end));
                    if (!surface.parameters.Valid() || surface.shading < MaterialTemplate::Standard ||
                        surface.shading > MaterialTemplate::Foliage || surface.reserved)
                        return Error("Invalid material parameters");
                    for (auto dep : {surface.normal, surface.orm})
                        if (dep.value)
                        {
                            const auto image = Find(bytes, dep.value);
                            if (!image || image->kind != Kind::Texture) return Error("Missing texture for material");
                        }
                }
                const auto texture = Find(bytes, entry.texture);
                if (!texture || texture->kind != Kind::Texture) return Error("Missing texture for mesh");
                for (UIntSize j = 0; j < vertexBytes; j += sizeof(F32))
                    if (!std::isfinite(Read<F32>(payload, j))) return Error("Non-finite mesh vertex");
                for (UIntSize j = static_cast<UIntSize>(vertexBytes); j < end; j += sizeof(UInt32))
                    if (Read<UInt32>(payload, j) >= entry.first) return Error("Mesh index out of bounds");
            }
            else return Error("Unknown asset kind");
        }
        if (offset != bytes.size()) return Error("Unexpected trailing bytes in asset pack");
        return PackView(bytes);
    }

    auto PackView::Count() const noexcept -> UIntSize
    {
        return Read<Header>(m_bytes, 0).count;
    }

    auto PackView::IdAt(UIntSize index) const noexcept -> Utilities::Optional<AssetId>
    {
        if (index >= Count()) return {};
        return AssetId{Read<Entry>(m_bytes, sizeof(Header) + index * sizeof(Entry)).id};
    }

    auto PackView::Texture(AssetId id) const noexcept -> Utilities::Optional<TextureView>
    {
        const auto entry = Find(m_bytes, id.value);
        if (!entry || entry->kind != Kind::Texture) return {};
        return TextureView{entry->revision, entry->first, entry->second, m_bytes.subspan(entry->offset, entry->size)};
    }

    auto PackView::Mesh(AssetId id) const noexcept -> Utilities::Optional<MeshView>
    {
        const auto entry = Find(m_bytes, id.value);
        if (!entry || (entry->kind != Kind::Mesh && entry->kind != Kind::MaterialMesh)) return {};
        const auto data = m_bytes.subspan(entry->offset, entry->size);
        const auto split = entry->first * VertexStride;
        return MeshView{entry->revision, {entry->texture}, entry->first, entry->second,
                        data.first(split), data.subspan(split, entry->second * sizeof(UInt32)),
                        entry->kind == Kind::MaterialMesh ? Read<Material>(data, data.size() - sizeof(Material)) : Material{}};
    }
}
