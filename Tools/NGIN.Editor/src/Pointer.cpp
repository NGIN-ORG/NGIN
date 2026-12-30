#include "Controller.hpp"
#include "PostPanel.hpp"
#include <algorithm>
#include <cmath>
#include <format>

namespace NGIN::Editor
{
    namespace
    {
        using Key = Platform::Key;
        using Math::Vector2D;

        auto SameTarget(Control a, Control b) -> bool
        {
            return a.action == b.action && a.id == b.id && a.enabled == b.enabled && a.extension == b.extension;
        }

        auto MeshArgument(UInt64 mesh) -> std::string
        {
            return std::format(R"({{"mesh":"{}"}})", mesh);
        }
    }

    auto Controller::Placement(UInt64 mesh, Vector2D point) const -> std::string
    {
        auto at = camera.Placement(viewport, point);
        const bool terrain = !camera.orthographic && groundHeight;
        if (terrain)
        {
            const auto hit = TerrainHit(point);
            if (!hit) return {};
            at = Math::Vector3D{hit->X(), 0, hit->Y()};
        }
        if (snap) for (UIntSize i = 0; i < 3; ++i) at[i] = std::round(at[i] * 4) / 4;
        // The creation command queries ground height at the final, snapped XZ.
        const auto height = terrain ? std::string{} : std::format(R"(,"y":{})", at.Y());
        return std::format(R"({{"name":"Mesh {}","mesh":"{}","x":{},"z":{}{}}})",
                           mesh, mesh, at.X(), at.Z(), height);
    }

    auto Controller::Context::Row(int index) const -> Rect
    {
        const auto height = (bounds.h - 8) / float(items.size());
        return {bounds.x + 4, bounds.y + 4 + height * index, bounds.w - 8, height};
    }

    auto Controller::Context::Hit(Vector2D point) const -> int
    {
        for (int i = 0; i < int(items.size()); ++i)
            if (Row(i).Contains(float(point.X()), float(point.Y()))) return i;
        return -1;
    }

    void Controller::OpenContext(Control target, Vector2D point)
    {
        context = {};
        const bool inScene = target.action == Action::None && viewport.Contains(point);
        if (inScene && ui.RightClick(*this)) return;
        std::string_view kind = "panel";
        UInt64 object{}, mesh{};
        const auto add = [&](std::string id, std::string label = {}, std::string args = "{}", std::string keys = {}) {
            const auto& catalog = commands.List();
            const auto it = std::ranges::find(catalog, id, &Command::id);
            if (it == catalog.end() || (it->disabled && !it->disabled(*this).empty())) return;
            context.items.push_back({label.empty() ? it->label : std::move(label),
                                     keys.empty() ? it->shortcut : std::move(keys), std::move(id), std::move(args)});
        };
        if (target.action == Action::Asset || target.action == Action::AssetUse)
        {
            if (!Scene().pack.Mesh({target.id})) return;
            kind = "asset";
            mesh = target.id;
            Invoke(Action::Asset, target.id);
            add("assets.open", "Inspect mesh", MeshArgument(target.id));
            if (Scene().meshUses.Contains(target.id))
                add("assets.next", "Frame next use", std::format(R"({{"id":"{}"}})", target.id));
            if (Document().Selected() && selection.Size() == 1)
                add("scene.mesh", "Assign to selection",
                    std::format(R"({{"id":"{}","mesh":"{}"}})", Document().Selected(), target.id));
        }
        else if (target.action != Action::Tab)
        {
            kind = inScene ? "viewport" : "object";
            const auto id = inScene ? Pick(point) : target.id;
            if (id && Document().Find(id))
            {
                object = id;
                mesh = Document().Find(id)->mesh.value;
                if (!Selected(id)) Invoke(Action::Select, id);
                add("view.frame");
                if (selection.Size() == 1)
                {
                    if (const auto mesh = Document().Find(id)->mesh.value)
                        add("assets.open", "Inspect mesh", MeshArgument(mesh));
                    add("edit.rename", "Rename");
                    const auto args = std::format(R"({{"id":"{}"}})", id);
                    add("scene.duplicate", "Duplicate", args, "Ctrl D");
                    add("scene.delete", "Delete", args, "Delete");
                }
            }
            else add("edit.create");
            if (inScene && asset)
                if (auto args = Placement(asset, point); !args.empty())
                    add("scene.create", "Place selected mesh", std::move(args));
        }
        for (auto& action : ui.Actions(*this,"context",kind,object,mesh))
            if (action.enabled)
                add(std::move(action.command),std::move(action.label),std::move(action.arguments),std::move(action.keys));
        if (context.items.empty()) return;
        context.generation = Generation();
        context.revision = Document().Revision();
        context.object = Document().Selected();
        context.asset = asset;
        const auto w = std::min(228.f, width - 8);
        const auto h = std::min(float(context.items.size()) * 30 + 8, height - 8);
        context.bounds = {std::clamp(float(point.X()), 4.f, width - w - 4),
                          std::clamp(float(point.Y()), 4.f, height - h - 4), w, h};
        context.host = host;
    }

