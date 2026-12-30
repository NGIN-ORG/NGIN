#include "Controller.hpp"
#include "PostPanel.hpp"
#include <NGIN/Scene/LightFields.hpp>
#include <NGIN/Text/Unicode/Utf8.hpp>
#include <algorithm>
#include <cmath>
#include <format>

namespace NGIN::Editor
{
    namespace
    {
        using Key = Platform::Key;
        using Math::Vector2D;

        auto Offset(UIntSize index, float wheel, UIntSize total, UIntSize capacity) -> UIntSize
        {
            return UIntSize(std::clamp(int(index) - int(std::round(wheel)), 0, std::max(0, int(total) - int(capacity))));
        }
    }

    auto Controller::Selected(UInt64 id) const -> bool
    {
        return std::ranges::find(selection, id) != selection.end();
    }

    void Controller::Select(UInt64 id, bool extend)
    {
        if (id && !Document().Find(id)) return;
        m_chooseAsset = false;
        if (studio.mesh && (!id || Document().Find(id)->mesh.value != studio.mesh))
        {
            studio = {};
            inspectorOffset = 0;
        }
        if (!extend || !id) selection.Clear();
        if (id)
        {
            if (const auto i = std::ranges::find(selection, id); i != selection.end())
                selection.Erase(UIntSize(i - selection.begin()));
            else selection.PushBack(id);
        }
        Apply(m_scene->session.Select(selection.Size() ? selection[selection.Size() - 1] : 0));
        inspectorOffset = 0;
        if (!capture.passes.Size()) detailsOffset = 0;
        Reflow();
    }

    auto Controller::CursorShape() const -> Platform::Cursor
    {
        using Platform::Cursor;
        if (palette.Visible(*this)) return palette.Cursor(*this);
        if (host != inputHost) return Cursor::Arrow;
        if (context.host == host) return context.Hit(mouse) >= 0 ? Cursor::Hand : Cursor::Arrow;
        if (PointerCaptured()) return Cursor::Arrow;
        const auto control = Dragging() ? m_drag : Hit(mouse);
        if (!control.enabled) return Cursor::Arrow;
        if (control.action == Action::DividerDrag)
            return desktop.nodes[control.id].vertical ? Cursor::ResizeVertical : Cursor::ResizeHorizontal;
        if (control.action == Action::PostControl && PostItem(control.id) >= PostItem::Exposure)
            return Cursor::ResizeHorizontal;
        if (control.action == Action::LightControl && IsLightSlider(LightItem(control.id)))
            return Cursor::ResizeHorizontal;
        if (Dragging() && m_moved) return Cursor::Move;
        if (control.action == Action::Field) return ActiveField() < 0 ? Cursor::ResizeHorizontal : Cursor::Text;
        if (control.action == Action::Rename || (control.action == Action::Find &&
            (control.id == UInt64(Panel::Assets) || !Scene().treeFilter.empty()))) return Cursor::Text;
        return control.action == Action::None ? Cursor::Arrow : Cursor::Hand;
    }

