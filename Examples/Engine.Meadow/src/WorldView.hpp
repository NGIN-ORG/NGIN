#pragma once
#include "TileStream.hpp"
#include "WorldPage.hpp"
#include "BakedWorld.hpp"
#include "Geometry.hpp"
#include <NGIN/Renderer/Terrain/Renderer.hpp>

namespace Meadow
{
    // Both light systems use the level-zero terrain samples, without herbs
    // or water. Never regenerate a second forest behind baked geometry.
    inline void LandscapeOccluders(const Tile& tile, Geometry* land, CanopyGrid& canopy, bool stress, bool chapel,
                            const NGIN::Scene::Landscape* edits, const BakedWorld* baked)
    {
        auto trunks = [&]() -> Model* {
            if (!land) return nullptr;
            std::erase_if(land->models, [](const Model& m) { return m.id == 117; });
            auto& bark = land->models.emplace_back();
            bark.worldSpace = true;
            return &bark;
        };
        if (baked)
        {
            const auto reach = baked->Revision().reach;
            if (std::abs(tile.x + 16) > (reach ? 1536 : 512) || std::abs(tile.z + 16) > (reach ? 2560 : 512))
                return;
            const auto page = baked->Read(int(tile.x), int(tile.z), 0);
            if (land) BuildWorldGround(tile, *land, nullptr, page.ground);
            BuildWorldProxy(tile, trunks(), canopy, page.trees);
        }
        else
        {
            if (land) BuildBasin(tile, *land, nullptr, chapel, edits);
            BuildCanopyProxy(tile, trunks(), canopy, stress, chapel, edits);
        }
    }

    inline void OpenWorld(Renderer& renderer, const std::filesystem::path& kit, const StreamSettings& s,
                          const Geometry* extra = nullptr)
    {
        StreamConfig config{s.mesh, s.cold, s.authored, s.temporal, s.textureMiB, s.grass, s.chapel,
                            s.reactive, s.leafAA, s.historyView};
        config.occluders = [stress = s.size == LandscapeSize::Stress, chapel = s.chapel, baked = s.baked](
                               const Tile& tile, Geometry* land, CanopyGrid& canopy, const NGIN::Scene::Landscape* edits) {
            LandscapeOccluders(tile, land, canopy, stress, chapel, edits, baked.get());
        };
        auto trees = TreeKit(kit);
        Model blades;
        GrassMap(blades);
        Geometry authored;
        if (!extra && s.authored) authored = LoadGeometry(kit);
        renderer.OpenWorld(kit, std::move(config), std::make_unique<TileStream>(s), trees.models.back(), blades,
                           extra ? *extra : authored);
    }
}