    auto Controller::ContextInput(const Platform::InputFrame& input) -> bool
    {
        if (context.host < 0) return false;
        if (context.generation != Generation() || context.revision != Document().Revision() ||
            context.object != Document().Selected() || context.asset != asset ||
            input.quit || !input.focused || inputHost != context.host || input.Pressed(Key::Escape) ||
            input.Pressed(Key::MouseRight) || input.Pressed(Key::MouseMiddle) || input.wheel)
        {
            context = {};
            return !input.quit;
        }
        auto& current = context.selected;
        const auto count = int(context.items.size());
        if (input.deltaX || input.deltaY || input.Pressed(Key::MouseLeft)) current = context.Hit(mouse);
        if (input.Pressed(Key::Down) || input.Pressed(Key::Tab)) current = (current + 1) % count;
        if (input.Pressed(Key::Up)) current = current <= 0 ? count - 1 : current - 1;
        if (input.Pressed(Key::MouseLeft) || input.Pressed(Key::Enter))
        {
            auto menu = std::move(context);
            context = {};
            if (menu.selected >= 0)
            {
                const auto& item = menu.items[menu.selected];
                commands.RunNative(*this, item.command, item.arguments);
            }
        }
        return true;
    }

    auto Controller::Navigate(const Platform::InputFrame& input, F64 dt) -> bool
    {
        if (Playing() || !input.focused || Dragging() || menu != Action::None || input.captureLost) return false;
        const bool start = input.Pressed(Key::MouseRight);
        if (start || (input.Down(Key::Shift) && input.Pressed(Key::F10)))
        {
            if (input.Down(Key::MouseLeft) || input.Down(Key::MouseMiddle)) return false;
            m_targetControl = Hit(mouse);
            const auto action = m_targetControl.action;
            if (action == Action::Select || action == Action::Fold || action == Action::Asset ||
                action == Action::AssetUse || action == Action::Tab)
                m_pointer = Pointer::Context;
            else if (viewport.Contains(mouse))
                m_pointer = camera.orthographic ? Pointer::Pan : input.Down(Key::Shift) ? Pointer::Orbit : Pointer::Fly;
            else return false;
            land.running = false;
            m_pressPoint = mouse;
            m_travelled = false;
            if (!start)
            {
                m_pointer = Pointer::Idle;
                OpenContext(m_targetControl, mouse);
                context.selected = 0;
                return true;
            }
        }
        if (!PointerCaptured()) return false;
        if (input.Pressed(Key::Escape) || input.Down(Key::MouseLeft) || input.Down(Key::MouseMiddle))
        {
            m_pointer = Pointer::Idle;
            return true;
        }

        // Do not rotate on a click or on motion that preceded the press.
        const bool moved = Math::Distance(mouse, m_pressPoint) > 3.;
        const auto delta = start ? Vector2D{} : !m_travelled ?
            (moved ? mouse - m_pressPoint : Vector2D{}) : Vector2D{input.deltaX / scale, input.deltaY / scale};
        m_travelled |= moved || input.wheel != 0;
        if (m_pointer == Pointer::Fly)
        {
            const auto axis = [&](Key plus, Key minus) { return double(input.Down(plus)) - double(input.Down(minus)); };
            const Math::Vector3D direction{axis(Key::D, Key::A), axis(Key::E, Key::Q), axis(Key::W, Key::S)};
            for (const auto key : {Key::W,Key::A,Key::S,Key::D,Key::Q,Key::E})
                if (input.Down(key) || input.Pressed(key)) m_travelled = true;
            if (input.wheel)
            {
                flightSpeed = std::clamp(flightSpeed * std::exp2(.5 * input.wheel), .5, 128.);
                speedHint = 1.;
            }
            flying = input.Down(Key::MouseRight);
            if (m_travelled) camera.Fly(delta, direction, flying ? flightSpeed * std::clamp(dt, 0., .1) : 0.);
        }
        else
        {
            if (m_pointer == Pointer::Pan) camera.Pan(viewport, delta);
            if (m_pointer == Pointer::Orbit) camera.Orbit(delta);
            if (input.wheel && m_pointer != Pointer::Context) camera.ZoomAt(viewport, mouse, input.wheel);
        }
        if (!input.Down(Key::MouseRight))
        {
            const bool open = input.Released(Key::MouseRight) && !m_travelled;
            m_pointer = Pointer::Idle;
            if (open) OpenContext(m_targetControl, m_pressPoint);
        }
        return true;
    }