    void Controller::EditCommand(Action action, UInt64 id)
    {
        auto& doc = m_scene->session;
        const auto panel = Panel(id);
        const auto& bounds = desktop.windows[host].bounds;
        switch (action)
        {
        case Action::Tab: desktop.Activate(panel); ui.FocusDocument(*this,panel); break;
        case Action::Maximize: desktop.Maximize(panel); break;
        case Action::Hide: ui.Close(*this,panel); desktop.Hide(panel); break;
        case Action::Float:
        {
            const auto group = desktop.GroupOf(panel);
            if (group < 0) break;
            const auto r = layout.areas[group];
            desktop.Float(panel, {bounds.x + int(r.x * scale) + 32, bounds.y + int(r.y * scale) + 20,
                          UInt32(std::max(330.f, r.w) * scale), UInt32(std::max(330.f, r.h) * scale), scale});
            break;
        }
        case Action::DockBack: desktop.Hide(panel); desktop.Show(panel); break;
        case Action::WindowMenu: case Action::EditMenu: menu = action; menuHost = host; ui.path.clear(); break;
        case Action::Show:
            if (panel != Panel::Landscape || landscapeTools) { desktop.Show(panel); ui.Focus(panel); }
            break;
        case Action::Fold:
            if (m_scene->folded.Contains(id)) m_scene->folded.Remove(id);
            else m_scene->folded[id] = true;
            m_scene->Filter();
            break;
        case Action::Find:
            if (panel != Panel::Tree && panel != Panel::Assets) break;
            if (!Area(panel).w) desktop.Show(panel);
            m_search = panel;
            m_replace = true;
            m_typed = panel == Panel::Tree ? m_scene->treeFilter : m_scene->assetFilter;
            message.clear();
            break;
        case Action::ClearFind:
            (panel == Panel::Tree ? m_scene->treeFilter : m_scene->assetFilter).clear();
            m_scene->Filter();
            m_search = Panel::Count;
            m_typed.clear();
            break;
        case Action::SaveLayout:
        {
            if (!layoutBookmark.empty() && desktop.SaveTo(layoutBookmark))
            {
                bookmarkAvailable = true;
                message = "Layout saved. Choose Restore saved layout in Window.";
            }
            else { m_commandFailed = true; message = "Could not save your layout"; }
            break;
        }
        case Action::RecallLayout:
        {
            const auto main = desktop.windows[0].bounds;
            if (layoutBookmark.empty() || !desktop.LoadFrom(layoutBookmark))
            {
                m_commandFailed = true;
                message = "Cannot read the saved layout. Kept the current windows.";
                break;
            }
            desktop.windows[0].bounds = main;
            replaceWindows = true;
            message.clear();
            UseWindow(0);
            break;
        }
        case Action::Arrange: case Action::ResetLayout:
            if (action == Action::Arrange && (!landscapeTools || camera.orthographic) && id == UInt64(Arrangement::Terrain)) break;
            desktop.ArrangeFor(action == Action::Arrange ? Arrangement(id) : Arrangement::Default);
            message.clear();
            UseWindow(0);
            break;
        case Action::Create: Apply(doc.Create()); break;
        case Action::Duplicate: if (doc.Selected()) Apply(doc.Duplicate()); break;
        case Action::Instantiate:
            if (Apply(doc.InstantiatePrefab())) message = "Linked copy created at the original position. Move it with W.";
            break;
        case Action::CopySource: case Action::PasteLink: ProjectLink(action); break;
        case Action::SourceObject: case Action::RefreshLink: case Action::RevertLink:
            if (!m_scene->prefabProject.empty()) ProjectLink(action);
            else if (action != Action::SourceObject) Apply(doc.RefreshPrefab(action == Action::RevertLink));
            else if (m_scene->prefabSource) Select(m_scene->prefabSource, false);
            break;
        case Action::Unlink: Apply(doc.UnlinkPrefab()); break;
        case Action::Delete: if (doc.Selected()) Apply(doc.Delete()); break;
        case Action::Parent: if (doc.Selected()) Apply(doc.Reparent(0)); break;
        case Action::Rename:
            if (doc.Selected())
            {
                studio = {};
                desktop.Show(Panel::Inspector);
                inspectorOffset = 0;
                m_naming = m_replace = true;
                m_typed = doc.Find(doc.Selected())->Name();
            }
            break;
        case Action::Asset: asset = id; m_chooseAsset = true; break;
        case Action::AssetUse:
        {
            UInt64 next{};
            for (const auto& obj : Snapshot().objects)
                if (obj.mesh.value == id)
                {
                    if (!next) next = obj.id;
                    if (obj.id > doc.Selected()) { next = obj.id; break; }
                }
            if (!next) break;
            asset = id;
            Select(next, false);
            Focus();
            break;
        }
        case Action::Assign:
            if (asset) Apply(doc.SetMesh({asset}, m_scene->pack));
            else { desktop.Show(Panel::Assets); message = "Select a mesh in Assets, then click the mesh field to assign it"; }
            break;
        case Action::ClearMesh: Apply(doc.SetMesh({}, m_scene->pack)); break;
        case Action::Snap: snap = !snap; break;
        case Action::Mode: tool = Tool(id); land.paintScene = tileBrush = false; break;
        case Action::TileBrush:
            if (!camera.orthographic) break;
            tileBrush = !tileBrush;
            if (tileBrush && !asset)
            {
                if (const auto* selected = doc.Find(doc.Selected())) asset = selected->mesh.value;
                if (!asset)
                {
                    desktop.Show(Panel::Assets);
                    message = "Select a mesh in Assets to paint tiles";
                }
            }
            break;
        default: break;
        }
    }

