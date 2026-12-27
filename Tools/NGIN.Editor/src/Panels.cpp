#include "Panels.hpp"
#include "Guides.hpp"

#include <algorithm>
#include <format>

namespace NGIN::Editor
{
    namespace
    {
        using namespace UI;
        constexpr auto Ink(unsigned rgb, float alpha = 1.f) -> Color
        {
            return {float(rgb >> 16) / 255, float((rgb >> 8) & 255) / 255, float(rgb & 255) / 255, alpha};
        }

        constexpr auto Base = Ink(0x15191f), Panel = Ink(0x1c2129), Rail = Ink(0x212730),
                       Line = Ink(0x343b46), Dim = Ink(0x7d8b9b), Muted = Ink(0xa6b2c2), White = Ink(0xe8edf4),
                       Mint = Ink(0x63e2c4), Selected = Ink(0x24423f), Hover = Ink(0x313a46), Gold = Ink(0xffcc66);
        constexpr Color Axes[]{Ink(0xff8383), Ink(0x7adc96), Ink(0x79b2ff)};

        struct Shape
        {
            Rect rect;
            Color color;
            float radius{};
            float weight{}; // positive for a stroke, negative for a line segment
        };

        // One custom element holds editor guides and chrome. Native text labels
        // are separate retained nodes, sharing the same logical coordinates.
        struct Chrome final : ICustomElement
        {
            explicit Chrome(const Controller& app) : app(app) {}
            const Controller& app;
            Containers::Vector<Shape> shapes;

            auto Measure(CustomElementContext&, SizeConstraints available) -> UIResult<Size> override
            {
                return available.Constrain({app.width, app.height});
            }

            auto Paint(CustomElementContext&, PaintContext& paint) -> UIResult<void> override
            {
                Gizmo(app, paint);
                for (const auto& shape : shapes)
                {
                    const auto box = shape.rect;
                    const auto radius = CornerRadius::Uniform(Dp{shape.radius});
                    if (shape.weight < 0)
                        paint.Line({box.x, box.y}, {box.width, box.height}, -shape.weight, shape.color);
                    else if (shape.weight > 0) paint.StrokeRounded(box, radius, shape.weight, shape.color);
                    else if (shape.radius > 0) paint.FillRounded(box, radius, shape.color);
                    else paint.Fill(box, shape.color);
                }
                return {};
            }
        };

        auto Bounds(Rect rect) -> NodeProperties
        {
            NodeProperties properties;
            properties.canvasPlacement.offset = {rect.x, rect.y};
            properties.layout.preferredSize = {rect.width, rect.height};
            properties.layout.maximumSize = properties.layout.minimumSize = properties.layout.preferredSize;
            return properties;
        }

        struct Page
        {
            const Controller& app;
            std::shared_ptr<Chrome> chrome;
            std::vector<Views::View> children;
            const float w, h, right;

            explicit Page(const Controller& state)
                : app(state), chrome(std::make_shared<Chrome>(state)), w(state.width), h(state.height), right(w - 296)
            {
                children.push_back(Views::Custom(chrome, Bounds({0, 0, w, h})));
            }

            void Box(float x, float y, float width, float height, Color color, float r = 0, float stroke = 0)
            {
                chrome->shapes.PushBack({{x, y, width, height}, color, r, stroke});
            }

            void Stroke(float x, float y, float u, float v, Color color, float thickness = 1.5f)
            {
                chrome->shapes.PushBack({{x, y, u, v}, color, 0, -thickness});
            }

            void Label(float x, float y, float width, std::string_view value, Color color = White,
                       float size = 13, bool bold = false, TextAlignment align = TextAlignment::Start)
            {
                if (width <= 0 || value.empty()) return;
                auto p = Bounds({x, y, width, size + 8});
                p.text.fontSize = size;
                p.text.font.weight = bold ? 650 : 400;
                p.text.color = color;
                p.text.wrapping = TextWrapping::NoWrap;
                p.text.alignment = align;
                children.push_back(Views::Label(Text::String(value), p));
            }

