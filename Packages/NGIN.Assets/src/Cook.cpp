#include "CookInput.hpp"
#include "Format.hpp"
#include <NGIN/Assets/Cook.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>

#include <algorithm>
#include <cmath>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Assets;
    using namespace NGIN::Assets::Format;
    using Containers::Vector;
    namespace JSON = Serialization::JSON;

    struct Source
    {
        IO::Path path;
        JSON::Document document;
        Entry entry{};
        Material material{};
        UInt64 hash{};
        enum class State { New, Visiting, Done } state{};
    };

    [[noreturn]] void Fail(const Source& source, std::string_view message)
    {
        throw std::runtime_error(std::string(source.path.View()) + ": " + std::string(message));
    }

    auto Field(const Source& source, std::string_view name) -> JSON::ValueView
    {
        const auto object = source.document.Root().TryObject();
        if (!object) Fail(source, "Expected an asset object");
        if (const auto field = object->Find(name)) return *field;
        Fail(source, "Missing field " + std::string(name));
    }

    auto Positive(const Source& source, std::string_view name) -> UInt64
    {
        const auto value = Field(source, name).TryUInt64().value_or(0);
        if (!value) Fail(source, "Expected a positive integer for " + std::string(name));
        return value;
    }

    void ReadMaterial(Source& source, JSON::ValueView value)
    {
        const auto object = value.TryObject();
        if (!object) Fail(source, "Expected material object");
        auto& surface = source.material;
        auto& params = surface.parameters;
        surface.shading = MaterialTemplate::Standard;
        auto number = [&](JSON::ValueView v) {
            const auto n = v.TryDouble();
            if (!n || !std::isfinite(*n) || *n < 0 || *n > 65504) Fail(source, "Invalid material number");
            return F32(*n);
        };
        const auto components = [&](JSON::ValueView v, auto& channels) {
            const auto values = v.TryArray();
            if (!values || values->Size() != channels.size()) Fail(source, "Invalid material channel count");
            UIntSize i = 0;
            for (const auto item : *values) channels[i++] = number(item);
        };
        const auto texture = [&](JSON::ValueView v) {
            const auto id = v.TryUInt64().value_or(0);
            if (!id) Fail(source, "Invalid material texture ID");
            return AssetId{id};
        };
        for (const auto field : *object)
        {
            const auto key = field.Key();
            const auto v = field.Value();
            if (key == "template")
            {
                if (v.TryString() == "standard") surface.shading = MaterialTemplate::Standard;
                else if (v.TryString() == "unlit") surface.shading = MaterialTemplate::Unlit;
                else if (v.TryString() == "foliage") surface.shading = MaterialTemplate::Foliage;
                else Fail(source, "Unknown material template");
            }
            else if (key == "baseColor") components(v, params.baseColor);
            else if (key == "emission") components(v, params.emission);
            else if (key == "roughness") params.roughness = number(v);
            else if (key == "metallic") params.metallic = number(v);
            else if (key == "normalScale") params.normalScale = number(v);
            else if (key == "occlusion") params.occlusion = number(v);
            else if (key == "cutoff") params.cutoff = number(v);
            else if (key == "normal") surface.normal = texture(v);
            else if (key == "orm") surface.orm = texture(v);
            else Fail(source, "Unknown material parameter " + std::string(key));
        }
        if (!params.Valid()) Fail(source, "Material parameter outside range");
        source.entry.kind = Kind::MaterialMesh;
    }

    auto Load(IO::IFileSystem& fs, const IO::Path& path) -> Source
    {
        Source source{path};
        const auto text = ReadCookInput(fs, path);
        const std::string_view bytes{text.Data(), text.Size()};
        auto document = JSON::Parse(bytes);
        if (!document)
        {
            const auto& error = document.error();
            Fail(source, "Invalid JSON at byte " + std::to_string(error.location.offset) + ": " + error.message.CStr());
        }
        source.document = std::move(*document);
        source.hash = Hashing::FNV1a64(bytes);
        if (Positive(source, "version") != 1) Fail(source, "Unsupported asset document version");
        auto& entry = source.entry;
        entry.id = Positive(source, "id");
        const auto kind = Field(source, "kind").TryString();
        if (kind == "mesh")
        {
            entry.kind = Kind::Mesh;
            entry.texture = Positive(source, "texture");
            if (const auto material = source.document.Root().TryObject()->Find("material"))
                ReadMaterial(source, *material);
        }
        else if (kind == "rgba8")
        {
            entry.kind = Kind::Texture;
            if (source.document.Root().TryObject()->Find("material")) Fail(source, "Materials require a mesh");
            if (source.document.Root().TryObject()->Find("texture"))
                Fail(source, "RGBA8 textures cannot depend on other textures");
        }
        else Fail(source, "Expected kind mesh or rgba8");
        return source;
    }

    void Resolve(Vector<Source>& sources)
    {
        std::sort(sources.begin(), sources.end(), [](const Source& a, const Source& b)
        {
            return a.entry.id < b.entry.id;
        });
        for (UIntSize i = 1; i < sources.Size(); ++i)
            if (sources[i].entry.id == sources[i - 1].entry.id)
                Fail(sources[i], "Duplicate asset ID " + std::to_string(sources[i].entry.id) +
                                 " also in " + std::string(sources[i - 1].path.View()));

        // Walk malformed chains iteratively so a cycle cannot exhaust the stack.
        Vector<Source*> chain;
        for (auto& root : sources)
        {
            Source* current = &root;
            chain.Clear();
            while (current->state != Source::State::Done)
            {
                if (current->state == Source::State::Visiting)
                    Fail(*current, "Dependency cycle at asset " + std::to_string(current->entry.id));
                current->state = Source::State::Visiting;
                chain.PushBack(current);
                const auto id = current->entry.texture;
                if (!id) break;
                auto* next = std::lower_bound(sources.begin(), sources.end(), id,
                    [](const Source& source, UInt64 value) { return source.entry.id < value; });
                if (next == sources.end() || next->entry.id != id)
                    Fail(*current, "Missing texture asset " + std::to_string(id));
                current = next;
            }

            Source* dependency = current->state == Source::State::Done ? current : nullptr;
            for (auto i = chain.Size(); i > 0; --i)
            {
                auto& source = *chain[i - 1];
                if (dependency && dependency->entry.kind != Kind::Texture)
                    Fail(source, "Expected texture, got mesh " + std::to_string(dependency->entry.id));
                // There is one portable profile. Bump the recipe when conversion changes.
                constexpr UInt64 Recipe = 1;
                const UInt64 key[]{Version, Recipe, source.hash, dependency ? dependency->entry.revision : 0};
                source.entry.revision = Hashing::FNV1a64(reinterpret_cast<const char*>(key), sizeof(key));
                source.state = Source::State::Done;
                dependency = &source;
            }
        }
        // All texture revisions are known. Additional maps must refer to
        // texture leaves, never meshes. Include their semantic order in the key.
        for (auto& source : sources)
        {
            if (source.entry.kind != Kind::MaterialMesh) continue;
            const auto revision = [&](AssetId id) -> UInt64 {
                if (!id.value) return 0;
                const auto found = std::lower_bound(sources.begin(), sources.end(), id.value,
                    [](const Source& item, UInt64 value) { return item.entry.id < value; });
                if (found == sources.end() || found->entry.id != id.value || found->entry.kind != Kind::Texture)
                    Fail(source, "Expected material texture " + std::to_string(id.value));
                return found->entry.revision;
            };
            const UInt64 key[]{source.entry.revision, revision(source.material.normal), revision(source.material.orm)};
            source.entry.revision = Hashing::FNV1a64(reinterpret_cast<const char*>(key), sizeof(key));
        }
    }

    template<typename T>
    void Append(Vector<Byte>& bytes, T value)
    {
        for (auto byte : std::bit_cast<std::array<Byte, sizeof(T)>>(value)) bytes.PushBack(byte);
    }

    // Size the entire output before encoding. A malformed document cannot push
    // the pack beyond the version 1 range and wrap an offset in the table.
    auto Layout(Source& source, UIntSize start) -> UIntSize
    {
        auto& entry = source.entry;
        UInt64 size;
        if (entry.kind == Kind::Texture)
        {
            const auto width = Positive(source, "width"), height = Positive(source, "height");
            const auto pixels = Field(source, "rgba8").TryArray();
            if (width > UINT32_MAX || height > UINT32_MAX || !pixels || pixels->Size() % 4 ||
                width * height != pixels->Size() / 4)
                Fail(source, "Expected width x height RGBA8 pixels");
            entry.first = static_cast<UInt32>(width);
            entry.second = static_cast<UInt32>(height);
            size = pixels->Size();
        }
        else
        {
            const auto vertices = Field(source, "vertices").TryArray();
            const auto indices = Field(source, "indices").TryArray();
            if (!vertices || vertices->Empty() || vertices->Size() % 5)
                Fail(source, "Expected interleaved XYZ UV vertex data");
            if (!indices || indices->Empty() || indices->Size() % 3)
                Fail(source, "Expected triangle-list indices");
            entry.first = static_cast<UInt32>(vertices->Size() / 5);
            entry.second = static_cast<UInt32>(indices->Size());
            size = UInt64(entry.first) * VertexStride + UInt64(entry.second) * sizeof(UInt32);
            if (entry.kind == Kind::MaterialMesh) size += sizeof(Material);
        }
        if (size > UINT32_MAX - start) Fail(source, "Pack exceeds version 1 size limit");
        entry.offset = static_cast<UInt32>(start);
        entry.size = static_cast<UInt32>(size);
        return start + entry.size;
    }

    void Encode(const Source& source, Vector<Byte>& bytes)
    {
        if (source.entry.kind == Kind::Texture)
        {
            const auto pixels = Field(source, "rgba8").TryArray().value();
            for (const auto channel : pixels)
            {
                const auto value = channel.TryUInt64();
                if (!value || *value > 255) Fail(source, "Expected RGBA8 channels in [0,255]");
                bytes.PushBack(static_cast<Byte>(*value));
            }
        }
        else
        {
            const auto vertices = Field(source, "vertices").TryArray().value();
            const auto indices = Field(source, "indices").TryArray().value();
            for (const auto component : vertices)
            {
                const auto value = component.TryDouble();
                if (!value || !std::isfinite(*value) || std::abs(*value) > std::numeric_limits<F32>::max())
                    Fail(source, "Expected finite float vertex components");
                Append(bytes, static_cast<F32>(*value));
            }
            for (const auto index : indices)
            {
                const auto value = index.TryUInt64();
                if (!value || *value >= source.entry.first) Fail(source, "Mesh index out of bounds");
                Append(bytes, static_cast<UInt32>(*value));
            }
            if (source.entry.kind == Kind::MaterialMesh) Append(bytes, source.material);
        }
    }
}

