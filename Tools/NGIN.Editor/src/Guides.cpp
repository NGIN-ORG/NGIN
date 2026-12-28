#include "Guides.hpp"

#include <NGIN/Math/Geometry.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using Math::Vector2D;
        using Math::Vector3D;
        using Math::Vector4D;
        using UI::PreparedRenderPacket;

        constexpr auto Ink(UInt32 rgb, F32 alpha = 1) -> UI::Color
        {
            return {F32(rgb >> 16) / 255, F32((rgb >> 8) & 255) / 255, F32(rgb & 255) / 255, alpha};
        }

        constexpr std::array AxisColors{Ink(0xff6566), Ink(0x61df98), Ink(0x599fff)};

        auto Point(Vector2D p) -> UI::Point { return {F32(p.X()), F32(p.Y())}; }

        auto Pixel(Viewport v, Vector4D p) -> Vector2D
        {
            return Vector2D{v.x + .5 * v.width * (1 + p.X() / p.W()), v.y + .5 * v.height * (1 - p.Y() / p.W())};
        }

        template<class Visit>
        void Positions(const Assets::MeshView& mesh, Visit visit)
        {
            // The v1 pack contains tightly packed XYZ UV floats. A mapped
            // vertex is not necessarily aligned for a typed access.
            for (UInt32 i = 0; i < mesh.vertexCount; ++i)
            {
                F32 xyz[3];
                std::memcpy(xyz, mesh.vertices.data() + i * 5 * sizeof(F32), sizeof(xyz));
                visit(Vector3D{xyz[0], xyz[1], xyz[2]});
            }
        }

        // Extend the untextured, clipped backdrop batch. The grid needs
        // varying coverage across the stroke and falloff along its length.
        void Vertex(PreparedRenderPacket& packet, Vector2D point, UI::Color color, F64 alpha)
        {
            const auto channel = [alpha](F64 c) { return UInt32(std::lround(255 * c * alpha)); };
            const auto rgba = channel(color.red) | (channel(color.green) << 8) |
                              (channel(color.blue) << 16) | (channel(1) << 24);
            packet.vertices.push_back({F32(point.X()) * packet.scaleFactor, F32(point.Y()) * packet.scaleFactor,
                                       0, 0, rgba});
        }

        void Quad(PreparedRenderPacket& packet, UInt32 a, UInt32 b, UInt32 c, UInt32 d)
        {
            packet.indices.insert(packet.indices.end(), {a, b, c, c, b, d});
        }

        void GridLine(PreparedRenderPacket& packet, const Controller& app, Vector4D center, Vector4D span,
                      F64 offset, UI::Color color, F64 alpha, F64 thickness)
        {
            // Clip the line in homogeneous space, including the near plane.
            // Endpoints can lie behind the camera when it orbits the scene.
            F64 lo = -1, hi = 1;
            const auto clip = [&](F64 start, F64 slope)
            {
                if (slope > 0) lo = std::max(lo, -start / slope);
                else if (slope < 0) hi = std::min(hi, -start / slope);
                else if (start < 0) hi = lo;
            };
            for (UIntSize i : {0u, 1u})
            {
                clip(center.W() + center[i], span.W() + span[i]);
                clip(center.W() - center[i], span.W() - span[i]);
            }
            clip(center.Z(), span.Z());
            clip(center.W() - center.Z(), span.W() - span.Z());
            if (lo >= hi) return;

            const auto v = app.viewport;
            const auto direction = Math::TryNormalize(Pixel(v, center + span * hi) - Pixel(v, center + span * lo));
            if (!direction) return;
            const auto normal = Vector2D{-direction->Y(), direction->X()} * thickness;
            const int steps = app.camera.orthographic ? 1 : 16;
            for (int i = 0; i <= steps; ++i)
            {
                const auto t = std::lerp(lo, hi, F64(i) / steps);
                const auto point = center + span * t;
                const auto pixel = Pixel(v, point);
                const auto fade = app.camera.orthographic ? 1.0 :
                    std::clamp(1.6 - point.W() / (1.7 * app.camera.distance), 0.0, 1.0) *
                    std::clamp(1.45 - (t * t + offset * offset) * 1.45, 0.0, 1.0);
                const auto k = UInt32(packet.vertices.size());
                Vertex(packet, pixel - normal, color, 0);
                Vertex(packet, pixel, color, alpha * fade);
                Vertex(packet, pixel + normal, color, 0);
                if (i)
                {
                    Quad(packet, k - 3, k - 2, k, k + 1);
                    Quad(packet, k - 2, k - 1, k + 1, k + 2);
                }
            }
        }

        void Workplane(PreparedRenderPacket& packet, const Controller& app, const Math::Matrix4D& view)
        {
            const auto v = app.viewport;
            const auto& camera = app.camera;
            const auto scale = .5 * v.height * Math::Length(Vector3D{view(1, 0), view(1, 1), view(1, 2)}) /
                               (camera.orthographic ? 1 : camera.distance);
            if (!(scale > 0)) return;
            // Keep the density useful through zoom, anchored to multiples of
            // the world spacing so panning never drags the grid with the eye.
            const auto spacing = std::exp2(std::round(std::log2(38 / scale)));
            const auto count = int(std::clamp(std::ceil(2 * std::max(v.width, v.height) / (spacing * scale)), 16., 140.));
            const UIntSize other = camera.orthographic ? 1 : 2;
            auto origin = camera.focus;
            if (!camera.orthographic) origin.Y() = 0;
            const auto eye = camera.Origin();
            for (UIntSize fixed : {UIntSize{0}, other})
            {
                const auto axis = fixed ? UIntSize{0} : other;
                Vector4D delta{};
                delta[axis] = spacing * count;
                const auto span = view * delta;
                const auto anchor = origin[fixed] - std::remainder(origin[fixed], 4 * spacing);
                for (int i = -count; i <= count; ++i)
                {
                    auto start = origin;
                    start[fixed] = anchor + i * spacing;
                    const bool main = std::abs(start[fixed]) < spacing * .5;
                    const bool major = i % 4 == 0;
                    start -= eye;
                    const auto center = view * Vector4D{start.X(), start.Y(), start.Z(), 1};
                    GridLine(packet, app, center, span, F64(i) / count, main ? AxisColors[axis] : Ink(0x9bb7ce),
                             main ? .46 : major ? .24 : .105, main ? 1.55 : major ? 1.16 : 1.);
                }
            }
        }

        void Contacts(PreparedRenderPacket& packet, const Controller& app, const Math::Matrix4D& view)
        {
            // A soft projected footprint follows each instance's local base.
            // Use the authoring transform so reflected and scaled instances
            // retain the same point of contact with the workplane.
            constexpr UInt32 segments = 32;
            constexpr std::array falloff{.58, .38, .14, .035, 0.};
            const auto eye = app.camera.Origin();
            for (const auto& object : app.Snapshot().objects)
            {
                const auto mesh = app.Scene().pack.Mesh(object.mesh);
                if (!mesh) continue;
                Math::AABB3D box;
                Positions(*mesh, [&](Vector3D p) { box.Expand(p); });
                const auto e = box.Extents();
                if (e.X() <= 0 || e.Z() <= 0) continue;
                const auto center = box.Center();
                const auto pose = view * Math::ToMatrix4(Math::RelativeToOrigin<F64>(object.current, eye));
                const auto origin = pose * Vector4D{center.X(), box.Minimum().Y(), center.Z(), 1};
                const auto dx = pose * Vector4D{1.25 * e.X(), 0, 0, 0};
                const auto dz = pose * Vector4D{0, 0, 1.25 * e.Z(), 0};
                if (origin.W() < std::hypot(dx.W(), dz.W()) + app.camera.distance * .001) continue;

                const auto first = UInt32(packet.vertices.size());
                for (UInt32 i = 0; i < segments; ++i)
                {
                    const auto angle = 2 * std::numbers::pi * i / segments;
                    const auto offset = dx * std::cos(angle) + dz * std::sin(angle);
                    constexpr UInt32 rings = UInt32(falloff.size());
                    for (UInt32 j = 0; j < rings; ++j)
                    {
                        const auto pixel = Pixel(app.viewport, origin + offset * (F64(j) / (rings - 1)));
                        Vertex(packet, pixel, Ink(0x030916), falloff[j]);
                        if (!j) continue;
                        const UInt32 a = first + i * rings + j, b = first + (i + 1) % segments * rings + j;
                        Quad(packet, a - 1, a, b - 1, b);
                    }
                }
            }
        }

        void Selection(const Controller& app, UI::PaintContext& paint, UInt64 selected)
        {
            Math::AABB2D bounds;
            const auto eye = app.camera.Origin();
            const auto view = Math::Matrix4D{app.camera.ViewProjection(app.viewport)};
            for (const auto& object : app.Snapshot().objects)
            {
                auto id = object.id;
                while (id && id != selected)
                {
                    const auto* node = app.Document().Find(id);
                    id = node ? node->parent : 0;
                }
                if (!id) continue;
                const auto mesh = app.Scene().pack.Mesh(object.mesh);
                if (!mesh) continue;
                const auto pose = view * Math::ToMatrix4(Math::RelativeToOrigin<F64>(object.current, eye));
                Positions(*mesh, [&](Vector3D p)
                {
                    const auto clip = pose * Vector4D{p.X(), p.Y(), p.Z(), 1};
                    if (clip.W() > 0 && clip.Z() >= 0 && clip.Z() <= clip.W()) bounds.Expand(Pixel(app.viewport, clip));
                });
            }
            if (bounds.IsEmpty()) return;
            const auto v = app.viewport;
            const auto left = std::max(v.x - 20, bounds.Minimum().X() - 6);
            const auto top = std::max(v.y - 20, bounds.Minimum().Y() - 6);
            const auto right = std::min(v.x + v.width + 20, bounds.Maximum().X() + 6);
            const auto bottom = std::min(v.y + v.height + 20, bounds.Maximum().Y() + 6);
            if (right <= left || bottom <= top) return;
            paint.Stroke({F32(left), F32(top), F32(right - left), F32(bottom - top)}, 1, Ink(0xffcc66, .32f));
            const auto leg = std::min({13., (bottom - top) * .32, (right - left) * .32});
            for (auto x : {left, right})
                for (auto y : {top, bottom})
                {
                    const Vector2D corner{x, y};
                    const auto h = Vector2D{x == left ? leg : -leg, 0};
                    const auto vertical = Vector2D{0, y == top ? leg : -leg};
                    for (auto arm : {h, vertical}) paint.Line(Point(corner), Point(corner + arm), 1.85f, Ink(0xffcc66));
                }
        }

        void Disc(UI::PaintContext& paint, Vector2D p, F32 radius, UI::Color color)
        {
            paint.FillRounded({F32(p.X()) - radius, F32(p.Y()) - radius, 2 * radius, 2 * radius},
                              UI::CornerRadius::Uniform(UI::Dp{radius}), color);
        }

        void Arrow(UI::PaintContext& paint, const Handle& handle, bool hovered, bool scale)
        {
            const auto direction = Math::Normalize(handle.end - handle.start);
            const auto normal = Vector2D{-direction.Y(), direction.X()};
            const auto ink = AxisColors[UIntSize(handle.axis) - 1];
            const auto shade = Ink(0x0b121f, .8f);
            const auto base = handle.end - direction * 13.;
            const auto start = handle.start + direction * 4.;
            if (hovered)
            {
                paint.Line(Point(start), Point(base), 9, Ink(0xfff8e9, .42f));
                Disc(paint, handle.end, 13, Ink(0xfff8e9, .34f));
            }
            paint.Line(Point(start), Point(handle.end), 5, shade);
            paint.Line(Point(start), Point(handle.end), hovered ? 3.8f : 2.7f, ink);
            if (scale)
            {
                paint.Fill({F32(handle.end.X()-6), F32(handle.end.Y()-6), 12, 12}, shade);
                paint.Fill({F32(handle.end.X()-5), F32(handle.end.Y()-5), 10, 10}, ink);
                return;
            }
            const auto half = hovered ? 6.5 : 5.;
            for (auto edge : {base - normal * half, base + normal * half})
            {
                paint.Line(Point(edge), Point(handle.end), 5, shade);
                paint.Line(Point(edge), Point(handle.end), 2.7f, ink);
            }
            Disc(paint, handle.end, hovered ? 5.3f : 4.4f, Ink(0xfff8e9));
            Disc(paint, handle.end, hovered ? 3.8f : 3.1f, ink);
        }
    }

    auto Grid(const Controller& app) -> PreparedRenderPacket
    {
        const auto v = app.viewport;
        const UI::Rect area = v.width ? UI::Rect{F32(v.x), F32(v.y), F32(v.width), F32(v.height)}
                                      : UI::Rect{0, 0, app.width, app.height};
        const UI::PixelSize size{UInt32(std::lround(app.width * app.scale)), UInt32(std::lround(app.height * app.scale))};
        UI::DisplayListBuilder builder;
        builder.PushClip(area);
        if (!v.width)
            builder.Fill(area, Ink(0x171916));
        else if (app.InspectMesh() && app.overlay == Controller::Overlay::Overdraw)
            builder.Fill(area, Ink(0x0b1014));
        else if (app.camera.orthographic)
            builder.Fill(area, Ink(0x1b2533));
        else
        {
            const auto horizon = F32(std::clamp(.5 - .5 * std::tan(app.camera.pitch) / std::tan(app.camera.fov / 2), .10, .88));
            const auto sky = area.height * horizon;
            builder.FillGradient({area.x, area.y, area.width, sky + 1}, {}, {Ink(0x303f43), Ink(0x566367)});
            builder.FillGradient({area.x, area.y + sky, area.width, area.height - sky}, {}, {Ink(0x566367), Ink(0x222b30)});
        }
        if (auto result = builder.PopClip(); !result) throw std::runtime_error(result.error().message.CStr());
        auto list = std::move(builder).Finish();
        if (!list) throw std::runtime_error(list.error().message.CStr());
        auto packet = UI::UIRenderer{}.Build(*list, size, app.scale, Ink(0x1d2736));
        if (!v.width || packet.batches.empty() || app.InspectMesh()) return packet;

        const auto first = packet.indices.size();
        const auto view = Math::Matrix4D{app.camera.ViewProjection(v)};
        if (app.grid) Workplane(packet, app, view);
        if (!app.camera.orthographic) Contacts(packet, app, view);
        packet.batches.back().indexCount += UInt32(packet.indices.size() - first);
        return packet;
    }

    void Gizmo(const Controller& app, UI::PaintContext& paint)
    {
        if (!app.viewport.width) return;
        if (app.land.running || app.flying) return;
        if (app.tileBrush && !app.Playing() && app.host == app.inputHost)
        {
            const auto box = [&](Session::Tile tile, float stroke) {
                const auto a = app.camera.Project(app.viewport, Vector3D{tile.x - .5, tile.y + 1., 0});
                const auto b = app.camera.Project(app.viewport, Vector3D{tile.x + .5, F64(tile.y), 0});
                if (!a || !b || !app.viewport.Contains(*a) || !app.viewport.Contains(*b)) return;
                const auto top = Vector2D{b->X(), a->Y()}, bottom = Vector2D{a->X(), b->Y()};
                const auto color = app.erasing ? Ink(0xff805f) : Ink(0x9deaff);
                paint.Line(Point(*a), Point(top), stroke, color);
                paint.Line(Point(top), Point(*b), stroke, color);
                paint.Line(Point(*b), Point(bottom), stroke, color);
                paint.Line(Point(bottom), Point(*a), stroke, color);
            };
            for (const auto& cell : app.tiles) box(cell, 1.5f);
            if (const auto cell = app.HoverTile()) box(*cell, 3.f);
            return;
        }
        if (app.PaintInScene())
        {
            if (app.host != app.inputHost) return;
            const auto center = app.TerrainHit(app.mouse);
            if (!center) return;
            Utilities::Optional<Vector2D> prior;
            for (int i = 0; i <= 80; ++i)
            {
                const auto angle = i * (2 * std::numbers::pi / 80);
                const auto x = center->X() + app.land.BrushRadius() * std::cos(angle);
                const auto z = center->Y() + app.land.BrushRadius() * std::sin(angle);
                const auto here = app.camera.Project(app.viewport, Vector3D{x, app.Ground(F32(x), F32(z)), z});
                if (prior && here && app.viewport.Contains(*here) && app.viewport.Contains(*prior))
                {
                    paint.Line(Point(*prior), Point(*here), 4, Ink(0x171916, .75f));
                    paint.Line(Point(*prior), Point(*here), 2, Ink(0xffbf72));
                }
                prior = here;
            }
            Disc(paint, app.mouse, 2.5f, Ink(0xffbf72));
            return;
        }
        const auto group = app.desktop.GroupOf(Panel::Details);
        if (group >= 0 && app.desktop.nodes[group].active == Panel::Details)
        {
            if (app.InspectMesh()) return;
            if (app.overlay == Controller::Overlay::Bounds)
            {
                for (const auto& item : app.Snapshot().objects) Selection(app, paint, item.id);
                return;
            }
            if (app.overlay == Controller::Overlay::Motion)
            {
                for (const auto& item : app.Snapshot().objects)
                {
                    const auto from = app.camera.Project(app.viewport, item.previous.Translation());
                    const auto to = app.camera.Project(app.viewport, item.current.Translation());
                    if (!from || !to || !app.viewport.Contains(*to) || !app.viewport.Contains(*from)) continue;
                    const auto end = *to + (*to - *from) * 10.;
                    if (app.viewport.Contains(end)) paint.Line(Point(*to), Point(end), 2.f, Ink(0xffb05f));
                    Disc(paint, *to, 3.5f, Ink(0xfff8e9));
                }
                return;
            }
        }
        if (app.Playing() || !app.Document().Selected()) return;
        for (auto id : app.selection) Selection(app, paint, id);
        const auto pivot = app.Pivot();
        if (app.tool == Tool::Rotate)
        {
            const auto active = app.camera.HitRing(app.viewport, pivot, app.mouse);
            for (auto axis : {Axis::X, Axis::Y, Axis::Z})
            {
                const auto ring = app.camera.Ring(app.viewport, pivot, axis);
                if (!ring) continue;
                for (UIntSize i = 1; i < ring->size(); ++i)
                    paint.Line(Point((*ring)[i-1]), Point((*ring)[i]), axis == active ? 4.5f : 2.1f,
                               AxisColors[UIntSize(axis)-1]);
            }
            return;
        }
        const auto hover = app.camera.HitAxis(app.viewport, pivot, app.mouse);
        for (const auto& handle : app.camera.Handles(app.viewport, pivot))
            if (handle.axis != Axis::None) Arrow(paint, handle, hover == handle.axis, app.tool == Tool::Scale);
        const auto center = app.camera.Project(app.viewport, pivot);
        if (!center || !app.viewport.Contains(*center)) return;
        Disc(paint, *center, 6, Ink(0x0b121f));
        Disc(paint, *center, 4.5f, Ink(0xfff8e9));
        Disc(paint, *center, 2.6f, Ink(0x303b4e));
    }
}
