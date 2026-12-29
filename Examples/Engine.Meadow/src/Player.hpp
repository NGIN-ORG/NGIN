#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/World/World.hpp>
#include <filesystem>

namespace Meadow
{
    int Player(int argc, char** argv, const std::filesystem::path& directory, const NGIN::World::Snapshot& snapshot,
               const NGIN::Assets::PackView& pack, const NGIN::Scene::Landscape& landscape,
               const NGIN::Scene::PostProcessing& post);
}