namespace NGIN::Assets
{
    auto CookOverrides(std::span<const Byte> source, std::span<const MeshOverride> changes)
        -> Utilities::Expected<std::vector<Byte>, std::string_view>
    {
        using namespace Format;
        using Error = Utilities::Unexpected<std::string_view>;
        const auto pack = PackView::Open(source);
        if (!pack) return Error(pack.error());
        std::vector<const MeshOverride*> sorted;
        for (const auto& change : changes)
        {
            if (!pack->Mesh(change.mesh)) return Error("Missing mesh for authoring layer");
            if (!pack->Texture(change.texture)) return Error("Missing base texture for authoring layer");
            if (change.material.shading == MaterialTemplate::Palette &&
                (change.material.normal.value || change.material.orm.value || change.material.reserved ||
                 change.material.parameters != MaterialParameters{}))
                return Error("Palette cannot hold material parameters");
            for (auto v : change.uvScale)
                if (!std::isfinite(v) || v <= 0) return Error("UV scale must be finite and positive");
            sorted.push_back(&change);
        }
        std::ranges::sort(sorted, {}, [](const auto* item) { return item->mesh.value; });
        for (UIntSize i = 1; i < sorted.size(); ++i)
            if (sorted[i]->mesh == sorted[i - 1]->mesh) return Error("Duplicate mesh authoring layer");

        const auto tableSize = pack->Count() * sizeof(Entry);
        std::vector<Byte> bytes(sizeof(Header) + tableSize);
        bytes.reserve(source.size());
        UIntSize next{};
        for (UIntSize i = 0; i < pack->Count(); ++i)
        {
            const auto offset = sizeof(Header) + i * sizeof(Entry);
            auto entry = Read<Entry>(source, offset);
            const auto payload = source.subspan(entry.offset, entry.size);
            const auto* change = next < sorted.size() && sorted[next]->mesh.value == entry.id ? sorted[next++] : nullptr;
            const bool surface = change && change->material.shading != MaterialTemplate::Palette;
            const auto size = change ? UInt64(entry.first) * VertexStride + UInt64(entry.second) * sizeof(UInt32)
                                       + (surface ? sizeof(Material) : 0) : entry.size;
            if (size > UINT32_MAX - bytes.size()) return Error("Pack exceeds version 1 size limit");
            entry.offset = static_cast<UInt32>(bytes.size());
            entry.size = static_cast<UInt32>(size);
            bytes.resize(bytes.size() + size);
            auto* out = bytes.data() + entry.offset;
            std::memcpy(out, payload.data(), std::min(payload.size(), UIntSize(size)));
            if (change)
            {
                entry.kind = surface ? Kind::MaterialMesh : Kind::Mesh;
                entry.texture = change->texture.value;
                const auto vertexBytes = UIntSize(entry.first) * VertexStride;
                for (UIntSize j = 0; j < vertexBytes; j += VertexStride)
                {
                    F32 vertex[5];
                    std::memcpy(vertex, out + j, sizeof(vertex));
                    for (int k = 0; k < 3; ++k) vertex[k] -= change->pivot[k];
                    for (int k = 0; k < 2; ++k) vertex[3+k] *= change->uvScale[k];
                    std::memcpy(out + j, vertex, sizeof(vertex));
                }
                if (surface) std::memcpy(out + size - sizeof(Material), &change->material, sizeof(Material));
                entry.checksum = Checksum({out, entry.size});
                const auto revision = [&](AssetId id) -> UInt64 {
                    const auto image = pack->Texture(id);
                    return image ? image->revision : 0;
                };
                const auto hash = Hashing::FNV1a64(reinterpret_cast<const char*>(out), entry.size);
                const UInt64 key[]{Version, entry.id, entry.revision, entry.texture, hash, revision(change->texture),
                                   revision(change->material.normal), revision(change->material.orm)};
                entry.revision = Hashing::FNV1a64(reinterpret_cast<const char*>(key), sizeof(key));
            }
            std::memcpy(bytes.data() + offset, &entry, sizeof(entry));
        }
        const Header header{Magic, Version, static_cast<UInt32>(pack->Count()),
                            Checksum({bytes.data() + sizeof(Header), tableSize})};
        std::memcpy(bytes.data(), &header, sizeof(header));
        if (const auto valid = PackView::Open(bytes); !valid) return Error(valid.error());
        return bytes;
    }

