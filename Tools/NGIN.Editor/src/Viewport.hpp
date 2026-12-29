#pragma once

#include <NGIN/Utilities/Optional.hpp>
#include <NGIN/World/World.hpp>
#include <array>

namespace NGIN::Editor
{
    /// Top-left pixel coordinates, positive Y down.
    struct Viewport
    {
        F64 x{}, y{}, width{}, height{};
        [[nodiscard]] auto Contains(Math::Vector2D pixel) const -> bool;
    };

    enum class Axis { None, X, Y, Z };

    struct Handle
    {
        Axis axis{Axis::None}; // Hidden or aligned with the view.
        Math::Vector2D start{}, end{};
        F64 length{}; // World units along the positive axis.
    };

    struct Camera
    {
        bool orthographic{};
        Math::Vector3D focus{};
        F64 distance{6}, yaw{.55}, pitch{.28}; // Radians, ignored for orthographic views.
        F64 fov{1.0471975511965976};

        [[nodiscard]] auto Origin() const -> Math::Vector3D;
        [[nodiscard]] auto Direction(Viewport v, Math::Vector2D point) const -> Math::Vector3D;
        /// Apply to positions relative to Origin(). The host places NDC in the viewport.
        [[nodiscard]] auto ViewProjection(Viewport) const -> Math::Matrix4F;
        [[nodiscard]] auto Project(Viewport, Math::Vector3D world) const -> Utilities::Optional<Math::Vector2D>;
        [[nodiscard]] auto Pick(Viewport, Math::Vector2D pixel, const World::Snapshot&,
                                const Assets::PackView&, F64 maxDistance = 0) const -> UInt64;

        void Orbit(Math::Vector2D pixels);
        void Pan(Viewport, Math::Vector2D pixels);
        void Zoom(F64 wheelSteps);
        /// Preserve the focus-plane point under the cursor through the zoom.
        void ZoomAt(Viewport v, Math::Vector2D pixel, F64 wheelSteps);
        /// Rotate around the eye, then translate along camera right, world up and forward.
        void Fly(Math::Vector2D pixels, Math::Vector3D axes, F64 travel);
        [[nodiscard]] auto Placement(Viewport v, Math::Vector2D point) const -> Math::Vector3D;
        /// Frame one mesh, or all visible instances for id zero. Unchanged on failure.
        auto Frame(Viewport, const World::Snapshot&, const Assets::PackView&, UInt64 id = 0) -> bool;

        [[nodiscard]] auto Handles(Viewport, Math::Vector3D world) const -> std::array<Handle, 3>;
        [[nodiscard]] auto HitAxis(Viewport, Math::Vector3D world, Math::Vector2D pixel) const -> Axis;
        using RingPoints = std::array<Math::Vector2D, 65>;
        [[nodiscard]] auto Ring(Viewport, Math::Vector3D world, Axis) const -> Utilities::Optional<RingPoints>;
        [[nodiscard]] auto HitRing(Viewport, Math::Vector3D world, Math::Vector2D pixel) const -> Axis;
        /// Parent-local translation delta. Supply the original world pivot and
        /// mouse-down pixel on every update. Singular parents have no solution.
        [[nodiscard]] auto Drag(Viewport, Math::Vector3D world, Axis, Math::Vector2D from, Math::Vector2D to,
                                const Math::AffineMatrix3D& parentWorld = {}) const
            -> Utilities::Optional<Math::Vector3D>;
    };
}