            void Cube(float x, float y, Color color, float s = 7)
            {
                Stroke(x, y - s, x + s, y - s * .5f, color);
                Stroke(x, y - s, x - s, y - s * .5f, color);
                Stroke(x - s, y - s * .5f, x - s, y + s * .55f, color);
                Stroke(x + s, y - s * .5f, x + s, y + s * .55f, color);
                for (const auto dx : {-s, s})
                {
                    Stroke(x + dx, y + s * .55f, x, y + s, color);
                    Stroke(x + dx, y - s * .5f, x, y, color);
                }
                Stroke(x, y, x, y + s, color);
            }

            void Header(std::string_view api)
            {
                Box(0, 0, w, 60, Base);
                Box(0, 59, w, 1, Line);
                Stroke(22, 42, 22, 19, Mint, 4);
                Stroke(22, 19, 40, 41, Mint, 4);
                Stroke(40, 41, 40, 18, Mint, 4);
                Label(53, 14, 88, "NGIN", White, 21, true);
                Box(133, 16, 1, 28, Line);
                Box(239, 20, 1, 20, Line);
                Box(w - 237, 17, 1, 26, Line);
                Box(w - 216, 27, 7, 7, app.Document().Dirty() ? Gold : Mint, 4);
                Label(w - 200, 21, 107, app.Document().Dirty() ? "Unsaved" : "Saved", Muted, 12);
                Label(w - 88, 21, 66, api, White, 12, true, TextAlignment::End);
            }