    auto Controller::NameInput(const Platform::InputFrame& input) -> bool
    {
        if (input.Pressed(Key::Escape) || input.PressesOverflowed())
        {
            if (m_search != Panel::Count) Invoke(Action::ClearFind, UInt64(m_search));
            m_typed.clear();
            m_naming = false;
            message.clear();
            return true;
        }
        if (input.Pressed(Key::Backspace) && !m_typed.empty())
        {
            if (m_replace) m_typed.clear();
            else
            {
                auto i = m_typed.size() - 1;
                while (i && (m_typed[i] & 0xc0) == 0x80) --i;
                m_typed.resize(i);
            }
            m_replace = false;
        }
        for (auto c : input.TextInput())
        {
            if (m_replace) m_typed.clear();
            m_replace = false;
            char bytes[4];
            const auto n = Text::Unicode::EncodeUtf8(c, bytes);
            if (m_typed.size() + n <= 120) m_typed.append(bytes, n);
        }
        const bool click = input.Pressed(Key::MouseLeft);
        const bool save = input.Down(Key::Control) && input.Pressed(Key::S);
        if (m_search != Panel::Count)
        {
            const bool tree = m_search == Panel::Tree;
            auto& query = tree ? m_scene->treeFilter : m_scene->assetFilter;
            if (query != m_typed)
            {
                query = m_typed;
                (tree ? scroll : assetScroll) = 0;
                m_scene->Filter();
                Reflow();
            }
            const auto enter = input.Pressed(Key::Enter);
            if (!(input.quit || click || save || enter || input.Pressed(Key::Tab) || input.Pressed(Key::F5) || !input.focused))
                return true;
            m_search = Panel::Count;
            m_typed.clear();
            if (enter && tree && m_scene->visibleRows.Size())
                Select(m_scene->rows[m_scene->visibleRows[0]].id, false);
            if (enter && !tree && m_scene->visibleMeshes.Size()) { asset = m_scene->visibleMeshes[0]; m_chooseAsset = true; }
            // Dispatch a mouse click against the same controls the user saw.
            if (!click) Reflow();
            return !input.quit && !click && !save && !input.Pressed(Key::F5);
        }
        if (!(input.quit || click || save || input.Pressed(Key::Enter) || input.Pressed(Key::Tab))) return true;
        if (!Apply(m_scene->session.Rename(m_typed))) return true;
        m_typed.clear();
        m_naming = false;
        Reflow();
        return !input.quit && !click && !save;
    }

    void Controller::PlaceAsset(UInt64 mesh, Vector2D point)
    {
        if (!mesh || Playing()) return;
        const auto target = Hit(point);
        if (target.action == Action::Assign || target.action == Action::Select)
        {
            if (target.action == Action::Select) Select(target.id, false);
            Apply(m_scene->session.SetMesh({mesh}, m_scene->pack));
            return;
        }
        if (!viewport.Contains(point)) return;
        const auto args = Placement(mesh, point);
        if (args.empty()) message = "Drop the mesh on visible terrain";
        else commands.RunNative(*this, "scene.create", args);
    }

    auto Controller::HoverTile() const -> Utilities::Optional<Session::Tile>
    {
        if (!viewport.Contains(mouse)) return {};
        const auto at = camera.Placement(viewport, mouse);
        if (!(std::abs(at.X()) <= 1e6 && std::abs(at.Y()) <= 1e6)) return {};
        return Session::Tile{Int32(std::round(at.X())), Int32(std::floor(at.Y()))};
    }

    void Controller::PaintTiles(bool finish, bool cancel)
    {
        if (!cancel && !m_tileOverflow)
        {
            const auto next = HoverTile();
            if (next)
            {
                // Interpolate missed cells when input is coalesced.
                const auto first = m_lastTile ? *m_lastTile : *next;
                const auto dx = next->x - first.x, dy = next->y - first.y;
                const auto steps = std::max({std::abs(dx), std::abs(dy), 1});
                for (int i = 1; i <= steps; ++i)
                {
                    const auto t = F64(i) / steps;
                    Session::Tile cell{first.x + Int32(std::round(dx * t)), first.y + Int32(std::round(dy * t))};
                    if (std::ranges::find(tiles, cell) != tiles.end()) continue;
                    if (tiles.Size() == 4096) { m_tileOverflow = true; break; }
                    tiles.PushBack(cell);
                }
            }
            m_lastTile = next;
        }
        if (!finish && !cancel) return;
        if (!cancel && m_tileOverflow) message = "Stroke canceled. Paint up to 4096 tiles at once";
        else if (!cancel && tiles.Size())
            Apply(m_scene->session.PaintTiles(m_scene->pack, {asset}, {tiles.data(), tiles.Size()}, erasing));
        tiles.Clear();
        m_tileOverflow = false;
        m_lastTile = {};
        m_drag = {};
        Reflow();
    }

