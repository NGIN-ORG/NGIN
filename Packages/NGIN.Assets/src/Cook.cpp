#include "Format.hpp"
#include <NGIN/Assets/Meshlets.hpp>

#include <NGIN/IO/FileView.hpp>
#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <NGIN/Serialization/XML/XmlParser.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Assets;
    using namespace NGIN::Assets::Format;
    using Containers::Vector;
    namespace JSON = Serialization::JSON;

    // An optional offline pass over a finished pack. The CookAssets action
    // still owns exactly one .ngap, independently of any meshlet consumer.
    void Sidecar(IO::IFileSystem& fs, int argc, char** argv)
    {
        if (argc != 5 || IO::Path(argv[2]).Extension() != "ngap" || IO::Path(argv[4]).Extension() != "ngml")
            throw std::runtime_error("Usage: ngin-asset-cooker --meshlets pack.ngap mesh-id output.ngml");
        const std::string_view value = argv[3];
        const auto end = value.data() + value.size();
        AssetId id{};
        const auto [p, ec] = std::from_chars(value.data(), end, id.value);
        if (ec != std::errc{} || p != end || !id.value) throw std::runtime_error("Invalid mesh ID");
        IO::FileView storage;
        if (!storage.Open(IO::Path(argv[2]))) throw std::runtime_error("Cannot open meshlet source pack");
        const auto pack = PackView::Open(storage.Data());
        if (!pack) throw std::runtime_error(std::string(pack.error()));
        auto output = CookMeshlets(*pack, id);
        if (!output) throw std::runtime_error(std::string(output.error()));
        const std::span<const Byte> bytes{output->data(), output->Size()};
        const auto check = ReadMeshlets(*pack, id, bytes);
        if (!check) throw std::runtime_error(std::string(check.error()));
        if (auto result = IO::WriteAllBytesAtomic(fs, IO::Path(argv[4]), bytes, {.createParentDirectories = true}); !result)
            throw std::runtime_error(result.error().message.CStr());
        std::cout << check->meshlets.Size() << " meshlets, " << check->levels.Size() << " levels, "
                  << bytes.size() << " sidecar bytes\n";
    }

    struct Request
    {
        IO::Path output;
        Vector<IO::Path> inputs;
    };

    auto ReadText(IO::IFileSystem& fs, const IO::Path& path) -> Text::String
    {
        const auto info = fs.GetInfo(path);
        if (!info || !info->exists) throw std::runtime_error("Cannot access " + std::string(path.View()));
        if (info->size > Serialization::ParseLimits{}.maxInputBytes)
            throw std::runtime_error("Source exceeds parser limit: " + std::string(path.View()));
        auto text = IO::ReadAllText(fs, path);
        if (!text) throw std::runtime_error(std::string(path.View()) + ": " + text.error().message.CStr());
        return std::move(*text);
    }

    auto Parse(IO::IFileSystem& fs, int argc, char** argv) -> Request
    {
        Request request;
        if (argc == 3 && std::string_view(argv[1]) == "--context")
        {
            const auto context = ReadText(fs, IO::Path(argv[2]));
            const auto xml = Serialization::XML::Parse({context.Data(), context.Size()});
            if (!xml) throw std::runtime_error("Invalid asset generator XML");
            const auto root = xml->Root();
            const auto sources = root.FirstChild("Sources");
            const auto outputs = root.FirstChild("Outputs");
            if (root.Name() != "GeneratorContext" || !root.Attribute("Version") ||
                root.Attribute("Version")->Value() != "1" || !sources || !outputs ||
                outputs->Children().Size() != 1)
                throw std::runtime_error("Expected a version 1 generator context and one output");
            const auto output = outputs->FirstChild("Generated");
            if (const auto options = root.FirstChild("Options"); options && options->Children().Size())
                throw std::runtime_error("CookAssets version 1 does not accept options");
            if (!output || !output->Attribute("Path") || !output->Attribute("Role") ||
                output->Attribute("Role")->Value() != "File")
                throw std::runtime_error("CookAssets requires a File output");
            request.output = IO::Path(output->Attribute("Path")->Value());
            for (const auto file : sources->Children("File"))
            {
                if (!file.Attribute("Path")) throw std::runtime_error("Missing asset source path");
                request.inputs.EmplaceBack(file.Attribute("Path")->Value());
            }
        }
        else if (argc >= 4 && std::string_view(argv[1]) == "--output")
        {
            request.output = IO::Path(argv[2]);
            for (int i = 3; i < argc; ++i) request.inputs.EmplaceBack(argv[i]);
        }
        if (!request.inputs.Size() || request.output.Extension() != "ngap")
            throw std::runtime_error("Usage: ngin-asset-cooker --output pack.ngap source.asset.json ...");
        return request;
    }

    struct Source
    {
        IO::Path path;
        JSON::Document document;
        Entry entry{};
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

    auto Load(IO::IFileSystem& fs, const IO::Path& path) -> Source
    {
        Source source{path};
        const auto text = ReadText(fs, path);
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
        }
        else if (kind == "rgba8")
        {
            entry.kind = Kind::Texture;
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
        }
    }

    void Cook(IO::IFileSystem& fs, const Request& request)
    {
        Vector<Source> sources(request.inputs.Size());
        for (const auto& path : request.inputs)
        {
            if (!path.View().ends_with(".asset.json"))
                throw std::runtime_error("Expected .asset.json input: " + std::string(path.View()));
            sources.PushBack(Load(fs, path));
        }
        Resolve(sources);

        // Only reuse chunks from a fully validated pack. Release its mapping
        // before atomic replacement, including when rebuilding a damaged cache.
        auto prior = fs.OpenFileView(request.output);
        std::span<const Byte> cache;
        if (prior && PackView::Open(prior->Data())) cache = prior->Data();
        if (sources.Size() > (UINT32_MAX - sizeof(Header)) / sizeof(Entry))
            throw std::runtime_error("Too many assets for pack version 1");
        const auto tableSize = sources.Size() * sizeof(Entry);
        UIntSize total = sizeof(Header) + tableSize;
        for (auto& source : sources) total = Layout(source, total);
        Vector<Byte> bytes(total);
        for (UIntSize i = 0; i < sizeof(Header) + tableSize; ++i) bytes.PushBack(Byte{});
        UIntSize reused = 0;
        for (UIntSize i = 0; i < sources.Size(); ++i)
        {
            auto& source = sources[i];
            auto& entry = source.entry;
            const auto old = cache.empty() ? Utilities::Optional<Entry>{} : Find(cache, entry.id);
            if (old && old->revision == entry.revision && old->kind == entry.kind && old->texture == entry.texture &&
                old->first == entry.first && old->second == entry.second)
            {
                for (auto byte : cache.subspan(old->offset, old->size)) bytes.PushBack(byte);
                ++reused;
            }
            else Encode(source, bytes);
            if (bytes.Size() != UIntSize(entry.offset) + entry.size) Fail(source, "Incorrect encoded size");
            entry.checksum = Checksum({bytes.data() + entry.offset, entry.size});
            std::memcpy(bytes.data() + sizeof(Header) + i * sizeof(Entry), &entry, sizeof(Entry));
        }
        const Header header{Magic, Version, static_cast<UInt32>(sources.Size()),
                            Checksum({bytes.data() + sizeof(Header), tableSize})};
        std::memcpy(bytes.data(), &header, sizeof(header));
        if (prior) prior->Close();

        const std::span<const Byte> result{bytes.data(), bytes.Size()};
        if (const auto check = PackView::Open(result); !check)
            throw std::runtime_error("Generated invalid pack: " + std::string(check.error()));
        const auto write = IO::WriteAllBytesAtomic(fs, request.output, result, {.createParentDirectories = true});
        if (!write) throw std::runtime_error(std::string(request.output.View()) + ": " + write.error().message.CStr());
        std::cout << sources.Size() << " assets, " << reused << " reused, " << result.size() << " bytes\n";
    }
}

int main(int argc, char** argv)
{
    try
    {
        NGIN::IO::LocalFileSystem fs;
        if (argc > 1 && std::string_view(argv[1]) == "--meshlets") Sidecar(fs, argc, argv);
        else Cook(fs, Parse(fs, argc, argv));
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Asset cook failed: " << error.what() << '\n';
        return 1;
    }
}