            void Panels()
            {
                const auto& doc = app.Document();
                const auto* object = doc.Find(doc.Selected());
                Box(0, 60, 232, h - 92, Panel);
                Box(231, 60, 1, h - 92, Line);
                Box(right, 60, 296, h - 92, Panel);
                Box(right, 60, 1, h - 92, Line);
                Box(232, 60, right - 232, 44, Rail);
                Box(232, 103, right - 232, 1, Line);
                Label(19, 76, 158, "Hierarchy", White, 15, true);
                Box(0, h - 229, 231, 1, Line);
                Label(19, h - 215, 160, "Projects", White, 15, true);
                if (app.sources.Size() > Controller::ProjectCapacity)
                    Label(150, h - 212, 60, std::format("{}–{} / {}", app.projectScroll + 1,
                          app.projectScroll + Controller::ProjectCapacity, app.sources.Size()), Muted, 11,
                          false, TextAlignment::End);
                const auto objects = app.Scene().rows.Size(), meshes = app.Snapshot().objects.Size();
                Label(19, h - 65, 200, std::format("{} object{}  /  {} mesh{}", objects, objects == 1 ? "" : "s",
                      meshes, meshes == 1 ? "" : "es"), Muted, 12);
                Cube(255, 82, Mint);
                Label(273, 72, right - 405, app.Title(), White, 14, true);
                Box(248, 121, 106, 28, Ink(0x101923, .85f), 5);
                Label(248, 126, 106, app.camera.orthographic ? "Orthographic" : "Perspective", White, 12,
                      false, TextAlignment::Center);
                if (app.Playing())
                {
                    Box(232, 104, right - 232, h - 136, Mint, 0, 2);
                    Label(365, 125, 220, std::format("{}  /  Tick {}", app.paused ? "Paused" : "Playing", app.Snapshot().tick),
                          Mint, 13, true);
                }
                Label(right + 18, 76, 260, "Inspector", White, 15, true);
                Box(right + 1, 107, 295, 1, Line);
                if (!object)
                {
                    Label(right + 18, 132, 250, "Select an object to inspect", Muted);
                    return;
                }
                Box(right + 16, 121, 36, 36, Selected, 7);
                Cube(right + 34, 139, Mint, 9);
                for (const auto& row : app.Scene().rows)
                    if (row.id == object->id) Label(right + 65, 118, 212, row.name, White, 15, true);
                Label(right + 65, 140, 212, std::format("Object  {}   /   {}", object->id,
                      object->parent ? std::format("Parent  {}", object->parent) : "Root"), Muted, 12);
                Box(right, 171, 296, 1, Line);
                Label(right + 17, 182, 155, app.Playing() ? "Edit pose" : "Transform", White, 14, true);
                const auto fields = app.Properties();
                const char* labels[]{"Position   /   m", "Rotation   /   deg", "Scale"};
                for (unsigned i = 0; i < (fields.matrix ? 4u : 3u); ++i)
                    Label(right + 17, 219 + i * 70, 260,
                          fields.matrix && i ? std::format("Basis row {}", i) : std::string(labels[i]), Muted, 12);
                const float y = fields.matrix ? 515.f : 445.f;
                Box(right, y, 296, 1, Line);
                Label(right + 17, y + 15, 250, "Mesh renderer", White, 14, true);
                if (!object->mesh.value)
                {
                    Label(right + 17, y + 54, 260, "Transform only", Muted);
                    return;
                }
                const auto mesh = *app.Scene().pack.Mesh(object->mesh);
                const auto texture = *app.Scene().pack.Texture(mesh.texture);
                Box(right + 16, y + 50, 264, 48, Base, 6);
                Cube(right + 39, y + 74, Muted, 9);
                Label(right + 63, y + 55, 190, std::format("Mesh  {}", object->mesh.value), White, 13, true);
                Label(right + 63, y + 75, 190, std::format("{} vertices   /   {} triangles", mesh.vertexCount,
                      mesh.indexCount / 3), Muted, 11);
                Box(right + 16, y + 107, 264, 48, Base, 6);
                for (UInt32 j = 0; j < 8; ++j)
                    for (UInt32 i = 0; i < 8; ++i)
                    {
                        const UIntSize p = (UIntSize(j * texture.height / 8) * texture.width + i * texture.width / 8) * 4;
                        auto c = [&](int k) { return std::to_integer<unsigned>(texture.rgba8[p + k]) / 255.f; };
                        Box(right + 27 + 3*i, y + 119 + 3*j, 3, 3, {c(0), c(1), c(2), 1});
                    }
                Label(right + 63, y + 112, 190, std::format("Texture  {}", mesh.texture.value), White, 13, true);
                Label(right + 63, y + 132, 190, std::format("{} x {}   /   RGBA8", texture.width, texture.height), Muted, 11);
                if (y + 213 < h - 32)
                {
                    Label(right + 17, y + 174, 260, std::format("Mesh revision      {:016X}", mesh.revision), Dim, 11);
                    Label(right + 17, y + 194, 260, std::format("Texture revision  {:016X}", texture.revision), Dim, 11);
                }
            }