    auto Controller::LightPreview() const -> std::span<const Scene::Light>
    {
        const auto& lights = m_drag.action == Action::LightControl ? lighting.preview : Document().Document().lights;
        return {lights.data(), lights.Size()};
    }

    void Controller::LightInput(Control hit, bool held)
    {
        using enum LightItem;
        const auto item = LightItem(hit.id);
        const auto lights = LightPreview();
        const auto command = LightCommand(item);
        if (item == Add)
        {
            Scene::Light light;
            while (std::ranges::find(lights, light.id, &Scene::Light::id) != lights.end()) ++light.id;
            light.position = {float(camera.focus.X()), float(camera.focus.Y()), float(camera.focus.Z())};
            commands.RunNative(*this, command, Scene::SerializeLight(light));
        }
        else if (item >= Door && item <= ApplyRendering) commands.RunNative(*this, command);
        else if (item >= Switch)
        {
            const auto circuit = unsigned(item) - unsigned(Switch);
            const auto turnOn = std::ranges::none_of(lights, [=](const auto& light) {
                return light.circuit == circuit && light.enabled;
            });
            commands.RunNative(*this, command, std::format(R"({{"circuit":{},"enabled":{}}})", circuit, turnOn));
        }
        else if (!lights.empty())
        {
            const auto index = lighting.Index(lights);
            if (IsLightSlider(item))
            {
                lighting.preview = Document().Document().lights;
                m_drag = hit;
                m_grab = mouse;
                LightSlide(!held, false);
                return;
            }
            if (item == Previous || item == Next || item == Remove)
            {
                const auto offset = item == Next ? 1 : item == Previous ? lights.size() - 1 : 0;
                const auto id = lights[(index + offset) % lights.size()].id;
                commands.RunNative(*this, command, std::format(R"({{"id":{}}})", id));
            }
            else
            {
                auto light = lights[index];
                if (item == Enabled) light.enabled = !light.enabled;
                if (item == Spot) light.spot = !light.spot;
                if (item == Shadow) light.shadow = !light.shadow;
                commands.RunNative(*this, command, Scene::SerializeLight(light));
            }
        }
        Reflow();
    }

    void Controller::LightSlide(bool finish, bool cancel)
    {
        using enum LightItem;
        if (cancel) { m_drag = {}; lighting.preview.Clear(); return; }
        const auto index = lighting.Index(LightPreview());
        const auto item = LightItem(m_drag.id);
        const auto& initial = Document().Document().lights[index];
        auto next = initial;
        const auto dx = float(mouse.X() - m_grab.X());
        const auto step = [&](float& field, float rate, float low, float high) {
            field = std::clamp(field + dx * rate, low, high);
        };
        switch (item)
        {
        case Intensity: step(next.intensity, std::max(.01f, initial.intensity * .01f), 0, 65504); break;
        case Range: step(next.range, .05f, std::max(.001f, next.radius), 65504); break;
        case Radius: step(next.radius, .005f, 0, next.range); break;
        case Circuit: next.circuit = unsigned(std::clamp(initial.circuit + std::round(dx/12), 0.f, 65535.f)); break;
        case Inner: step(next.inner, .25f, 0, std::nextafter(next.outer, 0.f)); break;
        case Outer: step(next.outer, .25f, std::nextafter(next.inner, 90.f), std::nextafter(90.f, 0.f)); break;
        default:
            if (item >= AimX) step(next.direction[unsigned(item)-unsigned(AimX)], .01f, -1e6f, 1e6f);
            else if (item >= Red) step(next.color[unsigned(item)-unsigned(Red)], .01f, 0, 16);
            else step(next.position[unsigned(item)-unsigned(X)], .02f, -1e6f, 1e6f);
        }
        if (!next.Valid()) next = initial;
        lighting.preview[index] = next;
        if (!finish) return;
        m_drag = {};
        lighting.preview.Clear();
        if (next != initial) commands.RunNative(*this, "scene.setLight", Scene::SerializeLight(next));
    }

    auto Controller::PostPreview() const -> const Scene::PostProcessing&
    {
        return m_drag.action == Action::PostControl ? post.preview : Document().Document().postProcessing;
    }

