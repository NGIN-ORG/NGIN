#pragma once
#include <NGIN/Renderer/Waterfront.hpp>
#include <NGIN/World/World.hpp>

namespace Quay
{
    using namespace NGIN::Renderer::Waterfront;
    using Snapshot = NGIN::World::Snapshot;
    using Lights = std::span<const NGIN::Scene::Light>;

    [[nodiscard]] auto Build(const Snapshot& snapshot, Lights lights) -> Model;
    void Illuminate(Pose& pose, Lights lights, const Snapshot& snapshot);
}