    auto Controller::DoubleClick(Control target, const Platform::InputFrame& input) -> bool
    {
        using Clock = std::chrono::steady_clock;
        const auto now = Clock::now();
        const bool again = SameTarget(target, m_click) && Math::Distance(mouse, m_clickPoint) <= 5 &&
                           now - m_clickTime <= std::chrono::milliseconds(450);
        m_click = {};
        const bool scene = target.action == Action::None && viewport.Contains(mouse) && !Playing();
        if (input.Down(Key::Control) || input.Down(Key::Shift) || !target.enabled ||
            (!scene && target.action != Action::Tab && target.action != Action::Select && target.action != Action::Asset))
            return false;
        if (!again)
        {
            m_clickPoint = mouse;
            m_clickTime = now;
            m_click = target;
            return false;
        }
        const auto kind = scene ? "viewport" : target.action == Action::Select ? "object" :
                          target.action == Action::Asset ? "asset" : "panel";
        const auto object = scene ? Pick(mouse) : target.action == Action::Select ? target.id : 0;
        const auto mesh = target.action == Action::Asset ? target.id :
                          object && Document().Find(object) ? Document().Find(object)->mesh.value : 0;
        for (const auto& action : ui.Actions(*this,"double",kind,object,mesh))
            if (action.enabled)
            {
                if (target.action == Action::Asset) Invoke(Action::Asset,target.id);
                else if (object && !Selected(object)) Invoke(Action::Select,object);
                commands.RunNative(*this,action.command,action.arguments);
                return true;
            }
        if (scene) return false;
        if (target.action == Action::Asset) commands.RunNative(*this, "assets.open", MeshArgument(target.id));
        else if (target.action == Action::Tab) Invoke(Action::Maximize, target.id);
        else if (!Playing())
        {
            if (Document().Selected() != target.id) Invoke(Action::Select, target.id);
            commands.RunNative(*this, "view.frame");
        }
        return true;
    }

