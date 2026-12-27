#pragma once

#include "Controller.hpp"
#include <NGIN/UI/CustomElement.hpp>
#include <NGIN/UI/UIRenderer.hpp>

namespace NGIN::Editor
{
    /// Clear and draw the viewport backdrop before the preserving mesh pass.
    [[nodiscard]] auto Grid(const Controller&) -> UI::PreparedRenderPacket;
    /// Draw selection guides before the foreground panels, in logical coordinates.
    void Gizmo(const Controller&, UI::PaintContext&);
}