            void Button(const Control& c)
            {
                const auto x = float(c.box.x), y = float(c.box.y), a = float(c.box.width), b = float(c.box.height);
                const auto cx = x + a / 2, cy = y + b / 2;
                const auto over = c.enabled && c.box.Contains(app.mouse);
                const auto ink = c.enabled ? (over ? White : Muted) : Ink(0x505966);
                const auto accent = c.enabled ? Mint : Dim;
                const auto caption = [&](std::string_view text, Color color) {
                    Label(x, cy - 9, a, text, color, 12, true, TextAlignment::Center);
                };
                if (over) Box(x, y, a, b, Hover, 5);
                switch (c.action)
                {
                case Action::Save:
                    Box(x, y, a, b, over ? Hover : Rail, 5);
                    Box(x, y, a, b, Line, 5, 1);
                    Box(x + 13, cy - 7, 14, 14, ink, 2, 1.5f);
                    Box(x + 16, cy + 1, 8, 6, ink, 1, 1);
                    Box(x + 17, cy - 6, 6, 4, ink);
                    Label(x + 36, cy - 9, 44, "Save", c.enabled ? White : Dim, 13, true);
                    break;
                case Action::Undo:
                case Action::Redo:
                {
                    const auto sign = c.action == Action::Undo ? 1.f : -1.f;
                    Stroke(cx - sign * 8, cy - 3, cx + sign * 4, cy - 3, ink, 2);
                    Stroke(cx + sign * 4, cy - 3, cx + sign * 7, cy, ink, 2);
                    Stroke(cx + sign * 7, cy, cx + sign * 7, cy + 6, ink, 2);
                    Stroke(cx - sign * 8, cy - 3, cx - sign * 3, cy - 8, ink, 2);
                    Stroke(cx - sign * 8, cy - 3, cx - sign * 3, cy + 2, ink, 2);
                    break;
                }
                case Action::Play:
                {
                    Box(x, y, a, b, app.Playing() ? Ink(0xff9c8b) : (over ? Ink(0x87efd6) : Mint), 6);
                    if (app.Playing()) Box(x + 18, cy - 5, 11, 11, Base, 1);
                    else Triangle(x + 19, cy, Base);
                    Label(x + 38, cy - 10, 48, app.Playing() ? "Stop" : "Play", Base, 14, true);
                    break;
                }
                case Action::Step:
                    Triangle(cx - 7, cy, ink);
                    Box(cx + 6, cy - 6, 2, 12, ink);
                    break;
                case Action::Pause:
                    if (app.paused) Triangle(cx - 4, cy, Mint);
                    else for (int i : {-5, 2}) Box(cx + i, cy - 6, 3, 12, ink, 1);
                    break;
                case Action::Grid:
                    if (app.grid) Box(x, y, a, b, Selected, 5);
                    for (int i : {-6, 0, 6})
                    {
                        Box(cx + i, cy - 6, 1, 13, app.grid ? Mint : ink);
                        Box(cx - 6, cy + i, 13, 1, app.grid ? Mint : ink);
                    }
                    break;
                case Action::Frame: caption("Focus", ink); break;
                case Action::Reload:
                case Action::Reset:
                    for (int i = 0; i < 13; ++i)
                    {
                        const float t = -1.6f + .38f*i;
                        Stroke(cx + 6*std::cos(t), cy + 6*std::sin(t),
                               cx + 6*std::cos(t+.38f), cy + 6*std::sin(t+.38f), ink);
                    }
                    Stroke(cx - 7, cy - 5, cx - 6, cy + 1, ink);
                    Stroke(cx - 6, cy + 1, cx - 1, cy - 3, ink);
                    break;
                case Action::Matrix:
                    Box(x, y, a, b, over ? Hover : Rail, 4);
                    caption(app.Properties().matrix ? "TRS" : "Matrix", ink);
                    break;
                case Action::Select:
                {
                    const auto& row = app.Scene().rows[app.scroll + UIntSize((y - 112) / 34)];
                    const bool selected = c.id == app.Document().Selected();
                    if (selected) Box(x, y, a, b, Selected, 5);
                    const auto color = selected ? Mint : Muted;
                    const float offset = 33 + 16.f * std::min<UIntSize>(row.depth, 6);
                    if (row.depth)
                    {
                        Stroke(offset - 18, cy - 17, offset - 18, cy + 1, Line, 1);
                        Stroke(offset - 18, cy, offset - 11, cy, Line, 1);
                    }
                    if (app.Document().Find(c.id)->mesh.value) Cube(offset, cy, color, 6);
                    else
                    {
                        Box(offset - 6, cy - 6, 7, 7, color, 1, 1);
                        Box(offset - 1, cy - 1, 7, 7, color, 1, 1);
                    }
                    Label(offset + 17, cy - 9, 186 - offset, row.name, selected ? White : Muted, 13, selected);
                    break;
                }
                case Action::Project:
                {
                    const auto& project = app.sources[c.id];
                    const auto current = app.active == c.id;
                    if (current) Box(x, y, a, b, Rail, 5);
                    Label(x + 12, cy - 9, 145, project.name, current ? White : Muted, 13, current);
                    Box(x + 169, cy - 10, 34, 20, current ? Selected : Base, 4);
                    Label(x + 169, cy - 8, 34, project.pipeline == Pipeline::TwoD ? "2D" : "3D",
                          current ? Mint : Muted, 11, true, TextAlignment::Center);
                    break;
                }
                case Action::Field:
                {
                    const auto focus = int(c.id) == app.ActiveField();
                    Box(x, y, a, b, Base, 5);
                    Box(x, y, a, b, focus ? accent : over ? Dim : Line, 5, 1);
                    Label(x + 8, cy - 9, 14, std::string_view("XYZ").substr(c.id % 3, 1), Axes[c.id % 3], 12, true);
                    const auto value = app.Properties().values[c.id];
                    auto number = std::format("{:.3f}", value);
                    if (number == "-0.000") number = "0.000";
                    if (number.size() > 7) number = std::format("{:.3g}", value);
                    if (focus && !app.Typed().empty()) number = app.Typed();
                    if (focus) Box(x + 22, y + 6, a - 29, b - 12, Selected, 2);
                    Label(x + 22, cy - 9, a - 30, number, c.enabled ? White : Muted, 12, false, TextAlignment::End);
                    break;
                }
                case Action::SaveFirst: Box(x, y, a, b, Mint, 5); caption("Save", Base); break;
                case Action::Cancel: caption("Cancel", White); break;
                case Action::Discard: caption("Discard", Ink(0xff9989)); break;
                default: break;
                }
            }

