#pragma once

#include <NGIN/Platform/Input.hpp>
#include <NGIN/Renderer/Comparison.hpp>
#include <NGIN/World/World.hpp>

namespace Island
{
    using namespace NGIN;
    namespace G = NGIN::Graphics;
    namespace C = NGIN::Renderer::Comparison;
    using C::Width;
    using C::Height;
    using C::Frame;
    using C::Settings;
    using C::Require;

    inline constexpr std::array<Assets::AssetId, 2> Meshes{{{7501}, {102}}};
    inline constexpr std::array<Assets::AssetId, 4> Sprites{{{7401}, {7402}, {7409}, {7410}}};
    inline constexpr UInt32 Capacity = 1024;

    void Control(Settings& settings, bool& paused, const Platform::InputFrame& input);
    auto Compose(const World::Snapshot& snapshot, float time, const Math::Matrix4F* editor = nullptr,
                 float pixelAspect = 1) -> C::Scene;
}
