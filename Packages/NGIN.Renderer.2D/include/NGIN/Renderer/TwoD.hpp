#pragma once

#include <NGIN/Renderer/Pipeline.hpp>

namespace NGIN::Renderer
{
    /// Painter-ordered textured sprites with premultiplied blending.
    /// Submit uploads on the graphics queue before the first graph. Discard on failure.
    [[nodiscard]] auto Create2D(Graphics::Device&, Graphics::CommandRecorder& uploads, Graphics::Format,
                                const Assets::PackView&, std::span<const Assets::AssetId> meshes)
        -> Graphics::Result<std::unique_ptr<Pipeline>>;
}
