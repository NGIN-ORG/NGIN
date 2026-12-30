#include "Game.hpp"
#include "WorldReplay.hpp"
#ifndef MEADOW_REPLAY
#include "Player.hpp"
#include <NGIN/Graphics/DiagnosticLog.hpp>
#endif
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    auto Read(const fs::path& path) -> std::vector<char>
    {
        const auto n = fs::file_size(path);
        if (!n || n > 128 * 1024 * 1024)
            throw std::runtime_error("Empty or oversized input");
        std::vector<char> data(n);
        if (!std::ifstream(path, std::ios::binary).read(data.data(), n))
            throw std::runtime_error("Cannot read " + path.string());
        return data;
    }
} // namespace

int main(int argc, char** argv)
try
{
    const auto binary = fs::absolute(argv[0]).parent_path();
    const auto directory = binary.filename() == "bin" ? binary.parent_path() : binary;
    fs::path baked, file = directory / "alder.scene.json", packed = directory / "content.ngap";
#ifdef MEADOW_REPLAY
    bool headless = true;
#else
    bool headless = false;
#endif
    for (int i = 1; i < argc; ++i)
    {
        std::string_view flag = argv[i];
        if (flag == "--headless")
            headless = true;
        else if (flag == "--scene" || flag == "--pack" || flag == "--baked-world")
        {
            if (++i == argc)
                throw std::runtime_error("Missing input path");
            (flag == "--scene" ? file : flag == "--baked-world" ? baked : packed) = argv[i];
        }
#ifdef MEADOW_REPLAY
        else
            throw std::runtime_error("Use --headless, --scene, --pack or --baked-world");
#endif
    }
    const auto sceneData = Read(file), packData = Read(packed);
    const auto pack =
        NGIN::Assets::PackView::Open({reinterpret_cast<const NGIN::Byte*>(packData.data()), packData.size()});
    if (!pack)
        throw std::runtime_error(std::string(pack.error()));
    const auto doc = NGIN::Scene::Parse({sceneData.data(), sceneData.size()});
    if (!doc)
        throw std::runtime_error(doc.error().CStr());
    if (auto ok = NGIN::Scene::Validate(*doc, &*pack); !ok)
        throw std::runtime_error(ok.error().CStr());
    if (headless && (doc->landscape.world.id || !baked.empty()))
    {
        if (baked.empty()) throw std::runtime_error("Replay a directed world with --baked-world <index.ngworld>");
        Meadow::ReplayWorld(doc->landscape, baked);
        return 0;
    }
    auto snapshot = NGIN::World::World(*doc).Extract();
    if (headless)
    {
        Meadow::VerifyGame(snapshot, *pack, file);
        return 0;
    }
#ifndef MEADOW_REPLAY
    const auto result = Meadow::Player(argc, argv, directory, snapshot, *pack, *doc);
    if (NGIN::Graphics::DiagnosticLog::ExportOnExit())
        if (!NGIN::Graphics::DiagnosticLog::Current().Export()) std::cerr << "Issue report export failed\n";
    return result;
#endif
}
catch (const std::exception& e)
{
#ifndef MEADOW_REPLAY
    NGIN::Graphics::DiagnosticLog::Current().Record("application", NGIN::Log::LogLevel::Error, e.what());
    if (NGIN::Graphics::DiagnosticLog::ExportOnExit())
        (void)NGIN::Graphics::DiagnosticLog::Current().Export();
#endif
    std::cerr << "Alder Reach: " << e.what() << '\n';
    return 1;
}
