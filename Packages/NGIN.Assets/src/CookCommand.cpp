#include "CookInput.hpp"
#include <NGIN/Assets/Collision.hpp>
#include <NGIN/Assets/Cook.hpp>
#include <NGIN/Assets/Meshlets.hpp>

#include <NGIN/IO/FileView.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <NGIN/Serialization/XML/XmlParser.hpp>

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Assets;
    using Containers::Vector;

    // An optional offline pass over a finished pack. The CookAssets action
    // still owns exactly one .ngap, independently of any sidecar consumer.
    void Sidecar(IO::IFileSystem& fs, int argc, char** argv)
    {
        const bool collision = std::string_view(argv[1]) == "--collision";
        CollisionOptions options;
        if (collision)
        {
            if ((argc != 5 && argc != 6) || IO::Path(argv[2]).Extension() != "ngap" ||
                IO::Path(argv[4]).Extension() != "ngcl")
                throw std::runtime_error("Usage: ngin-asset-cooker --collision pack.ngap mesh-id output.ngcl "
                                         "[box|sphere|capsule|hull|compound|triangles]");
            const std::string_view kind = argc == 6 ? argv[5] : "box";
            if (kind == "box") options.kind = CollisionKind::Box;
            else if (kind == "sphere") options.kind = CollisionKind::Sphere;
            else if (kind == "capsule") options.kind = CollisionKind::Capsule;
            else if (kind == "hull") options.kind = CollisionKind::Hull;
            else if (kind == "compound") options.kind = CollisionKind::Compound;
            else if (kind == "triangles") options.kind = CollisionKind::Triangles;
            else throw std::runtime_error("Unknown collision shape");
        }
        else if (argc != 5 || IO::Path(argv[2]).Extension() != "ngap" || IO::Path(argv[4]).Extension() != "ngml")
            throw std::runtime_error("Usage: ngin-asset-cooker --meshlets pack.ngap mesh-id output.ngml");
        const std::string_view value = argv[3];
        const auto end = value.data() + value.size();
        AssetId id{};
        const auto [p, ec] = std::from_chars(value.data(), end, id.value);
        if (ec != std::errc{} || p != end || !id.value) throw std::runtime_error("Invalid mesh ID");
        IO::FileView storage;
        if (!storage.Open(IO::Path(argv[2]))) throw std::runtime_error("Cannot open sidecar source pack");
        const auto pack = PackView::Open(storage.Data());
        if (!pack) throw std::runtime_error(std::string(pack.error()));
        const auto publish = [&](std::span<const Byte> bytes) {
            if (auto result = IO::WriteAllBytesAtomic(fs, IO::Path(argv[4]), bytes, {.createParentDirectories = true}); !result)
                throw std::runtime_error(result.error().message.CStr());
        };
        if (collision)
        {
            const auto output = CookCollision(*pack, id, options);
            if (!output) throw std::runtime_error(std::string(output.error()));
            const auto check = ReadCollision(*pack, id, *output);
            if (!check) throw std::runtime_error(std::string(check.error()));
            publish(*output);
            std::cout << check->shapes.size() << " collision parts, " << check->stats.triangles << " triangles, "
                      << output->size() << " sidecar bytes\n";
            return;
        }
        auto output = CookMeshlets(*pack, id);
        if (!output) throw std::runtime_error(std::string(output.error()));
        const std::span<const Byte> bytes{output->data(), output->Size()};
        const auto check = ReadMeshlets(*pack, id, bytes);
        if (!check) throw std::runtime_error(std::string(check.error()));
        publish(bytes);
        std::cout << check->meshlets.Size() << " meshlets, " << check->levels.Size() << " levels, "
                  << bytes.size() << " sidecar bytes\n";
    }

    struct Request
    {
        IO::Path output;
        Vector<IO::Path> inputs;
    };

    auto Parse(IO::IFileSystem& fs, int argc, char** argv) -> Request
    {
        Request request;
        if (argc == 3 && std::string_view(argv[1]) == "--context")
        {
            const auto context = ReadCookInput(fs, IO::Path(argv[2]));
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

    void Publish(IO::IFileSystem& fs, const Request& request)
    {
        auto prior = fs.OpenFileView(request.output);
        const auto pack = Cook(fs, {request.inputs.data(), request.inputs.Size()},
                               prior ? prior->Data() : std::span<const Byte>{});
        // Windows requires releasing the mapped output before replacement.
        if (prior) prior->Close();
        if (!pack) throw std::runtime_error(pack.error().CStr());
        const std::span<const Byte> result{pack->bytes.data(), pack->bytes.Size()};
        const auto write = IO::WriteAllBytesAtomic(fs, request.output, result, {.createParentDirectories = true});
        if (!write) throw std::runtime_error(std::string(request.output.View()) + ": " + write.error().message.CStr());
        std::cout << request.inputs.Size() << " assets, " << pack->reused << " reused, " << result.size() << " bytes\n";
    }
}

int main(int argc, char** argv)
{
    try
    {
        NGIN::IO::LocalFileSystem fs;
        if (argc > 1 && (std::string_view(argv[1]) == "--meshlets" || std::string_view(argv[1]) == "--collision"))
            Sidecar(fs, argc, argv);
        else Publish(fs, Parse(fs, argc, argv));
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Asset cook failed: " << error.what() << '\n';
        return 1;
    }
}
