#include "Viewport.hpp"

#include <NGIN/Math/Geometry.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace NGIN::Editor
{
    namespace
    {
        using namespace Math;
        using Utilities::Optional;

        constexpr F64 MinDistance = 1e-4, MaxDistance = 1e12;
        constexpr F64 HandlePixels = 70;
        constexpr std::array Axes{Axis::X, Axis::Y, Axis::Z};
        constexpr std::array Units{Vector3D{1, 0, 0}, Vector3D{0, 1, 0}, Vector3D{0, 0, 1}};

        auto Valid(Viewport v) -> bool
        {
            return v.width > 0 && v.height > 0 && std::isfinite(v.x + v.width) && std::isfinite(v.y + v.height);
        }

        auto Near(const Camera& c) -> F64 { return c.distance * 1e-4; }
        auto Far(const Camera& c) -> F64 { return c.distance * 2048; }

        struct Basis
        {
            Vector3D right, up, back;
        };

        auto Orientation(const Camera& c) -> Basis
        {
            if (c.orthographic) return {Units[0], Units[1], Units[2]};
            const Vector3D right{std::cos(c.yaw), 0, -std::sin(c.yaw)};
            const Vector3D back{std::sin(c.yaw) * std::cos(c.pitch), std::sin(c.pitch),
                                std::cos(c.yaw) * std::cos(c.pitch)};
            return {right, Cross(back, right), back};
        }

        auto Projection(const Camera& c, Viewport v) -> Matrix4D
        {
            if (!Valid(v) || !(c.distance > 0) || !std::isfinite(Far(c))) return {};
            const auto [right, up, back] = Orientation(c);
            const Matrix4D view{right.X(), right.Y(), right.Z(), 0, up.X(), up.Y(), up.Z(), 0,
                                back.X(), back.Y(), back.Z(), 0, 0, 0, 0, 1};
            const auto aspect = v.width / v.height;
            const auto h = std::tan(c.fov / 2) * c.distance;
            const auto w = h * aspect;
            constexpr auto hand = Handedness::Right;
            constexpr auto depth = ClipDepthRange::OneToZero;
            return (c.orthographic ? Orthographic(-w, w, -h, h, Near(c), Far(c), hand, depth)
                                   : Perspective(c.fov, aspect, Near(c), Far(c), hand, depth)) * view;
        }

        auto ClipPoint(const Matrix4D& matrix, Vector3D relative) -> Vector4D
        {
            return matrix * Vector4D{relative.X(), relative.Y(), relative.Z(), 1};
        }

        auto Pixel(Viewport v, Vector4D clip) -> Optional<Vector2D>
        {
            if (!(clip.W() > 0 && clip.Z() >= 0 && clip.Z() <= clip.W())) return {};
            const Vector2D pixel{v.x + .5 * v.width * (1 + clip.X() / clip.W()),
                                 v.y + .5 * v.height * (1 - clip.Y() / clip.W())};
            if (!std::isfinite(pixel.X()) || !std::isfinite(pixel.Y())) return {};
            return pixel;
        }

        // PackView already validated triangle indices and the v1 XYZ UV stride.
        // Payloads can be unaligned and do not contain live C++ objects.
        auto Vertex(const Assets::MeshView& mesh, UInt32 index) -> Vector3D
        {
            UInt32 vertex;
            std::memcpy(&vertex, mesh.indices.data() + index * sizeof(UInt32), sizeof(vertex));
            F32 point[3];
            std::memcpy(point, mesh.vertices.data() + vertex * 5 * sizeof(F32), sizeof(point));
            return Vector3D{point[0], point[1], point[2]};
        }

        // Two-sided intersection in camera-relative space. The unnormalized
        // direction advances one unit of camera depth per unit of ray parameter.
        auto Hit(const Ray3D& ray, Vector3D a, Vector3D b, Vector3D c) -> Optional<F64>
        {
            constexpr F64 tolerance = 32 * std::numeric_limits<F64>::epsilon();
            const auto ab = b - a, ac = c - a;
            const auto p = Cross(ray.Direction(), ac);
            const auto det = Dot(ab, p);
            if (std::abs(det) <= tolerance * Length(ab) * Length(p)) return {};
            const auto offset = ray.Origin() - a;
            const auto u = Dot(offset, p) / det;
            if (u < -tolerance || u > 1 + tolerance) return {};
            const auto q = Cross(offset, ab);
            const auto v = Dot(ray.Direction(), q) / det;
            if (v < -tolerance || u + v > 1 + tolerance) return {};
            return Dot(ac, q) / det;
        }

        struct ProjectedAxis
        {
            Vector2D start, direction;
            F64 rate, perspective;

            // Perspective division makes the projected offset along the line
            // s = rate * t / (1 + perspective * t). Invert for world distance t.
            auto Parameter(F64 pixels) const -> Optional<F64>
            {
                const auto divisor = rate - perspective * pixels;
                if (!(divisor > rate * 1e-6) || !std::isfinite(pixels)) return {};
                return pixels / divisor;
            }
        };

        auto Line(Viewport v, Vector4D pivot, Vector4D axis) -> Optional<ProjectedAxis>
        {
            const auto start = Pixel(v, pivot);
            if (!start || !v.Contains(*start)) return {};
            const auto slope = axis.W() / pivot.W();
            const Vector2D derivative{.5 * v.width * (axis.X() - pivot.X() * slope) / pivot.W(),
                                     -.5 * v.height * (axis.Y() - pivot.Y() * slope) / pivot.W()};
            const auto rate = Length(derivative);
            // Reject end-on axes. A tiny projected change would cause an
            // unbounded jump instead of a useful mouse drag.
            if (!(rate > 0) || rate < .04 * std::abs(slope) * v.height || !std::isfinite(rate)) return {};
            return ProjectedAxis{*start, derivative / rate, rate, slope};
        }

        auto Column(const Matrix4D& view, UIntSize i) -> Vector4D
        {
            return Vector4D{view(0, i), view(1, i), view(2, i), view(3, i)};
        }
    }

    auto Viewport::Contains(Math::Vector2D pixel) const -> bool
    {
        return Valid(*this) && pixel.X() >= x && pixel.X() < x + width &&
               pixel.Y() >= y && pixel.Y() < y + height;
    }

    auto Camera::Origin() const -> Math::Vector3D
    {
        return focus + Orientation(*this).back * distance;
    }

    auto Camera::Direction(Viewport v, Math::Vector2D point) const -> Math::Vector3D
    {
        const auto [right, up, back] = Orientation(*this);
        if (orthographic || !Valid(v)) return -back;
        const auto offset = right * (point.X() - v.x - .5 * v.width) +
                            up * (v.y + .5 * v.height - point.Y());
        return offset * (2 * std::tan(fov / 2) / v.height) - back;
    }

    auto Camera::ViewProjection(Viewport v) const -> Math::Matrix4F
    {
        return Math::Matrix4F{Projection(*this, v)};
    }

    auto Camera::Project(Viewport v, Math::Vector3D world) const -> Utilities::Optional<Math::Vector2D>
    {
        return Pixel(v, ClipPoint(Projection(*this, v), world - Origin()));
    }

    auto Camera::Pick(Viewport v, Math::Vector2D pixel, const World::Snapshot& snapshot,
                      const Assets::PackView& pack, F64 maxDistance) const -> UInt64
    {
        if (!v.Contains(pixel) || !(distance > 0)) return 0;
        const auto [right, up, back] = Orientation(*this);
        const auto offset = (right * (pixel.X() - v.x - .5 * v.width) +
                             up * (v.y + .5 * v.height - pixel.Y())) * (2 * std::tan(fov / 2) / v.height);
        const auto ray = orthographic ? Math::Ray3D{offset * distance, -back}
                                      : Math::Ray3D{Math::Vector3D{}, offset - back};
        const auto eye = Origin();
        auto nearest = Far(*this);
        if (!orthographic && maxDistance > 0) nearest = std::min(nearest, maxDistance / Math::Length(offset - back));
        UInt64 selected = 0;
        for (const auto& object : snapshot.objects)
        {
            const auto mesh = pack.Mesh(object.mesh);
            if (!mesh) continue;
            const auto model = Math::RelativeToOrigin<F64>(object.current, eye);
            const auto point = [&](UInt32 i) { return Math::TransformPoint(model, Vertex(*mesh, i)); };
            for (UInt32 i = 0; i < mesh->indexCount; i += 3)
            {
                const auto t = Hit(ray, point(i), point(i + 1), point(i + 2));
                if (t && *t >= Near(*this) && *t <= nearest)
                {
                    // The 2D pipeline has no depth attachment. The last submitted
                    // triangle covering the cursor wins, even at a greater depth.
                    if (!orthographic) nearest = *t;
                    selected = object.id;
                    if (orthographic) break;
                }
            }
        }
        return selected;
    }

    void Camera::Orbit(Math::Vector2D pixels)
    {
        if (orthographic || !std::isfinite(pixels.X()) || !std::isfinite(pixels.Y())) return;
        yaw = std::remainder(yaw - pixels.X() * .007, 2 * std::numbers::pi);
        pitch = std::clamp(pitch + pixels.Y() * .007, -1.55, 1.55);
    }

    void Camera::Pan(Viewport v, Math::Vector2D pixels)
    {
        if (!Valid(v) || !std::isfinite(pixels.X()) || !std::isfinite(pixels.Y())) return;
        const auto basis = Orientation(*this);
        focus += (basis.up * pixels.Y() - basis.right * pixels.X()) * (2 * std::tan(fov / 2) * distance / v.height);
    }

    auto Camera::Placement(Viewport v, Math::Vector2D point) const -> Math::Vector3D
    {
        if (!Valid(v)) return focus;
        const auto [right, up, back] = Orientation(*this);
        const auto offset = (right * (point.X() - v.x - .5 * v.width) +
                             up * (v.y + .5 * v.height - point.Y())) * (2 * std::tan(fov / 2) / v.height);
        if (!orthographic)
        {
            const auto ray = offset - back;
            if (std::abs(ray.Y()) > 1e-5)
            {
                const auto t = -Origin().Y() / ray.Y();
                if (t > Near(*this) && t < distance * 10) return Origin() + ray * t;
            }
        }
        return focus + offset * distance;
    }

    void Camera::Zoom(F64 wheelSteps)
    {
        if (std::isfinite(wheelSteps))
            distance = std::clamp(distance * std::exp2(-.2 * wheelSteps), MinDistance, MaxDistance);
    }

    void Camera::ZoomAt(Viewport v, Math::Vector2D pixel, F64 wheelSteps)
    {
        if (!v.Contains(pixel)) return;
        const auto previous = distance;
        Zoom(wheelSteps);
        const auto [right, up, back] = Orientation(*this);
        const auto offset = right * (pixel.X() - v.x - .5 * v.width) +
                            up * (v.y + .5 * v.height - pixel.Y());
        focus += offset * (2 * std::tan(fov / 2) * (previous - distance) / v.height);
    }

    void Camera::Fly(Math::Vector2D pixels, Math::Vector3D axes, F64 travel)
    {
        if (orthographic) return;
        const auto eye = Origin();
        Orbit(pixels * .5);
        const auto [right, up, back] = Orientation(*this);
        focus = eye - back * distance;
        // World up and camera forward are not orthogonal at nonzero pitch.
        const auto move = right * axes.X() + Units[1] * axes.Y() - back * axes.Z();
        if (const auto direction = Math::TryNormalize(move)) focus += *direction * travel;
    }

    auto Camera::Frame(Viewport v, const World::Snapshot& snapshot, const Assets::PackView& pack, UInt64 id) -> bool
    {
        if (!Valid(v)) return false;
        Math::AABB3D bounds;
        for (const auto& object : snapshot.objects)
        {
            if (id && id != object.id) continue;
            const auto mesh = pack.Mesh(object.mesh);
            if (!mesh) continue;
            for (UInt32 i = 0; i < mesh->indexCount; ++i)
                bounds.Expand(Math::TransformPoint(object.current, Vertex(*mesh, i)));
        }
        if (bounds.IsEmpty()) return false;
        const auto e = bounds.Extents();
        const auto extent = [&](Math::Vector3D axis)
        {
            return std::abs(axis.X()) * e.X() + std::abs(axis.Y()) * e.Y() + std::abs(axis.Z()) * e.Z();
        };
        const auto [right, up, back] = Orientation(*this);
        const auto half = std::max(extent(right) * v.height / v.width, extent(up)) / std::tan(fov / 2);
        const auto center = bounds.Center();
        double fit = 1.2 * std::max(half, extent(back));
        if (!orthographic)
        {
            // Fit to the projected triangle vertices. The corners of a box
            // around a grove can be far outside the occupied view.
            fit = 0;
            for (const auto& object : snapshot.objects)
            {
                if (id && id != object.id) continue;
                const auto mesh = pack.Mesh(object.mesh);
                if (!mesh) continue;
                for (UInt32 i = 0; i < mesh->indexCount; ++i)
                {
                    const auto p = Math::TransformPoint(object.current, Vertex(*mesh,i)) - center;
                    const auto radius = std::max(std::abs(Math::Dot(p, right)) * v.height / v.width,
                                                 std::abs(Math::Dot(p, up)));
                    fit = std::max(fit, Math::Dot(p, back) + radius / std::tan(fov / 2));
                }
            }
            fit *= 1.11;
        }
        if (!std::isfinite(fit) || fit > MaxDistance || !std::isfinite(Math::LengthSquared(center))) return false;
        focus = center;
        distance = std::max(fit, MinDistance);
        return true;
    }

    auto Camera::Handles(Viewport v, Math::Vector3D world) const -> std::array<Handle, 3>
    {
        std::array<Handle, 3> handles{};
        const auto view = Projection(*this, v);
        const auto pivot = ClipPoint(view, world - Origin());
        for (UIntSize i = 0; i < Axes.size(); ++i)
        {
            const auto column = Column(view, i);
            const auto line = Line(v, pivot, column);
            if (!line) continue;
            const auto length = line->Parameter(HandlePixels);
            if (!length || !Pixel(v, pivot + column * *length)) continue;
            handles[i] = {Axes[i], line->start, line->start + line->direction * HandlePixels, *length};
        }
        return handles;
    }

    auto Camera::Ring(Viewport v, Math::Vector3D world, Axis axis) const -> Utilities::Optional<RingPoints>
    {
        if (axis == Axis::None || (orthographic && axis != Axis::Z)) return {};
        const auto center = Project(v, world);
        if (!center || !v.Contains(*center)) return {};
        const auto i = UIntSize(axis) - 1;
        const auto [right, up, back] = Orientation(*this);
        const auto project = [&](const Vector3D& d) { return Vector2D{Dot(d, right), -Dot(d, up)}; };
        const auto a = project(Units[(i + 1) % 3]), b = project(Units[(i + 2) % 3]);
        RingPoints points;
        for (UIntSize j = 0; j < points.size(); ++j)
        {
            const auto theta = 2 * std::numbers::pi * j / (points.size() - 1);
            points[j] = *center + (a * std::cos(theta) + b * std::sin(theta)) * HandlePixels;
        }
        return points;
    }

    auto Camera::HitRing(Viewport v, Vector3D world, Vector2D pixel) const -> Axis
    {
        auto best = Axis::None;
        if (!v.Contains(pixel)) return best;
        double distance = 7.;
        for (auto axis : Axes)
        {
            const auto ring = Ring(v, world, axis);
            if (!ring) continue;
            for (const auto& p : *ring)
            {
                const auto d = Distance(p, pixel);
                if (d < distance) { distance = d; best = axis; }
            }
        }
        return best;
    }

    auto Camera::HitAxis(Viewport v, Math::Vector3D world, Math::Vector2D pixel) const -> Axis
    {
        if (!v.Contains(pixel)) return Axis::None;
        auto hit = Axis::None;
        F64 closest = 8;
        for (const auto& handle : Handles(v, world))
        {
            if (handle.axis == Axis::None) continue;
            const auto direction = (handle.end - handle.start) / HandlePixels;
            const auto along = Math::Dot(pixel - handle.start, direction);
            if (along < 7) continue;
            const auto d = Math::Distance(pixel, handle.start + direction * std::min(along, HandlePixels));
            if (d < closest)
            {
                closest = d;
                hit = handle.axis;
            }
        }
        return hit;
    }

    auto Camera::Drag(Viewport v, Math::Vector3D world, Axis axis, Math::Vector2D from, Math::Vector2D to,
                      const Math::AffineMatrix3D& parentWorld) const -> Utilities::Optional<Math::Vector3D>
    {
        if (axis < Axis::X || axis > Axis::Z) return {};
        const auto i = static_cast<UIntSize>(axis) - 1;
        const auto view = Projection(*this, v);
        const auto line = Line(v, ClipPoint(view, world - Origin()), Column(view, i));
        if (!line) return {};
        const auto a = line->Parameter(Math::Dot(from - line->start, line->direction));
        const auto b = line->Parameter(Math::Dot(to - line->start, line->direction));
        const auto inverse = Math::TryInverse(parentWorld.Linear());
        if (!a || !b || !inverse) return {};
        const auto local = *inverse * (Units[i] * (*b - *a));
        if (!std::isfinite(Math::LengthSquared(local))) return {};
        return local;
    }
}