            void Triangle(float x, float y, Color color)
            {
                for (int i = 0; i < 10; ++i)
                {
                    const auto d = 6 - .55f * i;
                    Box(x + i, y - d, 1, d * 2, color);
                }
            }

            void Footer()
            {
                Box(0, h - 32, w, 32, Base);
                Box(0, h - 32, w, 1, Line);
                const auto hover = app.Hit(app.mouse);
                std::string_view tip = app.camera.orthographic ? "Right drag   Pan     /     Wheel   Zoom     /     F   Focus"
                    : "Right drag   Orbit     /     Middle drag   Pan     /     Wheel   Zoom     /     F   Focus";
                if (hover.action == Action::Reload) tip = "Reload scene from disk";
                if (hover.action == Action::Reset) tip = "Reset the local transform";
                if (hover.action == Action::Undo) tip = "Undo    Ctrl + Z";
                if (hover.action == Action::Redo) tip = "Redo    Ctrl + Y";
                if (hover.action == Action::Field || app.ActiveField() >= 0)
                    tip = "Drag to adjust     /     Type a value     /     Enter   Apply     /     Esc   Cancel";
                if (app.Playing()) tip = "Arrows   Move     /     W S   Depth     /     Space   Pause     /     F6   Step     /     Esc   Stop";
                Label(18, h - 25, 207, app.sources[app.active].files.scene.filename().string(), Muted, 12);
                Label(248, h - 25, w - 385, app.message.empty() ? tip : std::string_view(app.message),
                      app.message.empty() ? Muted : Gold, 12);
                Label(w - 118, h - 25, 99, app.Playing() ? "PLAY MODE" : "EDIT MODE", Mint, 11, true, TextAlignment::End);
            }

            void Confirmation()
            {
                Box(0, 0, w, h, Ink(0x080c11, .75f));
                Box(w/2 - 210, h/2 - 90, 420, 180, Panel, 10);
                Box(w/2 - 210, h/2 - 90, 420, 180, Line, 10, 1);
                Label(w/2 - 184, h/2 - 66, 368, "Save changes?", White, 19, true);
                Label(w/2 - 184, h/2 - 24, 368, app.message.empty() ? app.Title() : app.message,
                      app.message.empty() ? Muted : Gold, 13);
            }
        };
    }

    auto Panels(const Controller& app, std::string_view api) -> UI::Views::View
    {
        Page page(app);
        if (app.Prompt()) page.Confirmation();
        else
        {
            page.Header(api);
            page.Panels();
            page.Footer();
        }
        for (const auto& c : app.controls) page.Button(c);
        return UI::Views::Canvas(std::move(page.children));
    }
}
