#pragma once

#include <NGIN/Renderer/Pipeline.hpp>

namespace NGIN::Renderer
{
    /// Lit textured meshes with reversed-Z depth testing.
    /// Submit uploads on the graphics queue before the first graph. Discard on failure.
    [[nodiscard]] auto Create3D(Graphics::Device&, Graphics::CommandRecorder& uploads, Graphics::Format,
                                const Assets::PackView&, std::span<const Assets::AssetId> meshes)
        -> Graphics::Result<std::unique_ptr<Pipeline>>;
}
