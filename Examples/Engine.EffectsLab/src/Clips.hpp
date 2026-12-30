#pragma once
#include <NGIN/Effects/Bytecode.hpp>
#include <NGIN/Renderer/EffectStage/Scene.hpp>
#include <NGIN/World/World.hpp>
#include <filesystem>
#include <fstream>

namespace Lab
{
    using namespace NGIN::Renderer::EffectStage;
    using Path = std::filesystem::path;
    constexpr std::array Names{"weld", "spillway", "seeds", "dust", "burst"};
    using Placement = std::optional<NGIN::World::Snapshot>;
    constexpr unsigned ShowerBase = 100000;

    // The marker's stable object ID is the clip's emitter ID. The optional
    // ballistic layer has its own ID range. Resolve the world transform so
    // parenting a group of emitters has the same effect in both players.
    inline auto Place(Fx::Program &clip, const Placement &scene, unsigned base = 0) -> bool
    {
        if (!scene) return true;
        auto source = [&](unsigned id) -> const NGIN::World::Instance *
        {
            for (const auto &item : scene->objects)
                if (item.id == base + id) return &item;
            return nullptr;
        };
        bool any = false;
        for (auto &e : clip.emitters)
        {
            const auto *node = source(e.id);
            if (!node)
            {
                e.burst = e.rate = e.onContact = 0;
                continue;
            }
            any = true;
            if (e.onContact && !source(e.onContact)) e.onContact = 0;
            const auto &m = node->current;
            e.origin = {float(m(0, 3)), float(m(1, 3)), float(m(2, 3))};
            auto transform = [&](Vec v, bool box)
            {
                auto term = [&](int row, int col, float n)
                {
                    float t = float(m(row, col)) * n;
                    return box ? std::abs(t) : t;
                };
                auto value = [&](int row) { return term(row, 0, v.x) + term(row, 1, v.y) + term(row, 2, v.z); };
                return Vec{value(0), value(1), value(2)};
            };
            e.velocity = transform(e.velocity, false);
            // The CPU and GPU birth model uses axis-aligned launch boxes.
            e.extent = transform(e.extent, true);
            e.spread = transform(e.spread, true);
            const auto &tint = node->tint.channels;
            for (auto &out : e.outputs)
            {
                out.color = {out.color.x * tint[0], out.color.y * tint[1], out.color.z * tint[2]};
                out.gain *= tint[3];
            }
        }
        Fx::Validate(clip);
        return any;
    }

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
