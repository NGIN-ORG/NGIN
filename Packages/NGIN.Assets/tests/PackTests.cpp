#include "../src/Format.hpp"

#include <NGIN/IO/FileView.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Assets;
    using namespace NGIN::Assets::Format;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Open(IO::FileView& file, const char* path) -> PackView
    {
        Check(file.Open(IO::Path(path)).has_value(), "Cannot map fixture");
        auto pack = PackView::Open(file.Data());
        if (!pack) throw std::runtime_error(std::string(pack.error()));
        return *pack;
    }

    void Corruption(std::span<const Byte> original)
    {
        for (UIntSize i = 0; i < original.size(); ++i)
            Check(!PackView::Open(original.first(i)), "Accepted truncated pack");
        // Valid input may also be embedded at an unaligned address.
        Containers::Vector<Byte> copy(original.size() + 1);
        copy.PushBack(Byte{});
        for (auto byte : original) copy.PushBack(byte);
        std::span<Byte> bytes{copy.data() + 1, original.size()};
        Check(PackView::Open(bytes).has_value(), "Rejected unaligned pack");
        for (auto& byte : bytes)
        {
            byte ^= Byte{1};
            Check(!PackView::Open(bytes), "Accepted damaged pack");
            byte ^= Byte{1};
        }

        // Exercise semantic validation even when checksums match.
        auto header = Read<Header>(bytes, 0);
        const auto quad = Read<Entry>(bytes, sizeof(Header));
        auto replace = [&](Entry entry, std::string_view expected)
        {
            std::memcpy(bytes.data() + sizeof(Header), &entry, sizeof(entry));
            header.checksum = Checksum(bytes.subspan(sizeof(Header), header.count * sizeof(Entry)));
            std::memcpy(bytes.data(), &header, sizeof(header));
            const auto result = PackView::Open(bytes);
            Check(!result && result.error().contains(expected), "Missing structural pack diagnostic");
        };
        auto invalid = quad;
        invalid.offset = UINT32_MAX;
        replace(invalid, "bounds");
        invalid = quad;
        invalid.texture = 102;
        replace(invalid, "texture");
        invalid = quad;
        invalid.first = UINT32_MAX;
        replace(invalid, "mesh size");
        invalid = quad;
        bytes[quad.offset + quad.size - 1] = Byte{0xff};
        invalid.checksum = Checksum(bytes.subspan(quad.offset, quad.size));
        replace(invalid, "index");
    }
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 4, "Expected clean, incremental and material packs");
        IO::FileView clean, edited, surface;
        const auto pack = Open(clean, argv[1]);
        const auto updated = Open(edited, argv[2]);
        Check(pack.Count() == 4 && pack.IdAt(0)->value == 101 && pack.IdAt(3)->value == 202 &&
              !pack.IdAt(4) && !pack.IdAt(SIZE_MAX), "Pack enumeration or bounds");
        const auto quad = pack.Mesh({101}).value();
        const auto tree = pack.Mesh({102}).value();
        const auto checker = pack.Texture(quad.texture).value();
        const auto palette = pack.Texture(tree.texture).value();
        Check(!pack.Mesh({201}) && !pack.Texture({101}) && !pack.Mesh({777}), "Invalid typed lookup");
        Check(quad.vertexCount == 4 && quad.indexCount == 6 && quad.vertices.size() == 80 &&
              Read<F32>(quad.vertices, 0) == -0.5f && Read<UInt32>(quad.indices, 20) == 3, "Wrong quad");
        Check(tree.vertexCount == 13 && tree.indexCount == 54, "Wrong tree");
        Check(checker.width == 2 && checker.height == 2 && checker.rgba8.front() == Byte{247}, "Wrong checker");
        Check(palette.rgba8[4] == Byte{39} && updated.Texture(tree.texture).value().rgba8[4] == Byte{52},
              "Stale palette");
        Check(updated.Mesh({101}).value().revision == quad.revision &&
              updated.Texture(quad.texture).value().revision == checker.revision, "Unrelated revision changed");
        Check(updated.Mesh({102}).value().revision != tree.revision &&
              updated.Texture(tree.texture).value().revision != palette.revision, "Dependency edit did not propagate");
        Corruption(clean.Data());
        const auto lit = Open(surface, argv[3]).Mesh({101}).value();
        Check(lit.indices.size() == quad.indices.size() && lit.material.shading == MaterialTemplate::Foliage &&
              lit.material.normal.value == 202 && lit.material.orm.value == 202 &&
              lit.material.parameters == MaterialParameters{{1,.5f,.25f,1},{2,0,1},.45f,.4f,.7f,.3f,.1f},
              "Incorrect material data or material trailer exposed as geometry");
        Check(quad.material.shading == MaterialTemplate::Palette, "Changed unannotated material");
        Containers::Vector<Byte> damaged;
        for (auto v : surface.Data()) damaged.PushBack(v);
        auto bytes = std::span(damaged.data(), damaged.Size());
        auto entry = Read<Entry>(bytes, sizeof(Header));
        auto header = Read<Header>(bytes, 0);
        auto payload = bytes.subspan(entry.offset, entry.size);
        auto value = lit.material;
        const auto corrupt = [&](std::string_view expected) {
            std::memcpy(payload.data() + payload.size() - sizeof(Material), &value, sizeof(Material));
            entry.checksum = Checksum(payload);
            std::memcpy(bytes.data() + sizeof(Header), &entry, sizeof(Entry));
            header.checksum = Checksum(bytes.subspan(sizeof(Header), header.count * sizeof(Entry)));
            std::memcpy(bytes.data(), &header, sizeof(header));
            const auto view = PackView::Open(bytes);
            Check(!view && view.error().contains(expected), "Accepted corrupted material");
        };
        value.parameters.roughness = std::numeric_limits<F32>::quiet_NaN();
        corrupt("parameters");
        value = lit.material;
        value.normal.value = 101;
        corrupt("texture");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