    auto Cook(IO::IFileSystem& fs, std::span<const IO::Path> inputs, std::span<const Byte> cache)
        -> Utilities::Expected<CookedPack, Text::String>
    try
    {
        using namespace Format;
        using Containers::Vector;
        if (inputs.empty()) throw std::runtime_error("No asset sources");
        CookedPack pack;
        Vector<Source> sources(inputs.size());
        for (const auto& path : inputs)
        {
            if (!path.View().ends_with(".asset.json"))
                throw std::runtime_error("Expected .asset.json input: " + std::string(path.View()));
            auto source = Load(fs, path);
            pack.sourceIds.PushBack({source.entry.id});
            sources.PushBack(std::move(source));
        }
        Resolve(sources);

        // Only reuse chunks from a fully validated pack.
        if (!cache.empty() && !PackView::Open(cache)) cache = {};
        if (sources.Size() > (UINT32_MAX - sizeof(Header)) / sizeof(Entry))
            throw std::runtime_error("Too many assets for pack version 1");
        const auto tableSize = sources.Size() * sizeof(Entry);
        UIntSize total = sizeof(Header) + tableSize;
        for (auto& source : sources) total = Layout(source, total);
        auto& bytes = pack.bytes;
        bytes.Reserve(total);
        for (UIntSize i = 0; i < sizeof(Header) + tableSize; ++i) bytes.PushBack(Byte{});
        for (UIntSize i = 0; i < sources.Size(); ++i)
        {
            auto& source = sources[i];
            auto& entry = source.entry;
            const auto old = cache.empty() ? Utilities::Optional<Entry>{} : Find(cache, entry.id);
            if (old && old->revision == entry.revision && old->kind == entry.kind && old->texture == entry.texture &&
                old->first == entry.first && old->second == entry.second)
            {
                for (auto byte : cache.subspan(old->offset, old->size)) bytes.PushBack(byte);
                ++pack.reused;
            }
            else Encode(source, bytes);
            if (bytes.Size() != UIntSize(entry.offset) + entry.size) Fail(source, "Incorrect encoded size");
            entry.checksum = Checksum({bytes.data() + entry.offset, entry.size});
            std::memcpy(bytes.data() + sizeof(Header) + i * sizeof(Entry), &entry, sizeof(Entry));
        }
        const Header header{Magic, Version, static_cast<UInt32>(sources.Size()),
                            Checksum({bytes.data() + sizeof(Header), tableSize})};
        std::memcpy(bytes.data(), &header, sizeof(header));

        const std::span<const Byte> result{bytes.data(), bytes.Size()};
        if (const auto check = PackView::Open(result); !check)
            throw std::runtime_error("Generated invalid pack: " + std::string(check.error()));

        return pack;
    }
    catch (const std::runtime_error& error)
    {
        return Utilities::Unexpected(Text::String(error.what()));
    }
}