    void Controller::PostInput(Control hit, bool held, bool reset)
    {
        const auto item = PostItem(hit.id);
        if (item < PostItem::Exposure)
        {
            if (reset) return;
            const auto& button = PostButtons[hit.id];
            if (item == PostItem::Freeze)
                commands.RunNative(*this, button.command, std::format(R"({{"frozen":{}}})", !freezeExposure));
            else commands.RunNative(*this, button.command, button.arguments);
            Reflow();
            return;
        }
        post.preview = PostPreview();
        m_drag = hit;
        PostSlide(!held || reset, false, reset);
    }

    void Controller::PostSlide(bool finish, bool cancel, bool reset)
    {
        if (cancel) { m_drag = {}; return; }
        const auto item = PostItem(m_drag.id);
        const auto& field = Slider(item);
        const auto& box = m_drag.box;
        const auto t = std::clamp((mouse.X() - box.x - 7) / std::max(1., box.width - 14), 0., 1.);
        const auto raw = std::lerp(field.low, field.high, t);
        auto value = reset ? Scene::PostProcessing{}.*field.member :
                     float(std::clamp(std::round(raw / field.step) * field.step, field.low, field.high));
        if (item == PostItem::MinEV) value = std::min(value, post.preview.maxEV);
        if (item == PostItem::MaxEV) value = std::max(value, post.preview.minEV);
        if (item == PostItem::LowPercent) value = std::min(value, post.preview.highPercent - 1);
        if (item == PostItem::HighPercent) value = std::max(value, post.preview.lowPercent + 1);
        post.preview.*field.member = value;
        if (!finish) return;
        // Keep the entire gesture transient, then submit one undoable command.
        m_drag = {};
        if (value != PostPreview().*field.member)
            commands.RunNative(*this, "scene.setPostProcessing", std::format(R"({{"{}":{}}})", field.key, value));
    }

