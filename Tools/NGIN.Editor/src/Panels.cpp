#include "Panels.hpp"
#include "Guides.hpp"
#include "MaterialPanel.hpp"
#include "PostPanel.hpp"

#include <NGIN/Editor/Inspector.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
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

        constexpr auto Base = Ink(0x161816), Pane = Ink(0x222522), Rail = Ink(0x1b1e1b),
                       Line = Ink(0x3c413c), Dim = Ink(0x89918a), Muted = Ink(0xb4bbb3), White = Ink(0xf2f2ea),
                       Gold = Ink(0xffb05f), Selected = Ink(0x48392b), Hover = Ink(0x323732), Paper = Ink(0xe4e9e0);
        constexpr Color Axes[]{Ink(0xff8383), Ink(0x7adc96), Ink(0x79b2ff)};

        struct Shape
        {
            UI::Rect rect;
            Color color;
            float radius{};
            float weight{}; // positive for a stroke, negative for a line segment
            TextureHandle texture{};
            UIntSize gradient{};
        };

        // One custom element holds editor guides and chrome. Native text labels
        // are separate retained nodes, sharing the same logical coordinates.
        struct Chrome final : ICustomElement
        {
            explicit Chrome(const Controller& app) : app(app) {}
            bool overlay{};
            const Controller& app;
            Containers::Vector<Shape> shapes;
            Containers::Vector<LinearGradient> gradients;

            auto Measure(CustomElementContext&, SizeConstraints available) -> UIResult<Size> override
            {
                return available.Constrain({app.width, app.height});
            }

            auto Paint(CustomElementContext&, PaintContext& paint) -> UIResult<void> override
            {
                if (!overlay) Gizmo(app, paint);
                for (const auto& shape : shapes)
                {
                    const auto box = shape.rect;
                    const auto radius = CornerRadius::Uniform(Dp{shape.radius});
                    if (shape.texture) paint.Image(shape.texture, box);
                    else if (shape.gradient) paint.FillGradient(box, radius, gradients[shape.gradient - 1]);
                    else if (shape.weight < 0)
                        paint.Line({box.x, box.y}, {box.width, box.height}, -shape.weight, shape.color);
                    else if (shape.weight > 0) paint.StrokeRounded(box, radius, shape.weight, shape.color);
                    else if (shape.radius > 0) paint.FillRounded(box, radius, shape.color);
                    else paint.Fill(box, shape.color);
                }
                return {};
            }
        };

        auto Bounds(UI::Rect rect) -> NodeProperties
        {
            NodeProperties properties;
            properties.canvasPlacement.offset = {rect.x, rect.y};
            properties.layout.preferredSize = {rect.width, rect.height};
            properties.layout.maximumSize = properties.layout.minimumSize = properties.layout.preferredSize;
            return properties;
        }

        struct Page
        {
            Controller& app;
            std::shared_ptr<Chrome> chrome;
            std::vector<Views::View> children;
            const float w, h;
            Previews& previews;

            Page(Controller& state, Previews& images)
                : app(state), chrome(std::make_shared<Chrome>(state)), w(state.width), h(state.height), previews(images)
            {
                children.push_back(Views::Custom(chrome, Bounds({0, 0, w, h})));
            }

            void Box(float x, float y, float width, float height, Color color, float r = 0, float stroke = 0)
            {
                chrome->shapes.PushBack({{x, y, width, height}, color, r, stroke});
            }

            void Ramp(float x, float y, float width, float height, Color from, Color to,
                      GradientDirection direction = GradientDirection::Horizontal)
            {
                chrome->gradients.PushBack({from, to, direction});
                chrome->shapes.PushBack({{x, y, width, height}, {}, 0, 0, {}, chrome->gradients.Size()});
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


            void Layer()
            {
                chrome = std::make_shared<Chrome>(app);
                chrome->overlay = true;
                children.push_back(Views::Custom(chrome, Bounds({0, 0, w, h})));
            }

            void Header()
            {
                Box(0, 0, w, Toolbar, Base);
                // Folded N mark. The unpainted notch separates the two planes.
                for (int i = 0; i < 6; ++i)
                {
                    Stroke(13 + i, 33, 17 + i, 14, Gold, 1.4f);
                    Stroke(18 + i, 14, 29 + i, 33, Ink(0xe58c42), 1.4f);
                    Stroke(29 + i, 33, 33 + i, 14, Gold, 1.4f);
                }
                Label(44, 11, 55, "NGIN", White, 17, true);
                Box(226, 13, 1, 21, Line);
                const auto title = app.Title() + (app.Unsaved() ? "  *" : "");
                Label(app.ui.toolbarEnd, 14, w - app.ui.toolbarEnd - (app.Playing() ? 339 : 262),
                      title, Paper, 14, true, TextAlignment::Center);
                Box(0, Toolbar - 1, w, 1, Line);
                Box(0, h - Footer, w, Footer, Base);
                Box(0, h - Footer, w, 1, Line);
            }

            void CustomView(Panel panel)
            {
                for (const auto& m : app.ui.Paint(app,panel))
                {
                    const auto color = Ink(m.rgb & 0xffffff);
                    switch (m.kind)
                    {
                    case ExtensionUI::Mark::Box: Box(m.x,m.y,m.u,m.v,color); break;
                    case ExtensionUI::Mark::Line: Stroke(m.x,m.y,m.u,m.v,color); break;
                    case ExtensionUI::Mark::Text: Label(m.x,m.y,m.u,m.text,color,12); break;
                    case ExtensionUI::Mark::Image:
                    case ExtensionUI::Mark::Swatch:
                    {
                        const auto image = m.kind == ExtensionUI::Mark::Image ?
                            previews.Upload(m.width,m.height,m.pixels) :
                            previews.Get(app.Scene().pack,m.mesh,false,bool(m.rgb));
                        if (image) chrome->shapes.PushBack({{m.x,m.y,m.u,m.v},{},0,0,image});
                        else Label(m.x,m.y,m.u,"Preview unavailable",Muted,12);
                        break;
                    }
                    }
                }
            }

            void Beds(std::string_view api)
            {
                if (!app.host) Header();
                if (app.desktop.windows[app.host].root < 0)
                {
                    Label(0, h * .5f, w, "Drop a tab here or choose Window to reopen a panel", Muted, 14,
                          false, TextAlignment::Center);
                }
                for (int i = 0; i < int(app.desktop.nodes.size()); ++i)
                {
                    const auto area = app.layout.areas[i];
                    if (!area.w) continue;
                    const auto& group = app.desktop.nodes[i];
                    if (!group.Group())
                    {
                        const auto b = app.layout.bars[i];
                        Box(b.x, b.y, b.w, b.h, Base);
                        continue;
                    }
                    Box(area.x, area.y, area.w, TabHeight, Rail);
                    Box(area.x, area.y + TabHeight - 1, area.w, 1, Line);
                    const auto p = app.Area(group.active);
                    if (group.active != Panel::View) Box(p.x, p.y, p.w, p.h, Pane);
                    switch (group.active)
                    {
                    case Panel::View:
                    {
                        Box(p.x, p.y, p.w, 38, Pane);
                        Box(p.x + 111, p.y + 9, 1, 20, Line);
                        const float occupied = app.previewAvailable ? 398 : app.camera.orthographic ? 330 : 323;
                        if (p.w > occupied + 112)
                        {
                            const auto camera = app.camera.orthographic ? "Orthographic" : "Perspective";
                            const auto text = app.flying ? std::string("Fly") :
                                app.Playing() ? std::format("{}   /   {}", app.paused ? "Paused" : "Play",
                                                     app.Snapshot().tick) : std::string(camera);
                            Label(p.x + (app.camera.orthographic ? 238 : 168), p.y + 10, p.w - occupied, text,
                                  app.Playing() || app.flying ? Gold : Muted, 12);
                        }
                        if (app.Playing()) Box(p.x, p.y + 38, p.w, p.h - 38, Gold, 0, 2);
                        CustomView(Panel::View);
                        break;
                    }
                    case Panel::Tree:
                        Box(p.x, p.y + 38, p.w, 1, Line);
                        if (!app.Scene().visibleRows.Size() && !app.Scene().treeFilter.empty())
                            Label(p.x + 14, p.y + 53, p.w - 28, "No matching objects", Muted);
                        break;
                    case Panel::Inspector: Inspector(p); break;
                    case Panel::Projects: ProjectTools(p); break;
                    case Panel::Details: Details(p, api); break;
#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
                    case Panel::Landscape: Landscape(p); break;
#endif
                    case Panel::Assets:
                        if (!app.Scene().visibleMeshes.Size())
                            Label(p.x + 14, p.y + 53, p.w - 28,
                                  app.Scene().meshes.Size() ? "No matching meshes" : "No cooked meshes", Muted);
                        break;
                    default: CustomView(group.active); break;
                    }
                }
            }

            void ProjectTools(Editor::Rect p)
            {
                const auto& jobs = app.jobs;
                if (!jobs.Enabled()) return;
                Box(p.x, p.y + 35, p.w, 1, Line);
                if (jobs.page == JobPage::Projects) return;
                if (jobs.page == JobPage::Actions)
                {
                    const auto& source = app.sources[app.active];
                    Label(p.x + 63, p.y + 10, p.w - 72, source.name, White, 13, true);
                    if (p.h >= 128)
                    {
                        const auto hint = source.files.manifest.empty() ? "No linked project" :
                            jobs.Running() ? "Open Output to stop the task" :
                            app.Unsaved() ? "Save before launch or package" :
                            std::format("{}   ·   Saved files", source.files.configuration.CStr());
                        Label(p.x + 10, p.y + 104, p.w - 20, hint, Muted, 11);
                    }
                    return;
                }

                const bool failed = jobs.state == JobState::Failed;
                const auto status = failed ? Axes[0] : jobs.Running() ? Gold : Paper;
                Label(p.x + 63, p.y + 10, p.w - (jobs.Running() ? 122 : 72),
                      std::format("{}   ·   {}", JobTitle(jobs.action), jobs.summary), status, 12, true);
                float y = p.y + 41;
                const float end = p.y + p.h - 34;
                if (end - y >= 58)
                {
                    Label(p.x + 10, y, p.w - 20, jobs.project, Paper, 12, true);
                    y += 18;
                }
                if (!jobs.diagnostic.empty() && end - y >= 37)
                {
                    Label(p.x + 10, y, p.w - 20, jobs.diagnostic, Axes[0], 11);
                    y += 18;
                }
                if (end - y >= 92)
                {
                    Label(p.x + 10, end - 18, p.w - 20,
                          "build/editor/logs/" + jobs.log.filename().string(), Dim, 11);
                }
                const auto available = end - y - (end - y >= 92 ? 20 : 0);
                const auto rows = UIntSize(std::max(0.f, std::floor(available / 17.f)));
                const auto last = jobs.lines.size() - std::min(jobs.offset, jobs.lines.size());
                const auto first = last - std::min(last, rows);
                for (auto i = first; i < last; ++i, y += 17)
                {
                    const auto& line = jobs.lines[i];
                    const bool error = line.contains("error:") || line.contains("FAIL") || line.contains("Error");
                    Label(p.x + 10, y, p.w - 20, line, error ? Axes[0] : Muted, 11);
                }
            }

            void AssetPanel(Editor::Rect p)
            {
                const auto& editor = app.studio;
                const auto& scene = app.Scene();
                const auto& book = scene.recipes;
                const auto id = editor.mesh;
                const auto mesh = *scene.pack.Mesh({id});
                const auto title = scene.MeshName(id);
                const auto x = p.x + 12.f, y = p.y;
                const auto width = p.w - 24.f;
                const bool geometry = editor.page == AssetPage::Mesh;
                const bool graph = editor.page == AssetPage::Graph;
                if (p.h < 144 || width < 130) return;
                Box(x,y+47,width,90,Rail,3);
                const auto side = width > 196 ? 78.f : 54.f;
                const auto artY = y + 92 - side * .5f;
                if (const auto handle = previews.Get(scene.pack,id,false,!geometry,editor.uv))
                    chrome->shapes.PushBack({{x+6,artY,side,side},{},0,0,handle});
                const auto left = x + side + 16, room = width - side - 22;
                Label(left,y+58,room,title,White,14,true);
                const auto uses = scene.meshUses.GetPtr(id);
                const auto sub = geometry ? std::format("{} instance{}",uses ? *uses : 0,uses && *uses == 1 ? "" : "s") :
                    graph ? "Material graph" : std::string(ShaderName(mesh.material.shading)) + "   /   studio";
                Label(left,y+81,room,sub,Muted,12);
                const auto& r = book.Get(id);
                const auto changed = r.SurfaceChanged() || r.proxy.has_value() || !r.graph.nodes.empty();
                Label(left,y+105,room,changed ? "Override" : "From source",changed ? Gold : Dim,12,true);
                if (p.h < 186) return;
                Box(p.x,y+180,p.w,1,Line);
                for (UIntSize i = 0; i < editor.rows.size(); ++i)
                {
                    const auto top = y + 185 + 30.f * i - app.inspectorOffset;
                    if (top < y+184 || top+26 > y+p.h) continue;
                    const auto& row = editor.rows[i];
                    using Field = AssetField;
                    const auto read = row.field == Field::Text;
                    const auto paired = row.field == Field::NewNode || row.field == Field::Probe;
                    const auto single = row.field == Field::Proxy || row.field == Field::Part || row.field == Field::AddPart;
                    const auto valueSpace = read ? width*.48f : paired ? 126.f : single ? 74.f : graph ? 85.f : 64.f;
                    const auto right = read ? x + width : x + width - 77;
                    const auto buttonOnly = single || paired;
                    const auto indent = row.field == Field::Link ? 7.f : 0.f;
                    const auto stop = buttonOnly ? x + width - valueSpace : right - valueSpace;
                    if (row.changed) Box(x-6,top+8,2,10,Gold,1);
                    if (row.field == Field::Link)
                    {
                        Stroke(x+2,top-5,x+2,top+13,Dim,1);
                        Stroke(x+2,top+13,x+9,top+13,Dim,1);
                    }
                    Label(x+indent,top+5,stop-x-indent-4,row.label,read ? Muted : Paper,12,false);
                    if (!buttonOnly)
                    {
                        if (!read) Box(stop,top+1,valueSpace-1,24,Base,2);
                        Label(stop+1,top+5,valueSpace-6,row.value,row.changed ? Gold : read ? Paper : White,12,false,TextAlignment::End);
                    }
                }
                if (app.inspectorLimit > 0)
                {
                    const auto height = p.h - 182;
                    const auto bar = height * height / (height + app.inspectorLimit);
                    Box(p.x+p.w-4,p.y+182+(height-bar)*app.inspectorOffset/app.inspectorLimit,3,bar,Dim);
                }
            }

            void Inspector(Editor::Rect p)
            {
                if (app.studio.mesh) { AssetPanel(p); return; }
                if (app.post.open || app.lighting.open)
                {
                    const auto lighting = app.lighting.open;
                    const auto lights = app.LightPreview();
                    const auto title = !lighting ? std::string("Post processing") : lights.empty() ? std::string("Lights") :
                        std::format("{} light  #{}", lights[app.lighting.Index(lights)].spot ? "Spot" : "Point",
                                    lights[app.lighting.Index(lights)].id);
                    Label(p.x+12, p.y+11, p.w-92, title, White, 14, true);
                    const auto status = app.previewLit && (lighting ? app.supportsLights : app.supportsPostProcessing) ?
                        (!lighting && app.freezeExposure ? "Scene   /   Exposure held" : "Scene   /   Live preview") :
                        app.previewAvailable && !app.previewLit ? "Scene   /   F8 for lit preview" : "Scene   /   Preview unavailable";
                    Label(p.x+12, p.y+33, p.w-24, status, Muted, 12);
                    Box(p.x, p.y+55, p.w, 1, Line);
                    if (app.inspectorLimit > 0 && p.h > 60)
                    {
                        const auto h = p.h - 60, bar = h*h / (h + app.inspectorLimit);
                        Box(p.x+p.w-4,p.y+60+(h-bar)*app.inspectorOffset/app.inspectorLimit,3,bar,Dim);
                    }
                    return;
                }
                const auto& doc = app.Document();
                const auto* object = doc.Find(doc.Selected());
                if (!object)
                {
                    Label(p.x + 14, p.y + 22, p.w - 28, "Select an object to inspect", Muted, 13);
                    return;
                }
                const auto x = p.x + 14, y = p.y - app.inspectorOffset;
                const auto inside = [&](float offset) { return y + offset >= p.y && y + offset + 22 < p.y + p.h; };
                if (inside(85))
                {
                    Box(p.x, y + 78, p.w, 1, Line);
                    Label(x, y + 86, p.w - 126, app.Document().AtFixedOrigin(app.Document().Selected()) ? "Fixed origin" :
                          app.Playing() ? "Live pose" : "Transform", White, 14, true);
                }
                const auto fields = TransformProperties(app.Properties().matrix);
                for (UIntSize i = 0; i < fields.size(); i += 3)
                {
                    const float row = 116 + 65 * (i / 3);
                    if (!inside(row)) continue;
                    Label(x, y + row, p.w - 70, fields[i].group.View(), Paper, 13);
                    Label(x + p.w - 65, y + row, 37, fields[i].unit.View(), Dim, 12, false, TextAlignment::End);
                }
                const float end = 130 + fields.size() / 3 * 65;
                if (inside(end))
                {
                    Box(p.x, y + end - 9, p.w, 1, Line);
                    Label(x, y + end, p.w - 28, "Mesh", White, 14, true);
                }
                if (app.inspectorLimit > 0)
                {
                    const auto bar = p.h * p.h / (p.h + app.inspectorLimit);
                    Box(p.x + p.w - 4, p.y + (p.h - bar) * app.inspectorOffset / app.inspectorLimit, 3, bar, Dim);
                }
            }

#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
            void Landscape(Editor::Rect p)
            {
                const auto x = p.x + 12, w = p.w - 24;
                if (app.camera.orthographic || p.h < 360 || p.w < 216)
                {
                    if (p.h > 40) Label(x, p.y + 14, w, app.camera.orthographic ?
                        "Open a 3D scene" : "Expand to edit landscape", Muted, 13);
                    return;
                }
                if (app.land.plan.open)
                {
                    const auto& plan = app.land.plan;
                    const auto info = WorldTools::Read(app);
                    const auto y = p.y + WorldTools::Side(w,p.h) + 131;
                    Label(x,y-48,w,info.title,Paper,13);
                    Label(x,y-27,w,info.detail,Muted,12);
                    if (plan.page == WorldTools::Button::Why) Label(x,y+34,w,info.parameter,Muted,12);
                    auto hint = plan.before ? "Original landscape" : plan.draft ? "Review proposal" : "Click to place   /   Drag to move";
                    if (plan.page == WorldTools::Button::Why && !plan.draft) hint = "Pick a point on the map";
                    if (plan.page == WorldTools::Button::Rules && !plan.draft) hint = "Select a rule to inspect its inputs";
                    if (plan.page == WorldTools::Button::Ground && !plan.draft) hint = "Click a field to cycle properties";
                    if (plan.draft && plan.revision != app.Document().Revision()) hint = "Scene changed. Cancel to reset";
                    Label(x,y+97,w,plan.blocked && !plan.before ? plan.issue : hint,
                          plan.blocked ? Axes[0] : plan.draft ? Gold : Dim,12);
                    return;
                }
                const auto size = std::min(w, p.h - 355), y = p.y + size + 134;
                const auto& surface = app.SurfacePreview();
                Label(x, y - 25, w, std::format("{:.0f} m", app.land.extent), Dim, 12);
                const auto center = app.land.center;
                Label(x+63, y-25, w-63, std::format("X {:.0f}   Z {:.0f}", center.X(), center.Y()),
                      Muted, 12, false, TextAlignment::End);
                const auto parameter = [&](float offset, std::string_view name, std::string_view value) {
                    const auto column = (w-72) * .5f;
                    Label(x, y+offset+3, column, name, Paper);
                    Label(x+column, y+offset+3, column, value, Muted, 13, false, TextAlignment::End);
                };
                constexpr std::string_view zones[]{"Natural","Meadow","Spruce","Birch","Autumn"};
                constexpr std::string_view species[]{"Spruce","Birch","Maple"};
                if (app.land.brush == 5) parameter(0, "Scale", std::format("{:.2f}×", app.land.treeScale));
                else parameter(0, "Radius", std::format("{:.3g} m", app.land.radius));
                if (app.land.brush == 4) parameter(30, "Biome", zones[UIntSize(app.land.biome)]);
                else if (app.land.brush == 5) parameter(30, "Tree", species[UIntSize(app.land.species)]);
                else if (app.land.brush >= 6) parameter(30, "Planted", std::to_string(surface.trees.Size()));
                else parameter(30, "Height", app.land.brush < 2 ? std::format("{:.3g} m", app.land.strength) : "—");
                parameter(60, "Wind", std::format("{:.2f}×", surface.wind));
                Box(p.x, y + 91, p.w, 1, Line);
                Label(x, y + 97, w - 78, "Camera", White, 14, true);
                Label(x + w - 78, y + 98, 78, std::format("{:.2f} s", app.land.tick / 60), Gold, 13, false, TextAlignment::End);
                parameter(121, "Lens", std::format("{:.1f}°", app.camera.fov * 180 / std::numbers::pi));
            }

            void PlanRules(float x, float y, float side, const WorldTools::RuleRows& rows)
            {
                const auto& p = app.land.plan;
                const auto& zone = *rows.zone;
                const auto& nodes = zone.rules;
                float values[32]{};
                const auto score = zone.Evaluate(p.x,p.z,values);
                Box(x,y,side,side,Base,3);
                Label(x+12,y+10,side-96,zone.fern ? "Fern habitat" : "Tree habitat",Paper,13,true);
                Label(x+side-93,y+11,80,std::format("v{}     {:.2f}",zone.ruleVersion,score),Gold,12,false,TextAlignment::End);
                Box(x+12,y+33,side-24,1,Line);
                const auto middle = [&](UIntSize i) { return y + rows.top + (float(i-rows.first)+.5f)*rows.pitch; };
                const auto left = x + std::clamp(side * .22f, 35.f, 104.f);
                const auto width = x+side-left-14;
                const auto h = std::min(40.f,rows.pitch-6);
                for (auto i = rows.first; i < rows.end; ++i)
                {
                    const auto& node = nodes[i];
                    for (auto input : {node.a,node.b})
                    {
                        if (!input) continue;
                        const auto source = std::ranges::find(nodes,input,&Scene::Rule::id);
                        if (source == nodes.end()) continue;
                        const auto sourceIndex = UIntSize(source-nodes.begin());
                        const auto lane = left - 12 - (left-x-23) * ((sourceIndex+1)%5)/4;
                        const auto from = sourceIndex < rows.first ? y+38 : middle(sourceIndex);
                        const auto to = middle(i) + (node.b ? input == node.b ? 6.f : -6.f : 0.f);
                        const auto color = i == rows.active || sourceIndex == rows.active ? Gold : Ink(0x779585);
                        Stroke(left,from,lane,from,color,1.35f);
                        Stroke(lane,from,lane,to,color,1.35f);
                        Stroke(lane,to,left,to,color,1.35f);
                        Box(left-4,to-2,4,4,color,2);
                    }
                }
                for (auto i = rows.first; i < rows.end; ++i)
                {
                    const auto& node = nodes[i];
                    const auto u = middle(i);
                    const bool chosen = i == rows.active;
                    const auto accent = chosen ? Gold : Paper;
                    Box(left,u-h*.5f,width,h,chosen ? Selected : Pane,3);
                    Box(left,u-h*.5f,3,h,chosen ? Gold : Ink(0x749981),1);
                    const auto space = width > 166 ? 43.f : 29.f;
                    Label(left+10,u-9,space-10,std::to_string(node.id),chosen ? Gold : Dim,12);
                    Label(left+space,u-9,width-space-48,WorldTools::Operations[UIntSize(node.op)],accent,12);
                    Label(left+width-49,u-9,40,std::format("{:.2f}",values[i]),accent,12,false,TextAlignment::End);
                    if (width > 188 && node.a)
                    {
                        const auto ports = node.b ? std::format("{}, {}",node.a,node.b) : std::to_string(node.a);
                        Label(left+width-111,u-9,50,ports,Dim,11,false,TextAlignment::End);
                    }
                }
            }

            void PlanMap(float x, float y, float side, float cx, float cy, float scale)
            {
                const auto& land = app.SurfacePreview();
                const auto& plan = app.land.plan;
                const auto& w = land.world;
                const auto inside = [&](float u, float v) {
                    return u > x+5 && u < x+side-5 && v > y+5 && v < y+side-5;
                };
                const auto circle = [&](float px, float pz, float r, Color color) {
                    const float u = cx+px*scale, v = cy+pz*scale;
                    for (int i = 0; i < 80; ++i)
                    {
                        const auto a = u + r * scale * std::cos(i*.07854f);
                        const auto b = v + r * scale * std::sin(i*.07854f);
                        if (inside(a,b)) Box(a-1,b-1,2,2,color);
                    }
                };
                // Site marks are surviving candidates in their exact home cells.
                // Hide the points at wide zoom where a tree no longer resolves.
                if (app.land.extent <= 192)
                {
                    const auto i0 = Scene::HomeCell((x-cx)/scale), j0 = Scene::HomeCell((y-cy)/scale);
                    const auto i1 = Scene::HomeCell((x+side-cx)/scale), j1 = Scene::HomeCell((y+side-cy)/scale);
                    for (int j = j0; j <= j1; ++j)
                        for (int i = i0; i <= i1; ++i)
                        {
                            const auto d = Scene::EvaluateSite(land,i,j);
                            const auto u = cx+d.site.x*scale, v = cy+d.site.z*scale;
                            if (d.accepted && inside(u,v)) Box(u-1.6f,v-1.6f,3.2f,3.2f,Ink(0xd0e89b,.8f),2);
                        }
                }
                for (const auto& z : w.zones)
                {
                    const auto color = z.id == plan.zone ? Gold : Ink(0xc3eea2,.65f);
                    circle(z.x,z.z,z.radius,color);
                    const float u = cx+z.x*scale, v = cy+z.z*scale;
                    if (inside(u,v)) Box(u-3,v-3,6,6,color,3);
                }
                if (plan.page == WorldTools::Button::Shape)
                    for (const auto& s : w.sculpts)
                        if (s.id == plan.sculpt) circle(s.x,s.z,s.radius,Gold);
                for (const auto& p : w.protections)
                    circle(p.x,p.z,p.radius,Ink(0xff8667));
                const auto path = [&](const Scene::Route& r, bool original) {
                    const auto color = original ? Ink(0xe4ddca,.46f) :
                        r.kind == Scene::RouteKind::Road ? Ink(0xffedc4) : Ink(0x9fe5fa);
                    r.VisitSegments([&](const Scene::Anchor& a, const Scene::Anchor& b) {
                        const auto dx = b.x-a.x, dz = b.z-a.z;
                        const auto pixels = std::hypot(dx,dz)*scale;
                        const auto steps = std::clamp(int(pixels / 5)+1,1,2048);
                        float u = cx+a.x*scale, v = cy+a.z*scale;
                        for (int i = 1; i <= steps; ++i)
                        {
                            const float t = float(i)/steps;
                            const float s = cx + (a.x+t*dx)*scale, q = cy + (a.z+t*dz)*scale;
                            if ((!original || i%2) && inside(u,v) && inside(s,q)) Stroke(u,v,s,q,color,1.35f);
                            u = s;
                            v = q;
                        }
                    });
                    if (original) return;
                    for (const auto& a : r.points)
                    {
                        const auto u = cx+a.x*scale, v = cy+a.z*scale;
                        if (!inside(u,v)) continue;
                        const bool active = plan.route == r.id && plan.anchor == a.id;
                        Box(u-5,v-5,10,10,Base,active ? 1 : 5);
                        Box(u-3,v-3,6,6,active ? Gold : color,active ? 0 : 3);
                    }
                };
                if (plan.draft && !plan.before)
                    for (const auto& r : app.Document().Document().landscape.world.routes)
                        if (r.id == plan.route) path(r,true);
                for (const auto& r : w.routes) path(r,false);
                if (plan.open && plan.page == WorldTools::Button::Why)
                {
                    const auto u = cx+plan.x*scale, v = cy+plan.z*scale;
                    if (inside(u,v)) { Box(u-5,v-1,10,2,White); Box(u-1,v-5,2,10,White); }
                    const auto site = Scene::EvaluateSite(land,Scene::HomeCell(plan.x),Scene::HomeCell(plan.z));
                    circle(site.site.x,site.site.z,5/scale,site.accepted ? Gold : Axes[0]);
                }
                if (plan.open && side > 140)
                {
                    const auto metres = std::pow(2.f,std::floor(std::log2(side*.24f/scale)));
                    Box(x+6,y+side-26,74,20,Ink(0x111513,.76f),2);
                    Label(x+12,y+side-24,60,std::format("{:.0f} m",metres),Paper,11);
                    Box(x+6,y+side-5,metres*scale,2,Paper);
                }
            }

            void Map(float x, float y, float side, bool over)
            {
                const auto& surface = app.SurfacePreview();
                const WorldTools::RuleRows rows(app.land.plan,surface.world,side);
                if (app.land.plan.open && rows.zone) { PlanRules(x,y,side,rows); return; }
                const auto unit = side / app.land.extent;
                const auto cx = x + side / 2 - float(app.land.center.X()) * unit;
                const auto cy = y + side / 2 - float(app.land.center.Y()) * unit;
                if (auto image = previews.Relief(app)) chrome->shapes.PushBack({{x,y,side,side}, {}, 0, 0, image});
                else Box(x, y, side, side, Base);
                const auto inside = [&](float u, float v) { return u > x+3 && u < x+side-3 && v > y+3 && v < y+side-3; };
                // Sample at fixed world coordinates while panning.
                const float spacing = app.land.extent / 28;
                const auto left = int(std::floor((x - cx) / (unit * spacing)));
                const auto top = int(std::floor((y - cy) / (unit * spacing)));
                if (surface.world.id) PlanMap(x,y,side,cx,cy,unit);
                else for (int j = top; j <= top + 29; ++j)
                    for (int i = left; i <= left + 29; ++i)
                    {
                        const auto hash = (UInt32(i) + UInt32(j) * 373u) * 2654435761u;
                        const float px = (i + float(hash & 255) / 255) * spacing;
                        const float pz = (j + float((hash >> 12) & 255) / 255) * spacing;
                        const auto s = surface.Sample(px, pz);
                        const auto u = cx + px * unit, v = cy + pz * unit;
                        if (!s.exclude && (hash >> 24) < 70 * s.cover && inside(u,v))
                            Box(u-1, v-1, 2, 2, s.cover > 1 ? Ink(0xc8f184) : Ink(0x9abb95, .7f), 1);
                    }
                if (cx > x && cx < x+side) Box(cx, y, 1, side, Ink(0xb8ccb4, .25f));
                if (cy > y && cy < y+side) Box(x, cy, side, 1, Ink(0xb8ccb4, .25f));
                for (const auto& tree : surface.trees)
                {
                    const auto u = cx + tree.x * unit, v = cy + tree.z * unit;
                    if (!inside(u,v)) continue;
                    constexpr unsigned colors[]{0x6ad9ba, 0xd3f487, 0xff9568};
                    Box(u-3,v-3,6,6,Base,3);
                    Box(u-2,v-2,4,4,tree.id == app.land.grabbed ? White : Ink(colors[UIntSize(tree.species)]),2);
                }
                for (const auto& item : app.Snapshot().objects)
                {
                    const auto p = item.current.Translation();
                    const auto u = cx + float(p.X()) * unit, v = cy + float(p.Z()) * unit;
                    if (inside(u,v)) Box(u-2, v-2, 4, 4, White);
                }
                float a{}, b{};
                bool start = true;
                for (const auto& key : surface.camera)
                {
                    if (app.land.plan.open) break;
                    const auto u = cx + key.x * unit, v = cy + key.z * unit;
                    if (!start && inside(a,b) && inside(u,v)) Stroke(a,b,u,v,Gold,1.3f);
                    if (inside(u,v)) Box(u-2,v-2,5,5,Gold,2);
                    start = false;
                    a = u; b = v;
                }
                const auto eye = app.camera.Origin();
                const float u0 = cx + float(eye.X()) * unit, v0 = cy + float(eye.Z()) * unit;
                if (inside(u0, v0))
                {
                    const auto v = app.SceneViewport();
                    const auto half = std::atan(std::tan(app.camera.fov / 2) * v.width / std::max(1., v.height));
                    for (auto angle : {app.camera.yaw - half, app.camera.yaw + half})
                    {
                        const auto dx = float(std::sin(angle)), dy = float(std::cos(angle));
                        float r = 30;
                        while (r > 0 && !inside(u0-r*dx,v0-r*dy)) r -= 1;
                        Stroke(u0,v0,u0-r*dx,v0-r*dy,Ink(0x9deaff),1.55f);
                    }
                    Box(u0-3,v0-3,6,6,Ink(0x9deaff),3);
                }
                if (over && !app.land.plan.open)
                {
                    const float u = float(app.mouse.X()), v = float(app.mouse.Y()), r = app.land.BrushRadius() * unit;
                    for (int i = 0; i < 80; ++i)
                    {
                        const auto dx = u + r * std::cos(i * .07854f), dy = v + r * std::sin(i * .07854f);
                        if (inside(dx,dy)) Box(dx-1,dy-1,2,2,Gold);
                    }
                }
            }

#endif
            void Details(Editor::Rect p, std::string_view api)
            {
                const auto top = p.y + (app.previewLit && !app.supportsSunViews ? 80.f : 111.f);
                const auto height = p.y + p.h - top;
                if (height <= 0) return;
                float y = top - app.detailsOffset;
                DetailRows(p, api, top, y);
                app.detailsLimit = std::max(0.f, y + app.detailsOffset - top - height);
                app.detailsOffset = std::min(app.detailsOffset, app.detailsLimit);
                if (app.detailsLimit > 0)
                {
                    const auto h = height * height / (height + app.detailsLimit);
                    Box(p.x + p.w - 6, top + (height - h) * app.detailsOffset / app.detailsLimit, 3, h, Dim, 2);
                }
            }

            void DetailRows(Editor::Rect p, std::string_view api, float top, float& y)
            {
                const auto item = [&](std::string_view name, std::string_view value) {
                    if (y >= top && y + 40 <= p.y + p.h)
                    {
                        Label(p.x + 14, y, p.w - 28, name, Dim, 12);
                        Label(p.x + 14, y + 17, p.w - 28, value, White, 13);
                    }
                    y += 49;
                };
                const auto& capture = app.capture;
                if (capture.passes.Size())
                {
                    const auto& pass = capture.passes[capture.selected];
                    item(std::format("Frame {}    /    Pass {} of {}", capture.frame, capture.selected + 1,
                                     capture.passes.Size()), pass.name);
                    item(pass.queue, pass.us < 0 ? "GPU timing unavailable" : std::format("{:.2f} µs", pass.us));
                    item("Graph memory", std::format("{:.1f} KiB   {:.1f} KiB reused", capture.physical / 1024.,
                         (capture.logical - capture.physical) / 1024.));
                    item("Synchronization", std::format("{} barriers   {} external waits", pass.barriers, pass.waits));
                    for (auto i : pass.dependencies)
                        item(std::format("After pass {}", i + 1), capture.passes[i].name);
                    for (const auto& use : pass.uses)
                    {
                        item(use.name, use.access);
                        if (!use.transient) continue;
                        if (y - 10 >= top && y <= p.y + p.h)
                        {
                            const auto step = (p.w - 28) / capture.passes.Size();
                            Box(p.x + 14, y - 10, p.w - 28, 4, Line);
                            Box(p.x + 14 + step * use.first, y - 10, step * (use.last - use.first + 1), 4, Dim);
                            Box(p.x + 14 + step * capture.selected, y - 10, step, 4, Gold);
                        }
                        y += 9;
                    }
                    return;
                }
                const auto id = app.InspectMesh();
                if (app.previewLit)
                {
                    const auto& stats = app.previewStats;
                    if (stats.hasDraws)
                    {
                        item(stats.provider ? stats.provider : "Geometry", std::format("{} draws   CPU {:.2f} ms", stats.draws, stats.cpuMs));
                        item("GPU work", stats.gpuFrame ? std::format("{:.2f} ms   {} frames ago", stats.gpuUs / 1000., stats.frame - stats.gpuFrame)
                            : stats.hasGpuTimers ? "Pending" : "Timers unavailable");
                    }
                    if (app.Streaming())
                    {
                        item(app.pinnedView ? "Two views" : "One view",
                             std::format("{} selected   {} visible", stats.selected, stats.cells));
                        item("Resident", std::format("{} pages   {:.1f} MiB", stats.pages, stats.arenaBytes / 1048576.));
                        item("Streaming", std::format("{} queued   {} blending", stats.pending, stats.transitions));
                        item("Parents", std::format("{} covering gaps", stats.missed));
                        item("Vegetation", std::format("{} stems   {} proxies", stats.trees, stats.proxies));
                        item("Terrain + plants", std::format("{:.2f} M triangles", stats.triangles / 1e6));
                        return;
                    }
                    item("Visible cells", std::format("{} total   {} detailed", stats.cells, stats.detailCells));
                    item("Submitted", std::format("{} trees   {:.2f} M triangles", stats.trees, stats.triangles / 1e6));
                    item("Residency", std::format("{:.1f} MiB   {} missing", stats.arenaBytes / 1048576., stats.missed));
                    item("Upload", std::format("{:.1f} KiB", stats.uploadBytes / 1024.));
                    if (!stats.hasDraws && stats.gpuUs >= 0) item("GPU time", std::format("{:.2f} ms", stats.gpuUs / 1000.));
                    const auto& hit = app.previewHit;
                    if (hit.object || hit.tree)
                        item(hit.tree ? std::format("Picked tree {}", hit.tree) : std::format("Picked object {}", hit.object),
                             std::format("{:.2f}   {:.2f}   {:.2f}", hit.position[0], hit.position[1], hit.position[2]));
                    return;
                }
                if (id)
                {
                    item(std::format("Isolated mesh {}", id), app.overlay == Controller::Overlay::Levels ?
                         "Fine green, medium amber, coarse violet" : "Brighter amber means more layers");
                    if (app.metrics.mesh == id)
                        item("Selected instance", std::format("{} of {} patches visible, max LOD {}",
                             app.metrics.visible, app.metrics.tested, app.metrics.maxLevel));
                }
                else
                {
                    item(api, app.sources[app.active].files.scene.filename().string());
                    item("Contents", std::format("{} objects, {} instances", app.Scene().rows.Size(), app.Snapshot().objects.Size()));
                    if (app.overlay == Controller::Overlay::Motion) item("Motion", "Object displacement ×10 per tick");
                }
                if (app.metrics.passes.Size())
                {
                    item("Viewport", std::format("{} draws, {} bytes uploaded", app.metrics.draws, app.metrics.uploadBytes));
                    for (const auto& pass : app.metrics.passes)
                    {
                        if (y >= top && y + 22 <= p.y + p.h)
                        {
                            Label(p.x + 14, y, p.w - 106, pass.name, Paper, 12);
                            Label(p.x + p.w - 92, y, 78, pass.us < 0 ? "—" : std::format("{:.1f} µs", pass.us),
                                  Muted, 12, false, TextAlignment::End);
                        }
                        y += 22;
                    }
                    y += 8;
                }
                if (app.Scene().imported.Size()) item("Assets", "In memory only");
                else item("Cooked pack", app.sources[app.active].files.pack.filename().string());
                const auto* object = app.Document().Find(app.Document().Selected());
                if (!object) return;
                item(ObjectProperties()[0].label.View(), std::to_string(object->id));
                if (!object->mesh.value) return;
                const auto mesh = *app.Scene().pack.Mesh(object->mesh);
                MaterialDetails(mesh, item);
                const auto texture = *app.Scene().pack.Texture(mesh.texture);
                if (const auto* path = app.Scene().imported.GetPtr(object->mesh.value)) item("Mesh source", *path);
                if (const auto* path = app.Scene().imported.GetPtr(mesh.texture.value)) item("Texture source", *path);
                item("Geometry", std::format("{} vertices, {} triangles", mesh.vertexCount, mesh.indexCount / 3));
                item("Mesh revision", std::format("{:016X}", mesh.revision));
                item("Texture", std::format("{}  /  {} × {}", mesh.texture.value, texture.width, texture.height));
                item("Texture revision", std::format("{:016X}", texture.revision));
            }

            void Thumbnail(float x, float y, UInt64 id, float side = 28)
            {
                if (!id) { Cube(x + 13, y + 13, Dim); return; }
                const auto handle = previews.Get(app.Scene().pack, id, app.camera.orthographic);
                if (handle) chrome->shapes.PushBack({{x,y,side,side}, {}, 0, 0, handle});
                else Cube(x + side / 2, y + side / 2, Dim);
            }

            auto Name(UInt64 id) const -> std::string_view
            {
                for (const auto& row : app.Scene().rows) if (row.id == id) return row.name;
                return {};
            }

            void TintControl(Action action, float x, float y, float w, float h, Color ink)
            {
                const auto& picker = app.tintPicker;
                const auto& tint = app.Document().Find(app.Document().Selected())->tint.channels;
                const auto color = [](float hue) {
                    const auto rgba = TintPicker{hue, 1, 1}.Sample(1).channels;
                    return Color{rgba[0], rgba[1], rgba[2], 1};
                };
                const auto marker = [&](float u, float v, float width, float height) {
                    Box(u-1, v-1, width+2, height+2, Base, 2, 1);
                    Box(u, v, width, height, White, 1, 1.5f);
                };
                if (action == Action::Tint)
                {
                    const auto cy = y + h / 2;
                    Label(x, cy - 10, w - 76, "Tint and opacity", Paper, 13);
                    Box(x+w-66, cy-8, 44, 16, {tint[0], tint[1], tint[2], 1}, 2);
                    const float d = app.tintOwner ? -2.f : 2.f;
                    Stroke(x+w-13, cy-d, x+w-9, cy+d, ink);
                    Stroke(x+w-9, cy+d, x+w-5, cy-d, ink);
                }
                else if (action == Action::Saturation)
                {
                    Ramp(x, y, w, h, {1,1,1,1}, color(picker.hue));
                    Ramp(x, y, w, h, {0,0,0,0}, {0,0,0,1}, GradientDirection::Vertical);
                    const auto u = x+w*picker.saturation, v = y+h*(1-picker.value);
                    Box(u-6, v-6, 12, 12, Base, 6, 2);
                    Box(u-5, v-5, 10, 10, White, 5, 1.5f);
                }
                else if (action == Action::Hue)
                {
                    for (int i = 0; i < 6; ++i)
                        Ramp(x, y+i*h/6, w, h/6, color(i/6.f), color((i+1)/6.f), GradientDirection::Vertical);
                    marker(x-2, y+h*picker.hue-2, w+4, 4);
                }
                else
                {
                    Box(x, y, w, h, Dim);
                    for (int i = 0; i*8 < w; ++i)
                        Box(x+i*8, y+8*(i%2), std::min(w-i*8, 8.f), 8, Line);
                    Ramp(x, y, w, h, {0,0,0,0}, {tint[0],tint[1],tint[2],1});
                    marker(x+w*tint[3]-2, y-2, 4, h+4);
                }
            }

            void PostSetting(const Control& c, bool over, Color ink, Color accent)
            {
                using enum PostItem;
                const auto x = float(c.box.x), y = float(c.box.y), a = float(c.box.width);
                const auto& settings = app.PostPreview();
                const auto item = PostItem(c.id);
                if (const auto heading = PostSection(item); !heading.empty())
                    Label(x, y-21, app.Area(Panel::Inspector).w-24, heading, Paper, 12, true);
                if (item >= Exposure)
                {
                    const auto& field = Slider(item);
                    const auto value = settings.*field.member;
                    const auto t = float((value-field.low) / (field.high-field.low));
                    const auto decimals = field.step >= 1 ? 0 : field.step < .01f ? 3 : 2;
                    const auto text = std::format("{:.{}f}{}", value, decimals, field.unit);
                    Box(x, y, a, 30, over ? Hover : Rail, 2);
                    Label(x+7, y+2, a-95, field.label, ink, 12);
                    Label(x+a-88, y+2, 81, text, c.enabled ? Paper : Dim, 12, true, TextAlignment::End);
                    Box(x+7, y+23, a-14, 2, Line, 1);
                    if (t > 0) Box(x+7, y+23, t*(a-14), 2, accent, 1);
                    Box(x+5+t*(a-14), y+20, 4, 8, over ? White : accent, 2);
                    return;
                }
                auto label = PostButtons[c.id].label;
                bool selected = false;
                switch (item)
                {
                case AgX: selected = settings.tone == Scene::ToneMapper::AgX; break;
                case ACES2: selected = settings.tone == Scene::ToneMapper::ACES2; break;
                case Neutral: selected = settings.tone == Scene::ToneMapper::Neutral; break;
                case Classic: selected = settings.tone == Scene::ToneMapper::Classic; break;
                case Interior: selected = settings.tone == Scene::ToneMapper::Interior; break;
                case Manual: selected = !settings.automatic; break;
                case Automatic: selected = settings.automatic; break;
                case Freeze:
                    selected = app.freezeExposure;
                    if (selected) label = "Resume";
                    break;
                case Center: selected = settings.centerWeighted; break;
                case Uniform: selected = !settings.centerWeighted; break;
                case Normal: case Histogram: case FalseColor: case Calibration:
                    selected = app.postDebug == unsigned(item) - unsigned(Normal);
                    break;
                default: break;
                }
                Box(x, y, a, 30, selected ? Selected : (over ? Hover : Rail), 3);
                Label(x, y+6, a, label, selected ? accent : ink, 12, true, TextAlignment::Center);
            }

            void Button(const Control& c)
            {
                const auto x = float(c.box.x), y = float(c.box.y), a = float(c.box.width), b = float(c.box.height);
                const auto cx = x + a / 2, cy = y + b / 2;
                const bool over = c.enabled && app.inputHost == app.host && app.context.host < 0 && !app.PointerCaptured() &&
                                  app.Hit(app.mouse).action == c.action &&
                                  c.box.Contains(app.mouse) && app.menu == Action::None && !app.palette.Active();
                const auto ink = c.enabled ? (over ? White : Muted) : Ink(0x606660);
                const auto accent = c.enabled ? Gold : Dim;
                const auto caption = [&](std::string_view text, Color color, float size = 13) {
                    Label(x, cy - size * .72f, a, text, color, size, true, TextAlignment::Center);
                };
                if (c.extension && c.action == Action::None)
                {
                    if (c.id >= app.ui.buttons.size()) return;
                    Box(x,y,a,b,over ? Hover : Rail,4);
                    caption(app.ui.buttons[c.id].label,ink,12);
                    return;
                }
                // Place each mark on the same 18 dp grid, with its centre aligned
                // to the current monitor rather than the primary display.
                const auto ox = std::round(cx * app.scale) / app.scale;
                const auto oy = std::round(cy * app.scale) / app.scale;
                constexpr float weight = 1.7f;
                const auto line = [&](float u, float v, float s, float t, Color color) {
                    Stroke(ox + u, oy + v, ox + s, oy + t, color, weight);
                };
                const auto arc = [&](float radius, float from, float to, Color color) {
                    constexpr auto turn = std::numbers::pi_v<float> / 180.f;
                    const int steps = std::max(1, int(std::ceil(std::abs(to - from) / 15.f)));
                    for (int i = 0; i < steps; ++i)
                    {
                        const float a = std::lerp(from, to, float(i) / steps) * turn;
                        const float b = std::lerp(from, to, float(i + 1) / steps) * turn;
                        line(radius * std::cos(a), radius * std::sin(a),
                             radius * std::cos(b), radius * std::sin(b), color);
                    }
                };
                if (over) Box(x, y, a, b, Hover, 2);
                auto icon = c.action;
                if (!app.host && y < Toolbar)
                {
                    if (icon == Action::UndoAsset) icon = Action::Undo;
                    if (icon == Action::RedoAsset) icon = Action::Redo;
                    if (icon == Action::SaveAssets) icon = Action::Save;
                }
                switch (icon)
                {
                case Action::PostInspector:
                {
                    const auto active = c.id ? app.post.advanced : app.post.open && app.Showing(Panel::Inspector);
                    Box(x,y,a,b,active ? Selected : (over ? Hover : Rail),3);
                    if (c.id)
                    {
                        const auto d = active ? -2.f : 2.f;
                        Stroke(x+10,cy-d,x+14,cy+d,ink);
                        Stroke(x+14,cy+d,x+18,cy-d,ink);
                        Label(x+26, y+6, a-32, "Metering and adaptation", active ? accent : ink, 12, true);
                    }
                    else caption("Post FX",active ? accent : ink,12);
                    break;
                }
                case Action::PostControl: PostSetting(c,over,ink,accent); break;
                case Action::LightControl:
                {
                    using enum LightItem;
                    const auto item = LightItem(c.id);
                    const auto lights = app.LightPreview();
                    const auto* light = lights.empty() ? nullptr : &lights[app.lighting.Index(lights)];
                    if (light && IsLightSlider(item))
                    {
                        const auto value = LightValue(*light,item);
                        const auto compact = item >= X && item <= AimZ;
                        const auto label = LightLabels[c.id];
                        const auto name = compact ? (item >= Red && item <= Blue ? label.substr(0,1) : label.substr(label.size()-1)) : label;
                        const auto color = compact ? Axes[(c.id-unsigned(X))%3] : ink;
                        Box(x,y,a,b,over ? Hover : Rail,2);
                        Label(x+6,y+5,a-12,name,color,12,true);
                        Label(x+6,y+5,a-12,item == Circuit ? std::format("{}",light->circuit) :
                              std::format("{:.{}f}",value,item == Radius ? 3 : 2),c.enabled ? Paper : Dim,12,true,TextAlignment::End);
                        break;
                    }
                    std::string label;
                    bool active{};
                    if (item >= Switch)
                    {
                        const auto circuit = unsigned(item) - unsigned(Switch);
                        unsigned count{}, on{};
                        for (const auto& member : lights)
                            if (member.circuit == circuit) { ++count; on += member.enabled; }
                        active = on != 0;
                        label = std::format("Circuit {}   {}", circuit, !on ? "Off" : on == count ? "On" : "Mix");
                    }
                    else if (item == SurfaceOptions)
                    {
                        const auto& q = app.previewRendering.surface;
                        const bool patches = q.model == Scene::SurfaceModel::Patches;
                        const auto summary = app.lighting.surfaceOpen
                            ? std::string(patches ? "Surface patches" : "Surface atlas")
                            : patches ? std::format("Patches   /   {}   /   {} rays   /   {}",
                                                    Scene::SurfaceFilters[unsigned(q.filter)], q.rays,
                                                    q.settle ? "settle" : "live")
                                      : std::format("Atlas   /   {} batches   /   {} slices", q.batches, q.slices);
                        Box(x,y,a,b,over ? Hover : Rail,2);
                        const auto d = app.lighting.surfaceOpen ? -2.f : 2.f;
                        Stroke(x+9,cy-d,x+13,cy+d,ink);
                        Stroke(x+13,cy+d,x+17,cy-d,ink);
                        Label(x+24,y+6,a-29,summary,accent,12,true);
                        break;
                    }
                    else if (item >= PatchOriginal && item < ApplyRendering)
                    {
                        auto q = app.previewRendering.surface;
                        SurfaceChoices[unsigned(item)-unsigned(PatchOriginal)].apply(q);
                        active = q == app.previewRendering.surface;
                        label = LightLabels[c.id];
                    }
                    else if (item == Door)
                    {
                        const auto* door = SingleDoor(app.Document().Document());
                        active = door && door->local(1,3) >= DoorLift(*door)*.5f;
                        label = active ? "Close door" : "Open door";
                    }
                    else
                    {
                        label = LightLabels[c.id];
                        const bool lit = app.previewLighting == PreviewLighting::Surface;
                        active = (item == Surface && lit) ||
                                 (item >= Cache && item <= SplitRC && lit &&
                                  unsigned(item) - unsigned(Cache) + 1 == unsigned(app.previewRendering.indirect)) ||
                                 (item >= NoAA && item <= SSAA &&
                                  unsigned(item) - unsigned(NoAA) == unsigned(app.previewRendering.aa)) ||
                                 (item == Coverage && !app.previewRendering.fixedResolution) ||
                                 (item == Resolution && app.previewRendering.fixedResolution) ||
                                 (item >= SmallMap && item <= LargeMap &&
                                  (512u << (unsigned(item) - unsigned(SmallMap))) == app.previewRendering.shadowSize) ||
                                 (item == Direct && app.previewLighting == PreviewLighting::Direct) ||
                                 (light && ((item == Enabled && light->enabled) || (item == Spot && light->spot) ||
                                            (item == Shadow && light->shadow)));
                    }
                    Box(x,y,a,b,active ? Selected : (over ? Hover : Rail),2);
                    caption(label,active ? accent : ink,12);
                    break;
                }
                case Action::Author:
                {
                    constexpr std::string_view names[]{"Object","Material","Graph","Mesh"};
                    const auto active = !app.post.open && !app.lighting.open && UInt64(app.studio.page) == c.id;
                    Box(x,y,a,b,active ? Selected : (over ? Hover : Rail),2);
                    caption(names[c.id],active ? accent : ink,a < 57 ? 11 : 12);
                    break;
                }
                case Action::UndoAsset: case Action::RedoAsset: case Action::SaveAssets: case Action::BakeAssets:
                {
                    const auto save = c.action == Action::SaveAssets;
                    Box(x,y,a,b,save && c.enabled ? Gold : (over ? Hover : Rail),2);
                    caption(save ? "Save" : c.action == Action::UndoAsset ? "Undo" :
                            c.action == Action::RedoAsset ? "Redo" : "Bake",save && c.enabled ? Base : ink,12);
                    break;
                }
                case Action::AdjustAsset:
                {
                    const auto& row = app.studio.rows.at(c.id/3);
                    const int dir = int(c.id%3) - 1;
                    Box(x,y,a,b,over ? Hover : row.changed && row.field == AssetField::Proxy ? Selected : Rail,2);
                    if (row.field == AssetField::Proxy) caption(row.changed ? "Remove" : "Fit",row.changed ? Gold : ink,12);
                    else if (row.field == AssetField::Part || row.field == AssetField::AddPart) caption(row.value,ink,12);
                    else if (row.field == AssetField::Probe) caption(dir < 0 ? "Ray" : "Sweep",ink,12);
                    else if (row.field == AssetField::NewNode)
                    {
                        const auto name = row.key == "input" ? (dir < 0 ? "Scalar" : "RGB") :
                                          row.key == "blend" ? (dir < 0 ? "Mix" : "Scale") : (dir < 0 ? "Invert" : "Add");
                        caption(name,ink,12);
                    }
                    else if (!dir)
                    {
                        if (row.field == AssetField::Node || row.field == AssetField::Link)
                        {
                            line(-3,-3,3,3,ink);
                            line(-3,3,3,-3,ink);
                        }
                        else Box(cx-3,cy-3,6,6,c.enabled ? Gold : Dim,3,c.enabled ? 0 : 1);
                    }
                    else
                    {
                        line(-4,0,4,0,ink);
                        if (dir > 0) line(0,-4,0,4,ink);
                    }
                    break;
                }
                case Action::CaptureGraph:
                    Box(x,y,a,b,app.capture.passes.Size() ? Selected : (over ? Hover : Rail),2);
                    caption(app.capture.requested ? "Cancel capture" : app.capture.passes.Size() ?
                            "Return to live" : "Capture frame", ink, 12);
                    break;
                case Action::PassStep: caption(c.id ? "→" : "←", ink, 16); break;
                case Action::Overlay: case Action::Freeze:
                {
                    if (app.previewLit)
                    {
                        constexpr std::string_view views[]{"Lit", "Normals", "Materials", "Distance", "LOD"};
                        constexpr std::string_view lighting[]{"Lit", "GI", "Indirect", "Patches", "Direct"};
                        const std::string_view streaming[]{lighting[unsigned(app.previewLighting)], "LOD", "Blend", "Error", "Normals"};
                        const auto chosen = c.id == UInt64(app.previewView);
                        if (chosen) Box(x,y,a,b,Selected,2);
                        const auto label = c.id == UInt64(PreviewView::SunVisibility) ? "Sun visibility" :
                                           c.id == UInt64(PreviewView::SunCascades) ? "Cascades" :
                                           app.Streaming() ? streaming[c.id] : views[c.id];
                        caption(label, chosen ? accent : ink, 12);
                        break;
                    }
                    constexpr std::string_view names[]{"Scene", "LOD", "Overdraw", "Motion", "Bounds", "Freeze"};
                    const auto chosen = c.id == 5 ? app.frozen && app.InspectMesh() : c.id == UInt64(app.overlay);
                    if (chosen) Box(x,y,a,b,Selected,2);
                    caption(c.id == 5 && chosen ? "Unfreeze" : names[c.id], chosen ? accent : ink, 12);
                    break;
                }
#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
                case Action::WorldTool:
                {
                    using enum WorldTools::Button;
                    const auto item = WorldTools::Button(c.id);
                    const auto& plan = app.land.plan;
                    const bool chosen = item == plan.page || (item == Before && plan.before) ||
                                        (item == Insert && plan.inserting) || (item == Draw && plan.drawing);
                    if (c.enabled && chosen) Box(x,y,a,b,Selected,2);
                    if (item == Property) caption(WorldTools::Read(app).parameter, Paper, 12);
                    else if (item == Kind && plan.page == WorldTools::Button::Rules) caption("Preset", ink, 12);
                    else caption(item == Before && plan.before ? "After" : WorldTools::Tools[c.id].label,
                                 chosen || (item == Apply && c.enabled) ? accent : ink, a < 58 ? 11 : 12);
                    break;
                }
                case Action::Brush:
                {
                    constexpr std::string_view brushes[]{"Raise", "Lower", "Grow", "Clear", "Biome", "Plant", "Move", "Erase"};
                    if (c.enabled && app.land.brush == c.id) Box(x,y,a,b,Selected,2);
                    caption(brushes[c.id], app.land.brush == c.id ? accent : ink, 12);
                    break;
                }
                case Action::TerrainMode:
                    if (app.PaintInScene()) Box(x,y,a,b,Selected,2);
                    caption(app.landscapeSupported ? (a < 82 ? "Scene" : "Scene brush") : "Read only",
                            app.PaintInScene() ? accent : ink, 12);
                    break;
                case Action::MapOrigin: caption("Origin", ink, 12); break;
                case Action::MapCamera: caption("Eye", ink, 12); break;
                case Action::Angle: case Action::Strength: case Action::Radius: case Action::Wind: caption(c.id ? "+" : "−", ink, 16); break;
                case Action::Surface: Map(x,y,a,over); break;
                case Action::Timeline:
                {
                    Box(x,y,a,b,Base,2);
                    const auto pixels = float((a - 6) / app.TrackLength());
                    Box(x+3,cy,a-6,1,Line);
                    for (const auto& key : app.SurfacePreview().camera)
                        Box(x+1+key.tick*pixels,cy-4,5,9,Paper,1);
                    Box(x+2+float(std::min(app.TrackLength(), app.land.tick))*pixels,y,2,b,Gold);
                    break;
                }
                case Action::AddKey: caption(c.id ? "Replace" : "Set key", accent, 12); break;
                case Action::RemoveKey: caption("Delete", ink, 12); break;
                case Action::Route: caption(app.land.running ? "Pause" : "Preview", ink, 12); break;
#endif
                case Action::Tab:
                {
                    const auto panel = Editor::Panel(c.id);
                    const auto active = app.Area(panel).w > 0;
                    if (active)
                    {
                        Box(x, y, a, b, Pane);
                        Box(x, y, a, 2, Gold);
                    }
                    auto name = app.desktop.Title(panel);
                    if (a < 78 && panel == Panel::Tree) name = "Tree";
                    if (a < 78 && panel == Panel::Inspector) name = "Inspect";
                    const auto size = a < 78 ? 11.f : 13.f;
                    // In narrow document stacks prefer the file stem over the
                    // common view name. Stop on a UTF-8 boundary if it still overflows.
                    const auto fit = std::size_t(std::max(0.f,(a-9)/(size*.65f)));
                    if (name.size() > fit && app.desktop.Identity(panel))
                    {
                        const auto split = name.rfind(" / ");
                        if (split != name.npos) name.remove_prefix(split+3);
                        if (name.size() > fit && name.ends_with(".json")) name.remove_suffix(5);
                    }
                    if (name.size() > fit && app.desktop.Identity(panel))
                    {
                        auto length = fit > 2 ? fit-2 : fit;
                        while (length && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80) --length;
                        caption(std::string(name.substr(0,length)) + (fit > 2 ? ".." : ""),active ? White : ink,size);
                    }
                    else caption(name,active ? White : ink,size);
                    break;
                }
                case Action::Float:
                    Box(ox-7,oy-3,10,10,ink,1,weight);
                    Box(ox-4,oy-8,12,12,over ? Hover : Rail);
                    line(-1,1,7,-7,ink); line(0,-7,7,-7,ink); line(7,-7,7,0,ink);
                    break;
                case Action::DockBack:
                    line(-7,-7,-7,7,ink); line(-4,0,7,0,ink); line(-4,0,1,-5,ink); line(-4,0,1,5,ink);
                    break;
                case Action::Maximize:
                    if (app.desktop.windows[app.host].maximized < 0) Box(ox-6,oy-6,12,12,ink,1,weight);
                    else
                    {
                        line(-3,-4,-3,-7,ink); line(-3,-7,7,-7,ink);
                        line(7,-7,7,3,ink); line(7,3,4,3,ink);
                        Box(ox-7,oy-3,10,10,ink,1,weight);
                    }
                    break;
                case Action::Hide: case Action::ClearMesh: case Action::ClearFind:
                    line(-5,-5,5,5,ink); line(5,-5,-5,5,ink); break;
                case Action::Fold:
                    if (app.Scene().folded.Contains(c.id))
                    {
                        line(-2,-4,2,0,ink);
                        line(2,0,-2,4,ink);
                    }
                    else
                    {
                        line(-4,-2,0,2,ink);
                        line(0,2,4,-2,ink);
                    }
                    break;
                case Action::Find:
                {
                    const auto tree = c.id == UInt64(Panel::Tree);
                    const auto active = app.Searching() == Panel(c.id);
                    const auto& query = tree ? app.Scene().treeFilter : app.Scene().assetFilter;
                    if (a > 30)
                    {
                        Box(x,y,a,b,Base,3);
                        Box(x,y,a,b,active ? Gold : over ? Dim : Line,3,1);
                        const auto hint = tree ? "Find object or ID" : "Find mesh or ID";
                        Label(x+30,cy-9,a-60,active ? query + "|" : query.empty() ? hint : query,
                              active || !query.empty() ? Paper : Dim,12);
                    }
                    Box(x+8,cy-7,10,10,ink,5,1.5f);
                    Stroke(x+16,cy+1,x+21,cy+6,ink,1.5f);
                    break;
                }
                case Action::DividerDrag: if (over) Box(x, y, a, b, Gold); break;
                case Action::WindowMenu: caption("Window", ink); break;
                case Action::EditMenu: caption("Edit", ink); break;
                case Action::Palette:
                    Box(x+8,cy-7,10,10,ink,5,1.5f);
                    Stroke(x+16,cy+1,x+21,cy+6,ink,1.5f);
                    Label(x+29,cy-10,81,"Commands",ink,13,true);
                    Label(x+a-25,cy-9,20,"F1",Dim,12);
                    break;
                case Action::Create:
                    Stroke(x+10,cy,x+22,cy,Gold); Stroke(x+16,cy-6,x+16,cy+6,Gold);
                    Label(x + 31, cy - 10, a - 31, "New", ink, 13, true);
                    break;
                case Action::Delete:
                    line(-7,-5,7,-5,ink); line(-2,-8,2,-8,ink); line(-5,-3,-4,6,ink);
                    line(-4,6,4,6,ink); line(5,-3,4,6,ink); line(0,-2,0,3,ink);
                    break;
                case Action::Duplicate:
                    Box(cx - 6, cy - 6, 9, 9, ink, 1, 1.4f);
                    Box(cx - 2, cy - 2, 9, 9, Pane, 1);
                    Box(cx - 2, cy - 2, 9, 9, ink, 1, 1.4f);
                    break;
                case Action::Mode:
                {
                    const bool active = c.id == UInt64(app.tool);
                    if (active) Box(x, y, a, b, Selected, 3);
                    const auto color = active ? accent : ink;
                    if (c.id == 0)
                    {
                        for (const auto s : {-1.f,1.f})
                        {
                            line(0,0,s*8,0,color); line(0,0,0,s*8,color);
                            for (const auto t : {-3.f,3.f})
                            {
                                line(0,s*8,t,s*5,color); line(s*8,0,s*5,t,color);
                            }
                        }
                    }
                    else if (c.id == 1)
                    {
                        arc(7, -15, 235, color);
                        line(-4,-6,-5,-1,color); line(-4,-6,1,-6,color);
                        Box(ox-2,oy-2,4,4,color,2);
                    }
                    else
                    {
                        line(-7,-7,7,-7,color); line(7,-7,7,7,color);
                        line(-7,-7,-7,7,color); line(-7,7,7,7,color);
                        Box(ox-7,oy+1,6,6,color);
                        line(-1,1,4,-4,color); line(0,-4,4,-4,color); line(4,-4,4,0,color);
                    }
                    break;
                }
                case Action::TileBrush:
                    if (app.tileBrush) Box(x,y,a,b,Selected,2);
                    caption(app.tileBrush && app.erasing ? "Erase" : "Tiles", app.tileBrush ? accent : ink, 12);
                    break;
                case Action::Snap:
                {
                    const auto color = app.snap ? Gold : ink;
                    arc(7,0,180,color);
                    arc(3,0,180,color);
                    for (int s : {-1,1})
                    {
                        line(s*7,0,s*7,-7,color); line(s*3,0,s*3,-7,color);
                        line(s*7,-7,s*3,-7,color); line(s*7,-3,s*3,-3,color);
                    }
                    break;
                }
                case Action::Frame:
                    for (int i : {-1,1}) for (int j : {-1,1})
                    {
                        line(i*7,j*7,i*3,j*7,ink); line(i*7,j*7,i*7,j*3,ink);
                    }
                    Box(cx-2,cy-2,4,4,ink,2);
                    break;
                case Action::Save:
                    Box(cx - 7, cy - 7, 14, 14, ink, 1, 1.5f);
                    Box(cx - 4, cy + 1, 8, 6, ink, 1, 1);
                    Box(cx - 3, cy - 6, 6, 4, ink);
                    if (c.action == Action::SaveAssets ? app.Scene().recipes.Dirty() :
                        c.extension ? app.extensions.Dirty() : app.Document().Dirty())
                        Box(cx+5,cy-9,6,6,Gold,3);
                    break;
                case Action::Undo:
                case Action::Redo:
                {
                    const auto sign = icon == Action::Undo ? 1.f : -1.f;
                    Stroke(cx - sign * 8, cy - 3, cx + sign * 4, cy - 3, ink, 2);
                    Stroke(cx + sign * 4, cy - 3, cx + sign * 7, cy, ink, 2);
                    Stroke(cx + sign * 7, cy, cx + sign * 7, cy + 6, ink, 2);
                    Stroke(cx - sign * 8, cy - 3, cx - sign * 3, cy - 8, ink, 2);
                    Stroke(cx - sign * 8, cy - 3, cx - sign * 3, cy + 2, ink, 2);
                    break;
                }
                case Action::Play:
                {
                    Box(x, y, a, b, app.Playing() ? Ink(0xff9c8b) : (over ? Ink(0xffca8a) : Gold), 3);
                    if (app.Playing()) Box(x + 18, cy - 5, 11, 11, Base, 1);
                    else Triangle(x + 19, cy, Base);
                    Label(x + 38, cy - 10, 48, app.Playing() ? "Stop" : "Play", Base, 14, true);
                    break;
                }
                case Action::KeepPose:
                    Box(x, y, a, b, over ? Hover : Rail, 3);
                    caption("Keep pose", c.enabled ? Gold : Dim, 12);
                    break;
                case Action::Step:
                    Triangle(cx - 7, cy, ink);
                    Box(cx + 6, cy - 6, 2, 12, ink);
                    break;
                case Action::Pause:
                    if (app.paused) Triangle(cx - 4, cy, Gold);
                    else for (int i : {-5, 2}) Box(cx + i, cy - 6, 3, 12, ink, 1);
                    break;
                case Action::Preview:
                    if (c.id == 5) { caption("Edit mesh", ink, 12); break; }
                    Box(x, y, a, b, app.previewLit ? Selected : (over ? Hover : Rail), 3);
                    caption(app.previewLit ? "Lit" : "Preview", app.previewLit ? accent : ink, 12);
                    break;
                case Action::Grid:
                    if (app.grid) Box(x, y, a, b, Selected, 5);
                    for (int i : {-6, 0, 6})
                    {
                        Box(cx + i, cy - 6, 1, 13, app.grid ? Gold : ink);
                        Box(cx - 6, cy + i, 13, 1, app.grid ? Gold : ink);
                    }
                    break;
                case Action::Reload:
                    arc(7, 195, 335, ink); arc(7, 15, 155, ink);
                    for (int s : {-1,1})
                    {
                        line(s*6.5f,-s*3.f,s*6.5f,-s*8.f,ink);
                        line(s*6.5f,-s*3.f,s*1.5f,-s*3.f,ink);
                    }
                    break;
                case Action::Reset:
                    line(-8,-3,2,-3,ink); line(-8,-3,-3,-8,ink); line(-8,-3,-3,2,ink);
                    line(2,-3,6,1,ink); line(6,1,6,3,ink);
                    line(6,3,3,6,ink); line(3,6,-5,6,ink);
                    break;
                case Action::Matrix:
                    Box(x, y, a, b, over ? Hover : Rail, 4);
                    caption(app.Properties().matrix ? "TRS" : "Matrix", ink);
                    break;

                case Action::Select:
                {
                    const auto tree = app.Area(Panel::Tree);
                    const auto index = app.scroll + UIntSize(std::round((y - tree.y - 41) / 28));
                    const auto& row = app.Scene().rows[app.Scene().visibleRows[index]];
                    const bool selected = app.Selected(c.id);
                    if (selected) Box(x, y, a, b, Selected, 2);
                    if (app.dragRow == c.id) Box(x, y, a, b, Gold, 2, 1.5f);
                    if (app.Document().Selected() == c.id) Box(x, y, 2, b, Gold);
                    const auto color = selected ? Gold : Dim;
                    const auto depth = app.Scene().treeFilter.empty() ? row.depth : 0;
                    const float offset = x + 25 + 15.f * std::min<UIntSize>(depth, 6);
                    if (depth && !row.branch)
                    {
                        Stroke(offset - 15, cy - 14, offset - 15, cy, Line, 1);
                        Stroke(offset - 15, cy, offset - 9, cy, Line, 1);
                    }
                    if (app.Document().Find(c.id)->mesh.value) Cube(offset, cy, color, 6);
                    else
                    {
                        Box(offset - 6, cy - 5, 6, 6, color, 1, 1);
                        Box(offset, cy + 1, 6, 6, color, 1, 1);
                    }
                    Label(offset + 14, cy - 9, x + a - offset - 18, row.name, selected ? White : Paper, 13, selected);
                    break;
                }
                case Action::ProjectJob:
                {
                    const auto choice = JobAction(c.id);
                    const auto& jobs = app.jobs;
                    if (choice == JobAction::Open)
                    {
                        if (over) Box(x, y, a, b, Hover, 2);
                        const auto text = jobs.Running() ? std::format("{} · {}", jobs.project, JobTitle(jobs.action)) :
                            c.enabled ? "Project tools" : "No linked project";
                        Label(x + 6, cy - 9, a - 26, text, jobs.Running() ? Gold : ink, 12, true);
                        Stroke(x+a-13,cy-4,x+a-9,cy,ink);
                        Stroke(x+a-9,cy,x+a-13,cy+4,ink);
                    }
                    else
                    {
                        const bool stop = choice == JobAction::Stop;
                        Box(x, y, a, b, over ? Hover : stop ? Selected : Rail, 2);
                        caption(JobTitle(choice), stop ? accent : ink, 12);
                    }
                    break;
                }
                case Action::Project:
                {
                    const auto& project = app.sources[c.id];
                    const auto current = app.active == c.id;
                    if (current) Box(x, y, 2, b, Gold);
                    Label(x + 12, cy - 9, a - 57, project.name, current ? White : Muted, 13, current);
                    Label(x + a - 44, cy - 9, 33, project.pipeline == Pipeline::TwoD ? "2D" : "3D",
                          current ? Gold : Dim, 12, true, TextAlignment::End);
                    break;
                }
                case Action::ReloadAssets: case Action::Reimport:
                    Box(x, y, a, b, over ? Hover : Rail, 2);
                    caption(c.action == Action::ReloadAssets ? "Restore" : "Import", ink, 12);
                    break;
                case Action::AssetUse:
                    caption(std::format("{}×", app.Scene().meshUses.Get(c.id)), over ? Gold : Muted, 12);
                    break;
                case Action::Asset:
                {
                    if (app.asset == c.id) Box(x, y, a, b, Selected, 2);
                    const bool large = b > 50;
                    const float side = large ? 54 : 28;
                    Thumbnail(x + 7, cy - side / 2, c.id, side);
                    const auto mesh = *app.Scene().pack.Mesh({c.id});
                    const float left = side + 19, inset = large ? 24 : 16;
                    const float width = a - left - (a >= 180 && app.Scene().meshUses.Contains(c.id) ? 48 : 6);
                    Label(x + left, cy - inset, width, app.Scene().MeshName(c.id), White, 13, true);
                    Label(x + left, cy - inset + 17, width, std::format("{} triangles", mesh.indexCount/3), Dim, 11);
                    if (large)
                    {
                        const auto t = *app.Scene().pack.Texture(mesh.texture);
                        Label(x + left, cy + 10, width, std::format("{} × {} px", t.width, t.height), Dim, 11);
                    }
                    break;
                }
                case Action::Rename:
                {
                    if (app.Naming()) Box(x,y,a,b,Selected,2,1.5f);
                    Cube(x+10,cy,Gold,7);
                    Label(x+28, cy-11, a-34, app.Naming() ? std::string(app.Typed()) + "|" :
                          std::string(Name(app.Document().Selected())), White, 16, true);
                    break;
                }
                case Action::SourceObject:
                    Box(x-14,y-7,a+28,1,Line);
                    Label(x,cy-10,a-6,!app.Scene().prefabProject.empty() ?
                          std::format("{}   /   {}", app.Scene().prefabProject, app.Scene().prefabSource) : app.Scene().prefabSource ?
                          std::format("Linked to   {}", Name(app.Scene().prefabSource)) : "Missing prefab source",
                          c.enabled ? Gold : Dim,13,true);
                    break;
                case Action::RefreshLink: case Action::RevertLink: case Action::Unlink:
                    Box(x,y,a,b,over ? Hover : Rail,2);
                    caption(c.action == Action::RefreshLink ? "Refresh" : c.action == Action::RevertLink ?
                            "Revert" : "Unlink", ink, 12);
                    break;
                case Action::Parent:
                {
                    const auto parent = app.Document().Find(app.Document().Selected())->parent;
                    Label(x, cy-9, a-4, parent ? std::format("Parent    /    {}", Name(parent)) : "Scene root", Dim, 12);
                    break;
                }
                case Action::Assign:
                {
                    const auto mesh = app.Document().Find(app.Document().Selected())->mesh.value;
                    Thumbnail(x,cy-13,mesh);
                    Label(x+37,cy-10,a-43,mesh ? app.Scene().MeshName(mesh) : "Choose mesh", Paper, 13);
                    break;
                }
                case Action::Tint: case Action::Saturation: case Action::Hue: case Action::Opacity:
                    TintControl(c.action, x, y, a, b, ink);
                    break;
                case Action::Field:
                {
                    const auto focus = int(c.id) == app.ActiveField();
                    Box(x, y, a, b, Base, 2);
                    Box(x, y, a, b, focus ? accent : over ? Dim : Line, 2, 1);
                    const auto material = c.id >= 12;
                    const auto label = material ? std::string_view("RGBA").substr(c.id - 12, 1)
                                                : TransformProperties(app.Properties().matrix)[c.id].label.View();
                    Label(x + (material ? 5 : 8), cy - 9, 14, label, c.id == 15 ? Paper : Axes[c.id % 3], 12, true);
                    const auto value = material ? app.Document().Find(app.Document().Selected())->tint.channels[c.id - 12]
                                                : app.Properties().values[c.id];
                    auto number = material ? std::format("{:.2f}", value) : std::format("{:.3f}", value);
                    if (number == "-0.000") number = "0.000";
                    if (number.size() > 7) number = std::format("{:.3g}", value);
                    if (focus && !app.Typed().empty()) number = app.Typed();
                    const auto inset = material ? 16.f : 22.f;
                    if (focus) Box(x + inset, y + 6, a - inset - 4, b - 12, Selected, 2);
                    Label(x + inset, cy - 9, a - inset - 5, number, c.enabled ? White : Muted, 12, false, TextAlignment::End);
                    break;
                }
                case Action::SaveFirst: Box(x, y, a, b, Gold, 5); caption("Save", Base); break;
                case Action::OpenCopy: Box(x, y, a, b, Gold, 5); caption("Open copy", Base); break;
                case Action::ForgetDraft: caption("Discard", Ink(0xff9989)); break;
                case Action::Cancel: caption(app.Recovering() ? "Later" : "Cancel", White); break;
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


            void FooterInfo()
            {
                const auto hover = app.Hit(app.mouse);
                std::string_view tip = app.camera.orthographic ? "Pan   Right drag      Zoom   Wheel      Focus   F" :
                    app.previewAvailable ? (app.previewLit ?
                        "Fly   Right + WASD     Orbit   Shift + Right     Focus   F     Edit mesh   F8" :
                        "Fly   Right + WASD     Orbit   Shift + Right     Focus   F     Lit preview   F8") :
                    "Fly   Right + WASD     Orbit   Shift + Right     Pan   Middle     Zoom   Wheel     Focus   F";
                switch (hover.action)
                {
                case Action::Palette: tip = "Search commands and shortcuts    F1    or    Ctrl Shift P"; break;
                case Action::LightControl:
                    tip = IsLightSlider(LightItem(hover.id)) ? "Drag to preview    Release to apply    Esc to cancel" :
                        "Switch lights individually or as a circuit    Ctrl Z to undo scene changes";
                    break;
                case Action::PostControl:
                    tip = PostItem(hover.id) >= PostItem::Exposure ?
                        "Drag to preview    Release to apply    Esc to cancel    Right-click to reset" : PostButtons[hover.id].hint;
                    break;
                case Action::WorldTool: tip = WorldTools::Tools[hover.id].tip; break;
                case Action::Surface: tip = "Paint   Drag     Pan   Middle drag     Zoom   Wheel     Focus scene   Ctrl + Click"; break;
                case Action::TerrainMode: tip = "Paint terrain directly in the scene   B"; break;
                case Action::MapOrigin: tip = "Return to the 64 m map at the world origin"; break;
                case Action::MapCamera: tip = "Center the map on the camera"; break;
                case Action::Angle: tip = "Change the vertical field of view and set a key to store it"; break;
                case Action::Undo: tip = "Undo   Ctrl Z"; break;
                case Action::Redo: tip = "Redo   Ctrl Y"; break;
                case Action::Save: tip = hover.extension ? "Save document   Ctrl S" : "Save to the source scene   Ctrl S"; break;
                case Action::Reload: tip = "Reload scene from disk"; break;
                case Action::ProjectJob:
                    switch (JobAction(hover.id))
                    {
                    case JobAction::Validate: tip = "Validate the manifest and check build prerequisites"; break;
                    case JobAction::Cook: tip = "Run project generators on disk. Ctrl R reloads the cooked pack"; break;
                    case JobAction::Build: tip = "Compile the saved project in the background"; break;
                    case JobAction::Launch: tip = "Build and run the saved game in a separate process"; break;
                    case JobAction::Package: tip = "Publish the saved game using the project's Publish plan"; break;
                    case JobAction::Stop: tip = "Stop the command and its child processes"; break;
                    case JobAction::Output: tip = "Review the most recent task. Full logs are in build/editor/logs"; break;
                    default: tip = "Project tools   ·   Ctrl 4 opens Projects"; break;
                    }
                    break;
                case Action::Duplicate: tip = "Duplicate selected subtree   Ctrl D"; break;
                case Action::SourceObject: tip = "Select the original prefab root"; break;
                case Action::RefreshLink: tip = "Inherit source properties and keep edited properties"; break;
                case Action::RevertLink: tip = "Reset overrides and keep root placement"; break;
                case Action::Unlink: tip = "Keep the current objects as an independent copy"; break;
                case Action::Delete: tip = "Delete selected subtree   Delete"; break;
                case Action::Create: tip = "Create a root object   Ctrl N"; break;
                case Action::Fold: tip = "Show or hide children"; break;
                case Action::Find: tip = "Filter this list by name or ID   Ctrl F"; break;
                case Action::ClearFind: tip = "Clear the filter"; break;
                case Action::Asset: tip = "Double-click to inspect     Drag into Scene to place or onto a row to assign"; break;
                case Action::AssetUse: tip = "Frame the next scene object using this mesh"; break;
                case Action::Reimport: tip = "Preview project asset sources in memory   Ctrl Shift R"; break;
                case Action::ReloadAssets: tip = "Restore the last cooked pack   Ctrl R"; break;
                case Action::TileBrush: tip = "Paint tiles   B      Drag to paint      Shift drag to erase"; break;
                case Action::Assign: tip = "Assign the mesh selected in Assets"; break;
                case Action::SaveAssets: tip = "Save the asset recipes beside this scene"; break;
                case Action::BakeAssets: tip = "Write a new pack and configured colliders beside this scene"; break;
                case Action::UndoAsset: tip = "Undo the last asset edit"; break;
                case Action::RedoAsset: tip = "Restore the last undone asset edit"; break;
                case Action::AdjustAsset:
                    if (hover.id % 3 == 1) tip = "Reset override or remove graph node";
                    break;
                case Action::Tint: tip = "Open or close the color picker"; break;
                case Action::Saturation: tip = "Saturation and value      Esc   Cancel"; break;
                case Action::Hue: tip = "Hue      Esc   Cancel"; break;
                case Action::Opacity: tip = "Opacity      Esc   Cancel"; break;
                case Action::ClearMesh: tip = "Remove the mesh from this object"; break;
                case Action::Rename: tip = "Rename   F2"; break;
                case Action::Parent: if (hover.enabled) tip = "Detach from parent and keep world pose"; break;
                case Action::Select: tip = "Double-click to frame     Ctrl click to extend selection     Drag to reparent"; break;
                case Action::Tab: tip = "Double-click to maximize or restore     Drag to rearrange     Ctrl drag to float"; break;
                case Action::Hide: tip = "Close tab      Reopen from Window"; break;
                case Action::Float: tip = "Open in a separate window"; break;
                case Action::Maximize: tip = "Maximize or restore this group   Ctrl Space"; break;
                case Action::Snap: tip = "Snap   X      0.25 m      15°      10%"; break;
                case Action::Mode: tip = hover.id == 0 ? "Move   W" : hover.id == 1 ? "Rotate   E" : "Scale   R"; break;
                case Action::Reset: tip = "Reset the local transform"; break;
                case Action::Grid: tip = "Toggle work grid   G"; break;
                case Action::Frame: tip = "Focus on selection   F"; break;
                case Action::Preview: tip = "Switch between the lit scene and the cooked editing mesh   F8"; break;
                case Action::CaptureGraph: tip = "Capture the next viewport graph or return to live measurements"; break;
                case Action::PassStep: tip = "Step through the captured GPU passes"; break;
                case Action::Play: tip = "Start or stop play   F5"; break;
                default: break;
                }
                if (app.tileBrush && app.viewport.Contains(app.mouse) && !app.Playing())
                    tip = "Tiles   Drag to paint      Shift drag to erase      Esc   Cancel      B   Close";
                if (hover.action == Action::Field || app.ActiveField() >= 0)
                    tip = "Drag to adjust      Type a value      Enter   Apply      Esc   Cancel";
                if (app.PaintInScene() && app.viewport.Contains(app.mouse))
                    tip = app.land.brush >= 5 ? "Planting area   X and Z in [-512, 512) m      Eight per 16 m cell      Esc   Cancel" :
                        "Paint   Drag      Cancel stroke   Esc      Leave brush   B";
                if (app.Naming()) tip = "Type a name      Enter   Apply      Esc   Cancel";
                if (app.Searching() != Panel::Count) tip = "Enter   Select first match      Esc   Clear filter";
                if (app.flying) tip = "Fly   WASD      Rise / fall   E Q      Speed   Wheel      Release right mouse to stop";
                if (app.Playing()) tip = "Arrows   Move      W S   Depth      Space   Pause      F6   Step      Esc   Stop";
                if (app.Playing() && hover.action == Action::KeepPose)
                    tip = app.paused ? "Stop and apply only this local transform. Ctrl Z undoes it." :
                        "Pause to keep this object's pose";
                const auto progress = app.jobs.Running() && !app.Showing(Panel::Projects) ?
                    std::format("{}   ·   {}   ·   Ctrl 4 for output", app.jobs.project, JobTitle(app.jobs.action)) : "";
                const bool details = hover.action == Action::ProjectJob && hover.enabled;
                const auto info = details ? tip : !app.message.empty() ? std::string_view(app.message) :
                                  progress.empty() ? tip : std::string_view(progress);
                std::string help;
                if (hover.popup)
                    if (const auto* command = app.commands.Binding(hover.action, hover.id))
                        help = hover.enabled ? command->description : app.commands.Reason(app, *command);
                Label(15, h - 21, w - 260, help.empty() ? info : std::string_view(help),
                      (help.empty() ? info == tip : hover.enabled) ? Muted : Gold, 12);
                const auto count = app.selection.Size();
                auto text = count > 1 ? std::format("{} selected", count) :
                    (app.Document().Dirty() ? "Unsaved changes" : app.sources[app.active].files.scene.filename().string());
                if (app.extensions.Dirty()) text = "Unsaved document";
                if (app.commands.paired)
                {
                    text = app.commands.writable ? "Live commands" : "Read-only link";
                    text += app.Unsaved() ? "    /    Unsaved" : "    /    Ctrl Shift F12";
                }
                Label(w - 234, h - 21, 220, text, app.Unsaved() ? Gold : Dim, 12, false, TextAlignment::End);
            }

            void Commands()
            {
                Layer();
                const auto& palette = app.palette;
                const auto sheet = palette.Bounds(app);
                const auto [x,y,a,b] = sheet.box;
                const auto& results = palette.Matches();
                const bool wide = a >= 460;
                const auto over = [&](Editor::Rect r) { return r.Contains(float(app.mouse.X()), float(app.mouse.Y())); };
                Box(0,0,w,h,Ink(0x080c0a,.46f));
                Box(x-2,y-1,a+4,b+5,Ink(0x080b09,.68f),5);
                Box(x,y,a,b,Pane,4);
                Box(x,y,a,b,Line,4,1);
                Box(x+1,y+1,a-2,44,Base,3);
                Box(x+16,y+16,12,12,Gold,6,1.7f);
                Stroke(x+26,y+26,x+32,y+32,Gold,1.7f);
                auto query = palette.Query();
                const auto field = a - (query.empty() ? 94 : 144);
                if (query.empty())
                {
                    Label(x+44,y+12,field,wide ? "Find a command or shortcut" : "Find a command",Muted,15);
                }
                else
                {
                    if (palette.Replacing()) Box(x+40,y+9,field,28,Selected,2);
                    // Keep the end of long queries visible at the insertion point.
                    const auto limit = UIntSize(field / 9);
                    const bool cut = query.size() > limit;
                    if (cut)
                    {
                        query.remove_prefix(query.size() - limit);
                        while (!query.empty() && (query.front() & 0xc0) == 0x80) query.remove_prefix(1);
                    }
                    Label(x+44,y+12,field,(cut ? "..." : "") + std::string(query) + "|",White,15);
                    const auto clear = sheet.Clear();
                    if (over(clear)) Box(clear.x,clear.y,clear.w,clear.h,Hover,2);
                    Label(clear.x,clear.y+6,clear.w,"Clear",Muted,12,false,TextAlignment::Center);
                }
                const auto close = sheet.Close();
                if (over(close)) Box(close.x,close.y,close.w,close.h,Hover,2);
                Stroke(close.x+11,close.y+11,close.x+21,close.y+21,Muted);
                Stroke(close.x+11,close.y+21,close.x+21,close.y+11,Muted);
                Box(x+1,y+44,a-2,1,Line);
                for (auto i = sheet.first; i < sheet.first + sheet.count; ++i)
                {
                    const auto r = sheet.Row(i);
                    const auto& row = results[i];
                    const bool selected = i == palette.Selected();
                    const bool enabled = row.reason.empty();
                    if (selected)
                    {
                        Box(r.x,r.y,r.w,r.h,enabled ? Selected : Hover,2);
                        Box(r.x,r.y+4,3,r.h-8,enabled ? Gold : Dim,1);
                    }
                    if (wide && (i == sheet.first || results[i-1].category != row.category))
                        Label(r.x+13,r.y+7,93,row.category,selected && enabled ? Gold : Muted,12);
                    const auto inset = wide ? 112.f : 14.f;
                    const auto keys = row.shortcut.empty() && enabled ? 10.f : 118.f;
                    Label(r.x+inset,r.y+6,r.w-inset-keys,row.label,enabled ? White : Dim,14,selected);
                    Label(r.x+r.w-120,r.y+7,108,enabled ? row.shortcut : "Unavailable",enabled ? Muted : Dim,
                          12,false,TextAlignment::End);
                }
                if (sheet.count && sheet.count < results.size())
                {
                    const auto first = sheet.Row(sheet.first);
                    const auto unit = first.h * sheet.count / results.size();
                    Box(x+a-4,first.y+unit*sheet.first,2,unit*sheet.count,Dim,1);
                }
                const auto foot = y + b - 56;
                Box(x+1,foot,a-2,1,Line);
                auto hints = foot + 29;
                if (results.empty())
                {
                    Label(x+18,y+56,a-36,"No matching commands",White,14,true);
                    Label(x+18,foot+7,a-36,"Try another word or clear the search.",Muted,13);
                }
                else
                {
                    const auto& chosen = results[palette.Selected()];
                    const auto disabled = !chosen.reason.empty();
                    const auto described = !chosen.description.empty() && chosen.description != chosen.label;
                    if (disabled || described)
                        Label(x+18,foot+7,a-36,disabled ? chosen.reason : chosen.description,disabled ? Gold : Paper,13);
                    else hints = foot + 18;
                    if (wide) Label(x+264,hints,a-282,chosen.id,Dim,12,false,TextAlignment::End);
                    // Draw arrows in the same stroke style as the toolbar
                    // so navigation remains legible with limited native fonts.
                    for (int i = 0; i < 2; ++i)
                    {
                        const auto u = x + 21 + 12*i, v = hints + 10;
                        const auto d = i ? 1.f : -1.f;
                        Stroke(u,v-5*d,u,v+5*d,Muted,1.3f);
                        Stroke(u-3,v+2*d,u,v+5*d,Muted,1.3f);
                        Stroke(u+3,v+2*d,u,v+5*d,Muted,1.3f);
                    }
                }
                const auto run = sheet.count && results[palette.Selected()].reason.empty();
                Label(x+(sheet.count ? 46 : 18),hints,a-58,run ? "Choose       Enter   Run       Esc   Close" :
                      sheet.count ? "Choose       Esc   Close" : "Esc   Close",Muted,12);
            }

            void PointerOverlays()
            {
                if (app.host != app.inputHost) return;
                const auto& menu = app.context;
                if (menu.host == app.host)
                {
                    Layer();
                    const auto b = menu.bounds;
                    Box(b.x, b.y+2, b.w, b.h, Ink(0x080907,.7f), 5);
                    Box(b.x, b.y, b.w, b.h, Pane, 4);
                    Box(b.x, b.y, b.w, b.h, Line, 4, 1);
                    for (int i = 0; i < int(menu.items.size()); ++i)
                    {
                        const auto r = menu.Row(i);
                        const auto& item = menu.items[i];
                        const bool active = menu.selected == i;
                        if (active) Box(r.x, r.y, r.w, r.h, Selected, 3);
                        const auto y = r.y + r.h*.5f - 9;
                        const auto shortcut = item.shortcut.empty() ? 0.f : 54.f;
                        Label(r.x+10,y,r.w-20-shortcut,item.label,active ? Gold : White,13);
                        Label(r.x+r.w-10-shortcut,y+1,shortcut,item.shortcut,Muted,12,false,TextAlignment::End);
                    }
                    return;
                }
                if (app.palette.Active() || app.menu != Action::None || app.Prompt() || app.Dragging()) return;
                if (app.speedHint > 0 && app.viewport.width)
                {
                    Layer();
                    const auto x = float(app.viewport.x + app.viewport.width*.5) - 53;
                    const auto y = float(app.viewport.y + app.viewport.height) - 45;
                    Box(x,y,106,30,Ink(0x0d110f,.94f),4);
                    Label(x,y+5,106,std::format("{:.1f} m/s", app.flightSpeed),Gold,13,true,TextAlignment::Center);
                }
                const auto& tip = app.tip;
                if (tip.label.empty()) return;
                Layer();
                const auto keys = tip.shortcut.empty() ? 0.f : 14 + 7.f * tip.shortcut.size();
                const auto width = std::min(w-8,20 + std::max(7.5f * tip.label.size()+keys, 6.7f * tip.reason.size()));
                const auto height = tip.reason.empty() ? 30.f : 49.f;
                const auto x = std::clamp(float(app.mouse.X()) - 18,4.f,w-width-4);
                const auto below = std::min(float(tip.anchor.y+tip.anchor.height)+5,float(app.mouse.Y())+21);
                const auto above = std::max(float(tip.anchor.y)-height-5,float(app.mouse.Y())-height-12);
                const auto y = below + height <= h-4 ? below : std::max(4.f,above);
                Box(x,y+2,width,height,Ink(0x080907,.7f),4);
                Box(x,y,width,height,Base,3);
                Box(x,y,width,height,Ink(0x51564e),3,1);
                Label(x+10,y+6,width-20-keys,tip.label,White,12,true);
                Label(x+width-10-keys,y+6,keys,tip.shortcut,Gold,12,false,TextAlignment::End);
                if (!tip.reason.empty()) Label(x+10,y+25,width-20,tip.reason,Muted,12);
            }

            void Popup()
            {
                Layer();
                const bool windows = app.menu == Action::WindowMenu;
                const auto x = windows ? 144.f : 94.f;
                const auto last = app.controls.Size() ? app.controls[app.controls.Size() - 1].box : Viewport{};
                const auto length = float(last.y + last.height - 46);
                Box(x-3, 44, MenuWidth+6, length+7, Ink(0x0d0e0d), 3);
                Box(x-2, 45, MenuWidth+4, length+4, Pane, 2);
                float next = 46;
                for (const auto& c : app.controls)
                {
                    if (!c.popup) continue;
                    const auto top = float(c.box.y), height = float(c.box.height);
                    if (top > next + 1) Box(x+8,(top+next)*.5f,MenuWidth-16,1,Line);
                    next = top + height;
                    const auto y = top + (height-31)*.5f;
                    if (c.enabled && c.box.Contains(app.mouse)) Box(x,top,MenuWidth,height,Hover);
                    if (c.extension)
                    {
                        if (c.id >= app.ui.buttons.size()) continue;
                        const auto& item = app.ui.buttons[c.id];
                        const auto keys = item.keys.empty() ? 0.f : 90.f;
                        Label(x+21,y+6,MenuWidth-34-keys,item.label,c.enabled ? White : Dim,13);
                        Label(x+MenuWidth-keys-12,y+7,keys,item.keys,Dim,12,false,TextAlignment::End);
                        continue;
                    }
                    const auto* command = app.commands.Binding(c.action, c.id);
                    if (!command) continue;
                    if (c.action == Action::Show && app.desktop.HostOf(Panel(c.id)) >= 0) Box(x+8,y+13,5,5,Gold,3);
                    if (((c.action == Action::PostInspector && app.post.open) ||
                         (c.action == Action::LightInspector && app.lighting.open)) && app.Showing(Panel::Inspector))
                        Box(x+8,y+13,5,5,Gold,3);
                    const auto keys = command->shortcut.empty() ? 0.f : 90.f;
                    Label(x+21,y+6,MenuWidth-34-keys,command->label,c.enabled ? White : Dim,13);
                    Label(x+MenuWidth-keys-12,y+7,keys,command->shortcut,Dim,12,false,TextAlignment::End);
                }
            }

            void Confirmation()
            {
                Box(0, 0, w, h, Ink(0x080c11, .75f));
                Box(w/2 - 210, h/2 - 90, 420, 180, Pane, 5);
                Box(w/2 - 210, h/2 - 90, 420, 180, Line, 10, 1);
                if (app.Recovering())
                {
                    Label(w/2 - 184, h/2 - 66, 368, app.RecoveryConflict() ? "Original changed on disk" :
                          "Unsaved scene found", White, 19, true);
                    Label(w/2 - 184, h/2 - 33, 368, app.sources[app.active].files.scene.filename().string(), Muted, 13);
                    Label(w/2 - 184, h/2 - 10, 368, app.message.empty() ?
                          "Open a separate file and keep the original intact." : app.message,
                          app.message.empty() ? Paper : Gold, 13);
                    return;
                }
                Label(w/2 - 184, h/2 - 66, 368, "Save changes?", White, 19, true);
                Label(w/2 - 184, h/2 - 24, 368, app.message.empty() ?
                      (app.extensions.Dirty() ? "Save the extension document and other pending edits" :
                       app.Scene().recipes.Dirty() ? "Save asset recipes and pending scene edits" : app.Title()) : app.message,
                      app.message.empty() ? Muted : Gold, 13);
            }
        };
    }

    auto Panels(Controller& app, std::string_view api, Previews& previews) -> UI::Views::View
    {
        previews.Begin();
        Page page(app, previews);
        if (app.Prompt())
        {
            if (!app.host) page.Confirmation();
        }
        else
        {
            page.Beds(api);
            if (!app.host) page.FooterInfo();
        }
        for (const auto& c : app.controls)
            if (!c.popup) page.Button(c);
        if (app.menu != Action::None && app.menuHost == app.host) page.Popup();
        if (app.palette.Visible(app)) page.Commands();
        page.PointerOverlays();
        if (app.draggingTab && app.drop.host == app.host)
        {
            page.Layer();
            const auto r = app.drop.preview;
            page.Box(r.x,r.y,r.w,r.h,Ink(0xffad5c,.19f));
            page.Box(r.x,r.y,r.w,r.h,Gold,0,2);
        }
        previews.End();
        return UI::Views::Canvas(std::move(page.children));
    }
}
