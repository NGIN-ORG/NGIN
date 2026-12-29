#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <array>

namespace NGIN::Renderer
{
    // One reflected camera per plane. The owner chooses resolution, clip
    // plane and draw list. An empty draw clears a previously visible plane.
    // On success both textures are immediately sampleable by water or glass.
    template<class Draw>
    [[nodiscard]] auto PlanarReflection(Graphics::CommandRecorder& cmd, Graphics::Texture color,
                                        Graphics::Texture depth, Graphics::Access before, Draw draw)
        -> Graphics::Result<void>
    {
        using Graphics::Access;
        if (auto result = cmd.Barrier(color, before, Access::ColorAttachment); !result) return result;
        if (auto result = cmd.Barrier(depth, before, Access::DepthWrite); !result) return result;
        const std::array views{Graphics::ColorAttachment{color}};
        if (auto result = cmd.BeginAttachments(views, {depth, 0}); !result) return result;
        if (auto result = draw(); !result) return result;
        if (auto result = cmd.EndRendering(); !result) return result;
        if (auto result = cmd.Barrier(depth, Access::DepthWrite, Access::FragmentRead); !result) return result;
        return cmd.Barrier(color, Access::ColorAttachment, Access::FragmentRead);
    }
}