    auto Controller::Interact(const Platform::InputFrame& input) -> bool
    {
        const auto pressed = [&](Key k) { return input.Pressed(k); };
        const bool click = pressed(Key::MouseLeft), held = input.Down(Key::MouseLeft);
        const bool ctrl = input.Down(Key::Control);
        const auto hit = Hit(mouse);
        const auto x = float(mouse.X()), y = float(mouse.Y());
        if (Dragging())
        {
            const bool cancel = pressed(Key::Escape) || !input.focused || input.captureLost;
            if (m_drag.action == Action::LightControl)
            {
                LightSlide(!held, cancel);
                return true;
            }
            if (m_drag.action == Action::PostControl)
            {
                PostSlide(!held, cancel);
                return true;
            }
            if (m_drag.action == Action::TileBrush)
            {
                PaintTiles(!held, cancel);
                return true;
            }
            if (m_drag.action == Action::Surface || m_drag.action == Action::Timeline)
            {
                if constexpr (HasLandscapeWorkspace) PaintLandscape(!held, cancel);
                return true;
            }
            m_moved = m_moved || Math::Distance(mouse, m_grab) > 5;
            if (m_moved || cancel) m_click = {};
            if (m_moved && !cancel && m_drag.action == Action::DividerDrag)
                desktop.Resize(host, int(m_drag.id), x, y);
            else if (m_moved && !cancel)
            {
                const auto b = desktop.windows[host].bounds;
                const auto px = b.x + input.mouseX, py = b.y + input.mouseY;
                drop = {};
                Vector2D point;
                for (int j = 0; j <= int(desktop.windows.size()); ++j)
                {
                    const int index = j == 0 ? host : int(desktop.windows.size()) - j;
                    if ((j && index == host) || (index && desktop.windows[index].root < 0)) continue;
                    const auto& dest = desktop.windows[index].bounds;
                    if (px < dest.x || px >= dest.x + float(dest.width) ||
                        py < dest.y || py >= dest.y + float(dest.height)) continue;
                    const auto factor = desktop.Arrange(index).scale;
                    const auto u = (px - dest.x) / factor, v = (py - dest.y) / factor;
                    point = Vector2D{u,v};
                    drop = desktop.Target(index, u, v);
                    break;
                }
                if (m_drag.action == Action::Tab)
                {
                    draggingTab = true;
                    if (ctrl) drop = {};
                    if (!held)
                    {
                        const auto panel = Panel(m_drag.id);
                        if (drop.host >= 0) desktop.Dock(panel, drop);
                        else desktop.Float(panel, {int(px) - 48, int(py) - 12,
                                    UInt32((panel == Panel::View ? 800 : 354) * b.scale), UInt32(554 * b.scale), b.scale});
                    }
                }
                else if (drop.host >= 0)
                {
                    const int from = host;
                    UseWindow(drop.host);
                    if (m_drag.action == Action::Asset && !held)
                    {
                        const auto mesh = m_drag.id;
                        m_drag = {};
                        PlaceAsset(mesh, point);
                    }
                    if (m_drag.action == Action::Select)
                    {
                        const auto row = Hit(point);
                        dragRow = row.action == Action::Select || row.action == Action::Fold ? row.id : 0;
                        if (!held && Area(Panel::Tree).Contains(float(point.X()), float(point.Y())))
                            Apply(m_scene->session.Reparent(dragRow));
                    }
                    UseWindow(from);
                }
            }
            if (!held || cancel)
            {
                m_drag = {};
                draggingTab = m_moved = false;
                drop = {};
                dragRow = 0;
            }
            Reflow();
            return true;
        }
        if (menu != Action::None)
        {
            const bool inside = menuHost == host && hit.popup;
            if (pressed(Key::Escape) || click || !input.focused)
            {
                menu = Action::None;
                if (inside && click && hit.enabled)
                {
                    if (hit.extension) ui.Activate(*this,hit.id);
                    else Invoke(hit.action, hit.id);
                }
                Reflow();
            }
            return true;
        }
        if ((studio.mesh || post.open || lighting.open) && !Playing() && Showing(Panel::Inspector) && pressed(Key::Escape))
        {
            Invoke(Action::Author);
            return true;
        }
        if (ctrl)
        {
            if (!Playing() && pressed(Key::F))
            {
                const auto panel = Area(Panel::Assets).Contains(x,y) ? Panel::Assets : Panel::Tree;
                if (!Area(panel).w) desktop.Show(panel);
                Invoke(Action::Find, UInt64(panel));
                return true;
            }
            if (pressed(Key::R)) { Invoke(input.Down(Key::Shift) ? Action::Reimport : Action::ReloadAssets); return true; }
            if (pressed(Key::Digit0)) { Invoke(Action::ResetLayout); return true; }
            if (landscapeTools && pressed(Key::Digit8)) { Invoke(Action::Arrange, UInt64(Arrangement::Terrain)); return true; }
            if (pressed(Key::Digit9)) { Invoke(Action::Arrange, UInt64(Arrangement::Rendering)); return true; }
            for (int i = 0; i < PanelCount; ++i)
                if ((Panel(i) != Panel::Landscape || landscapeTools) && pressed(Key(int(Key::Digit1) + i)))
                { Invoke(Action::Show, i); return true; }
            if (pressed(Key::Space))
            {
                const auto at = desktop.Target(host, x, y);
                if (at.index >= 0) Invoke(Action::Maximize, UInt64(desktop.nodes[at.index].active));
                return true;
            }
        }
        if (!Playing())
        {
            if (!ctrl && pressed(Key::B) && (camera.orthographic || landscapeTools))
            { Invoke(camera.orthographic ? Action::TileBrush : Action::TerrainMode); return true; }
            if (pressed(Key::Escape) && tileBrush) { tileBrush = false; return true; }
            if (pressed(Key::Escape) && PaintInScene()) { land.paintScene = false; return true; }
            if (ctrl && pressed(Key::D))
            {
                Invoke(input.Down(Key::Shift) ? Action::Instantiate : Action::Duplicate);
                return true;
            }
            if (ctrl && input.Down(Key::Shift) && pressed(Key::C)) { Invoke(Action::CopySource); return true; }
            if (ctrl && input.Down(Key::Shift) && pressed(Key::V)) { Invoke(Action::PasteLink); return true; }
            if (ctrl && pressed(Key::N)) { Invoke(Action::Create); return true; }
            if (pressed(Key::Delete)) { Invoke(Action::Delete); return true; }
            if (pressed(Key::F2)) { Invoke(Action::Rename); return true; }
            if (!ctrl && pressed(Key::W)) Invoke(Action::Mode, UInt64(Tool::Move));
            if (!ctrl && pressed(Key::E)) Invoke(Action::Mode, UInt64(Tool::Rotate));
            if (!ctrl && pressed(Key::R)) Invoke(Action::Mode, UInt64(Tool::Scale));
            if (!ctrl && pressed(Key::X)) Invoke(Action::Snap);
            erasing = input.Down(Key::Shift);
            if (tileBrush && click && viewport.Contains(mouse))
            {
                m_drag = {Action::TileBrush, 0, viewport};
                PaintTiles(!held, false);
                return true;
            }
        }
#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
        if (hit.action == Action::Surface && !Playing())
        {
            if (input.Down(Key::MouseMiddle) || input.wheel)
            {
                if (input.Down(Key::MouseMiddle) && !pressed(Key::MouseMiddle))
                    land.center -= Vector2D{input.deltaX, input.deltaY} * (land.extent / (scale * hit.box.width));
                const auto before = MapPoint(hit.box, mouse);
                land.extent = std::clamp(land.extent * std::exp2(-input.wheel), 8.f, 1024.f);
                land.center += before - MapPoint(hit.box, mouse);
                return true;
            }
            if (ctrl && click)
            {
                land.running = false;
                const auto p = MapPoint(hit.box, mouse);
                camera.focus = Math::Vector3D{p.X(), Ground(F32(p.X()), F32(p.Y())), p.Y()};
                camera.pitch = std::max(.45, camera.pitch);
                camera.distance = std::clamp(camera.distance, 6., 80.);
                return true;
            }
        }
        if (click && PaintInScene() && viewport.Contains(mouse))
        {
            land.running = false;
            m_drag = {Action::Surface, 1, viewport};
            land.preview = PlanPreview();
            m_moved = m_continuousStroke = false;
            PaintLandscape(!held, false);
            return true;
        }
#endif
        if (input.wheel && !viewport.Contains(mouse))
        {
            if (Area(Panel::Tree).Contains(x,y)) scroll = Offset(scroll, input.wheel, m_scene->visibleRows.Size(), HierarchyCapacity());
            if (Area(Panel::Projects).Contains(x,y))
            {
                if (jobs.page == JobPage::Log) jobs.Scroll(input.wheel > 0 ? 3 : -3);
                else if (jobs.page == JobPage::Projects)
                    projectScroll = Offset(projectScroll, input.wheel, sources.Size(), Capacity(Panel::Projects));
            }
            if (Area(Panel::Assets).Contains(x,y)) assetScroll = Offset(assetScroll, input.wheel, m_scene->visibleMeshes.Size(), Capacity(Panel::Assets));
            if (Area(Panel::Inspector).Contains(x,y)) inspectorOffset += -input.wheel * 34;
            if (Area(Panel::Details).Contains(x,y))
                detailsOffset = std::clamp(detailsOffset - input.wheel * 44, 0.f, detailsLimit);
            Reflow();
        }
        if (click && DoubleClick(hit, input)) return true;
        if (hit.action == Action::LightControl && hit.enabled && click)
        {
            LightInput(hit, held);
            return true;
        }
        if (hit.action == Action::PostControl && hit.enabled && (click || pressed(Key::MouseRight)))
        {
            PostInput(hit, held, !click);
            return true;
        }
        if (!click || !hit.enabled) return false;
        if (Playing() && hit.action == Action::Select)
        {
            Invoke(Action::Select, hit.id);
            return true;
        }
        if (hit.action == Action::Hue || hit.action == Action::Saturation || hit.action == Action::Opacity)
        {
            StartDrag(Axis::None, -1);
            if (!Document().Editing()) return true;
            m_tintDrag = hit;
            m_beforeTint = tintPicker;
            m_scrub = true;
            Drag();
            if (!held) Finish();
            return true;
        }
        if (hit.action == Action::Surface || hit.action == Action::Timeline)
        {
            land.running = false;
            m_drag = hit;
            if (hit.action == Action::Surface) land.preview = PlanPreview();
            m_moved = m_continuousStroke = false;
            if constexpr (HasLandscapeWorkspace) PaintLandscape(!held, false);
            return true;
        }
        if (hit.action == Action::Tab || hit.action == Action::DividerDrag ||
            hit.action == Action::Select || hit.action == Action::Asset)
        {
            if (hit.action == Action::Select) Select(hit.id, ctrl);
            else if (hit.action != Action::DividerDrag) Invoke(hit.action, hit.id);
            if (held && !(ctrl && hit.action == Action::Select))
            {
                m_drag = hit;
                m_grab = mouse;
                m_moved = false;
            }
            return true;
        }
        return false;
    }
}