    void Controller::Hover(const Platform::InputFrame& input, F64 dt)
    {
        const auto hit = Hit(mouse);
        const bool blocked = input.quit || !input.focused || input.captureLost || input.wheel ||
                             !input.Presses().empty() || input.Down(Key::MouseLeft) || input.Down(Key::MouseRight) ||
                             input.Down(Key::MouseMiddle) || PointerCaptured() || Dragging() || palette.Active() ||
                             Prompt() || Document().Editing() || Naming() || Searching() != Panel::Count ||
                             commands.ModalPreview(*this) || context.host >= 0 || (menu != Action::None && !hit.extension);
        if (blocked || inputHost != host || !SameTarget(hit, m_hover) || input.deltaX || input.deltaY)
        {
            m_hover = blocked ? Control{} : hit;
            tip = {};
            m_dwell = 0;
            return;
        }
        if ((hit.action == Action::None && !hit.extension) || !tip.label.empty()) return;
        m_dwell += dt;
        if (m_dwell < .45) return;
        if (hit.extension)
        {
            if (hit.id >= ui.buttons.size()) return;
            const auto& b = ui.buttons[hit.id];
            tip = {b.label,b.keys,b.tip,hit.box};
            return;
        }
        const auto* command = commands.Binding(hit.action, hit.id);
        if (!command) { m_hover = {}; return; }
        tip = {command->label, command->shortcut, {}, hit.box};
        switch (hit.action)
        {
        case Action::Brush:
            if (hit.id >= 5) tip.reason = Document().Document().landscape.world.id ?
                "X ±1536 m, Z ±2560 m. Eight per 16 m cell" : "X and Z in [-512, 512) m. Eight per 16 m cell";
            else if (streamExtent[0]) tip.reason = std::format("X ±{:.0f} m   Z ±{:.0f} m", streamExtent[0], streamExtent[1]);
            break;
        case Action::Select: tip.label = "Double-click to frame"; break;
        case Action::Asset: tip.label = "Double-click to inspect mesh"; break;
        case Action::Tab:
            if (const auto* view = desktop.Identity(Panel(hit.id)))
            {
                tip.label = view->title;
                tip.reason = "Double-click to maximize or restore";
            }
            else tip.label = "Double-click to maximize or restore";
            break;
        case Action::Maximize: tip.shortcut = "Ctrl Space"; break;
        case Action::Field: tip.label = "Drag to adjust or type a value"; break;
        case Action::Find: tip.label = hit.id == UInt64(Panel::Tree) ? "Find object" : "Find mesh"; break;
        case Action::PassStep: tip.label = hit.id ? "Next pass" : "Previous pass"; break;
        case Action::AdjustAsset: tip.label = hit.id % 3 == 1 ? "Reset override" : "Adjust value"; break;
        case Action::PostInspector:
            if (!hit.id) tip.reason = "Edit tone mapping, exposure and effects for the whole scene";
            break;
        case Action::LightInspector: tip.reason = "Edit scene lights and switch whole circuits"; break;
        case Action::LightControl:
        {
            const auto item = LightItem(hit.id);
            if (item >= LightItem::Switch) tip.reason = "Switch all members together. A mixed circuit turns off";
            else if (IsLightSlider(item))
            {
                tip.label = LightLabels[hit.id];
                tip.reason = "Drag to adjust, release to apply, Esc to cancel";
            }
            else if (item == LightItem::Add) tip.reason = "Add a point light at the camera focus";
            else if (item == LightItem::Shadow) tip.reason = "Request a map within the runtime shadow budget";
            else if (item == LightItem::Spot) tip.reason = "Switch between point and spot lighting";
            else if (item == LightItem::Enabled) tip.reason = "Switch only this light";
            else if (item == LightItem::SurfaceOptions) tip.reason = "Expand or collapse surface quality settings";
            else if (item >= LightItem::Rays2 && item <= LightItem::Rays8) tip.reason = "Base paths per patch. Adaptive sampling can vary this count";
            else if (item >= LightItem::History32 && item <= LightItem::History96) tip.reason = "Maximum integration history in frames";
            else if (item == LightItem::LiveGI) tip.reason = "Use normal motion-aware filtering even at rest";
            else if (item == LightItem::SettleGI) tip.reason = "Average indirect light at rest. Resume live filtering on motion";
            else if (item >= LightItem::Batches4 && item <= LightItem::Batches32) tip.reason = "Total atlas solves before sampling stops";
            else if (item >= LightItem::Slices1 && item <= LightItem::Slices16) tip.reason = "Frames per refinement after the initial solve";
            break;
        }
        case Action::PostControl:
            if (const auto item = PostItem(hit.id); item >= PostItem::Exposure)
            {
                tip.label = Slider(item).description;
                tip.reason = "Drag to preview, right-click to reset";
            }
            else
            {
                tip.label = item == PostItem::Freeze && freezeExposure ?
                    "Resume automatic exposure" : PostButtons[hit.id].hint;
                if (item <= PostItem::Night) tip.reason = "Replace the tone curve and grade, keeping exposure settings";
                if (item == PostItem::Freeze && !hit.enabled) tip.reason = "Select Auto to hold exposure";
            }
            break;
        case Action::Overlay:
            tip.label = hit.id == UInt64(PreviewView::SunVisibility) ? "Direct sun before clouds and GI" :
                        hit.id == UInt64(PreviewView::SunCascades) ? "Brighter regions use closer shadow maps" :
                        "Switch diagnostic view";
            break;
        case Action::Play: tip.label = Playing() ? "Stop play" : "Play scene"; break;
        case Action::Preview: tip.label = previewLit ? "Edit cooked meshes" : "Show lit preview"; break;
        default: break;
        }
        if (!hit.enabled)
        {
            if (command->disabled && tip.reason.empty()) tip.reason = command->disabled(*this);
            if (!landscapeSupported && (hit.action == Action::Brush || hit.action == Action::TerrainMode ||
                hit.action == Action::Strength || hit.action == Action::Radius || hit.action == Action::Surface))
                tip.reason = "This preview cannot apply terrain edits";
            if (tip.reason.empty()) tip.reason = Playing() ? "Stop play to edit" : "Unavailable for this selection";
        }
    }
}
