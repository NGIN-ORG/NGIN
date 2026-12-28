// Private offline recipe for the pinned McGuire archive. See Cook-Sponza.ps1.
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include "../src/Sponza.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
    namespace fs = std::filesystem;
    using Microsoft::WRL::ComPtr;
    using Pixel = std::array<unsigned char, 4>;
    using Map = std::vector<Pixel>;
    constexpr unsigned Side = 512;

    void Check(HRESULT result)
    {
        if (FAILED(result))
            throw std::runtime_error("Sponza WIC decode failed");
    }

    auto Read(IWICImagingFactory& factory, const fs::path& path) -> Map
    {
        ComPtr<IWICBitmapDecoder> decoder;
        Check(factory.CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                &decoder));
        ComPtr<IWICBitmapFrameDecode> frame;
        Check(decoder->GetFrame(0, &frame));
        ComPtr<IWICBitmapScaler> scaler;
        Check(factory.CreateBitmapScaler(&scaler));
        Check(scaler->Initialize(frame.Get(), Side, Side, WICBitmapInterpolationModeFant));
        ComPtr<IWICFormatConverter> converter;
        Check(factory.CreateFormatConverter(&converter));
        Check(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                    nullptr, 0, WICBitmapPaletteTypeCustom));
        Map pixels(Side * Side);
        Check(converter->CopyPixels(nullptr, Side * 4, Side * Side * 4, reinterpret_cast<BYTE*>(pixels.data())));
        return pixels;
    }

    // MTL supplies grayscale bump maps. Use wrap-aware central differences
    // in the renderer's derivative frame, after flipping OBJ v to image rows.
    auto NormalMap(const Map& heights) -> Map
    {
        auto h = [&](unsigned x, unsigned y) { return heights[(y % Side) * Side + (x % Side)][0] / 255.f; };
        Map map(heights.size());
        for (unsigned y = 0; y < Side; ++y)
            for (unsigned x = 0; x < Side; ++x)
            {
                const float dx = 2 * (h(x + 1, y) - h(x + Side - 1, y));
                const float dy = 2 * (h(x, y + 1) - h(x, y + Side - 1));
                const float scale = 127.5f / std::sqrt(1 + dx * dx + dy * dy);
                auto pack = [&](float t) { return static_cast<unsigned char>(std::lround(127.5f + t * scale)); };
                map[y * Side + x] = {pack(dx), pack(dy), pack(1), 255};
            }
        return map;
    }

    struct Part
    {
        fs::path diffuse, opacity, bump;
        std::map<std::array<unsigned, 3>, std::uint16_t> lookup;
        std::vector<std::array<float, 8>> vertices;
        std::vector<std::uint16_t> indices;
    };

    auto Cook(const fs::path& folder, const fs::path& output) -> void
    {
        std::map<std::string, Part> parts;
        std::string line, name, key, file;
        std::ifstream mtl(folder / "sponza.mtl");
        while (std::getline(mtl, line))
        {
            std::istringstream row(line);
            if (!(row >> key >> file))
                continue;
            if (key == "newmtl")
                name = file;
            else if (key == "map_Kd")
                parts[name].diffuse = folder / file;
            else if (key == "map_bump")
                parts[name].bump = folder / file;
            else if (key == "map_d")
                parts[name].opacity = folder / file;
        }
        // Both belong to this pinned scene. The arch bump was shipped
        // separately and Material__47 is a small untextured wall insert.
        parts.at("arch").bump = folder / "textures/sponza_arch_bump.png";
        parts.emplace("Material__47", Part{});
        std::ifstream obj(folder / "sponza.obj");
        std::vector<std::array<float, 3>> position(1), normal(1), uv(1);
        while (std::getline(obj, line))
        {
            std::istringstream row(line);
            if (!(row >> key))
                continue;
            if (key == "usemtl")
                row >> name;
            else if (key == "v" || key == "vn" || key == "vt")
            {
                auto& p = (key == "v" ? position : key == "vn" ? normal : uv).emplace_back();
                if (!(row >> p[0] >> p[1] >> p[2]))
                    throw std::runtime_error("Malformed Sponza attribute");
            }
            else if (key == "f")
            {
                auto& part = parts.at(name);
                std::array<std::uint16_t, 4> corners{};
                unsigned v, t, n, count = 0;
                char a, b;
                while (row >> v)
                {
                    if (!(row >> a >> t >> b >> n) || a != '/' || b != '/' || !v || !t || !n || count >= 4)
                        throw std::runtime_error("Malformed Sponza face");
                    auto [it, fresh] = part.lookup.try_emplace({v, t, n}, std::uint16_t(part.vertices.size()));
                    if (fresh)
                    {
                        const auto [x, y, z] = position.at(v);
                        const auto [nx, ny, nz] = normal.at(n);
                        part.vertices.push_back({x * .01f, y * .01f, z * .01f, nx, ny, nz, uv.at(t)[0], 1 - uv.at(t)[1]});
                    }
                    corners[count++] = it->second;
                }
                if (count < 3)
                    throw std::runtime_error("Incomplete Sponza triangle");
                for (unsigned i = 2; i < count; ++i)
                    part.indices.insert(part.indices.end(), {corners[0], corners[i - 1], corners[i]});
            }
        }

        ComPtr<IWICImagingFactory> factory;
        Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        std::ofstream out(output, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.write("SPONZA01", 8);
        auto write = [&](const auto& data) {
            out.write(reinterpret_cast<const char*>(data.data()), data.size() * sizeof(data.front()));
        };
        for (bool masked : {false, true})
        {
            unsigned id = masked ? 300 : 200;
            for (const auto& [label, part] : parts)
            {
                if (masked != !part.opacity.empty())
                    continue;
                if (part.vertices.size() > 65535)
                    throw std::runtime_error("Sponza material exceeds local index range");
                std::cout << id << " " << label << " " << part.indices.size() / 3 << " triangles\n";
                const unsigned maps = part.diffuse.empty() ? 0u : part.bump.empty() ? 1u : 3u;
                write(std::array{id++, unsigned(part.vertices.size()), unsigned(part.indices.size()), maps});
                write(part.vertices);
                write(part.indices);
                if (maps & 1)
                {
                    auto pixels = Read(*factory.Get(), part.diffuse);
                    if (masked)
                    {
                        // The chain's diffuse PNG has no embedded alpha.
                        const auto coverage = Read(*factory.Get(), part.opacity);
                        for (std::size_t i = 0; i < pixels.size(); ++i)
                            pixels[i][3] = coverage[i][0];
                    }
                    write(pixels);
                }
                if (maps & 2)
                    write(NormalMap(Read(*factory.Get(), part.bump)));
            }
        }
        out.close();
        // Round-trip the exact loader used by both player and editor.
        const auto scene = Meadow::LoadSponza(output);
        for (const auto& model : scene.models)
        {
            if (model.id < 300)
                continue;
            unsigned covered = 0;
            for (std::size_t i = 3; i < model.albedo.size(); i += 4)
                covered += model.albedo[i] >= 110;
            if (!covered || covered == Side * Side)
                throw std::runtime_error("Missing Sponza cutout coverage");
        }
    }
} // namespace

int wmain(int argc, wchar_t** argv)
try
{
    if (argc != 3)
        throw std::runtime_error("Usage: SponzaCook <source directory> <destination>");
    Check(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    Cook(argv[1], argv[2]);
    CoUninitialize();
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
