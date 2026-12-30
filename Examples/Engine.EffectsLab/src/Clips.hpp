#pragma once
#include <NGIN/Effects/Bytecode.hpp>
#include <NGIN/Renderer/EffectStage/Scene.hpp>
#include <filesystem>
#include <fstream>

namespace Lab
{
    using namespace NGIN::Renderer::EffectStage;
    using Path = std::filesystem::path;
    constexpr std::array Names{"weld", "spillway", "seeds", "dust", "burst"};

    inline auto Load(const Path &path) -> Fx::Program
    {
        std::ifstream in(path, std::ios::binary);
        if (!in || std::filesystem::file_size(path) > Fx::MaxBytes * 4)
        {
            throw std::runtime_error("Missing or oversized effect: " + path.string());
        }
        return Fx::LoadProgram(std::string(std::istreambuf_iterator<char>(in), {}));
    }
}
