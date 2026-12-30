#include "Controller.hpp"
#include "ExtensionDocument.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <ranges>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using Key = Platform::Key;
        using Event = SDK::Event;
        using Mark = ExtensionUI::Mark;
        using Button = ExtensionUI::Button;

        auto Lookup(const Controller& app, std::string_view id) -> const SDK::View*
        {
            for (const auto& view : app.extensions.Views())
                if (id == view.id) return &view;
            return nullptr;
        }

        auto Applicable(const Controller& app, const SDK::View& view, std::string_view resource = {}) -> bool
        {
            const std::string_view type = view.type ? view.type : "";
            if (type.empty()) return true;
            if (type == "object") return app.Document().Selected() != 0;
            if (type == "mesh") return app.ExtensionMesh() != 0;
            return app.extensions.ForView(type,resource) != nullptr;
        }

        auto SceneBounds(const Controller& app) -> Rect
        {
            const auto v = app.viewport;
            return {float(v.x), float(v.y), float(v.width), float(v.height)};
        }

        struct Canvas
        {
            const Controller& app;
            Rect bounds;
            std::vector<Mark>* marks{};
            unsigned labels{};
            unsigned pixelCount{};

            bool Visible(float x, float y, float u, float v) const
            {
                return marks && marks->size() < 8192 && std::isfinite(x) && std::isfinite(y) &&
                       std::isfinite(u) && std::isfinite(v) && std::abs(x) < 1e7 && std::abs(y) < 1e7 &&
                       std::abs(u) < 1e7 && std::abs(v) < 1e7;
            }

            SDK::Frame Make(Event event, const char* instance, const Platform::InputFrame* input = nullptr)
            {
                SDK::Frame frame{};
                frame.event = event;
                frame.instance = instance;
                frame.resource = "";
                frame.width = bounds.w;
                frame.height = bounds.h;
                frame.x = float(app.mouse.X()) - bounds.x;
                frame.y = float(app.mouse.Y()) - bounds.y;
                frame.canvas = this;
                if (input)
                {
                    frame.modifiers = unsigned(input->Down(Key::Shift)) | unsigned(input->Down(Key::Control)) << 1 |
                                      unsigned(input->Down(Key::Alt)) << 2;
                    frame.delta = input->wheel;
                }
                frame.ground = [](void* data, float x, float z, double* height) {
                    if (!height || !std::isfinite(x) || !std::isfinite(z) || std::abs(x) > 1e6f ||
                        std::abs(z) > 1e6f) return false;
                    *height = static_cast<Canvas*>(data)->app.Ground(x,z);
                    return std::isfinite(*height);
                };
                frame.pick = [](void* data, float x, float y, double* xyz) {
                    const auto& c = *static_cast<Canvas*>(data);
                    const auto v = SceneBounds(c.app);
                    if (!xyz || !v.Contains(x + v.x, y + v.y)) return false;
                    const auto p = c.app.TerrainHit(Math::Vector2D{x + v.x, y + v.y});
                    if (!p) return false;
                    xyz[0] = p->X();
                    xyz[1] = c.app.Ground(float(p->X()), float(p->Y()));
                    xyz[2] = p->Y();
                    return std::isfinite(xyz[1]);
                };
                frame.project = [](void* data, const double* xyz, float* xy) {
                    const auto& c = *static_cast<Canvas*>(data);
                    const auto v = SceneBounds(c.app);
                    if (!xy || !xyz || !(v.w > 0 && v.h > 0)) return false;
                    const auto p = c.app.camera.Project(c.app.viewport, Math::Vector3D{xyz[0], xyz[1], xyz[2]});
                    if (!p) return false;
                    xy[0] = float(p->X()) - v.x;
                    xy[1] = float(p->Y()) - v.y;
                    return std::isfinite(xy[0]) && std::isfinite(xy[1]);
                };
                frame.image = [](void* data, float x, float y, float w, float h, unsigned width,
                                 unsigned height, const unsigned char* pixels) {
                    auto& c = *static_cast<Canvas*>(data);
                    if (!pixels || !width || !height || width > 1024 || height > 1024 ||
                        c.pixelCount + width * height > 1024*1024 || !c.Visible(x,y,w,h) ||
                        x < 0 || y < 0 || w <= 0 || h <= 0 || x+w > c.bounds.w || y+h > c.bounds.h)
                        return false;
                    Mark m{Mark::Image,c.bounds.x+x,c.bounds.y+y,w,h};
                    m.width = width;
                    m.height = height;
                    m.pixels.assign(pixels,pixels+width*height*4);
                    c.pixelCount += width * height;
                    c.marks->push_back(std::move(m));
                    return true;
                };
                frame.swatch = [](void* data,float x,float y,float side,SDK::Id mesh,bool sphere) {
                    auto& c = *static_cast<Canvas*>(data);
                    if (!mesh || !c.Visible(x,y,side,side) || x < 0 || y < 0 || side <= 0 ||
                        x+side > c.bounds.w || y+side > c.bounds.h) return false;
                    c.marks->push_back({Mark::Swatch,c.bounds.x+x,c.bounds.y+y,side,side,unsigned(sphere),{},mesh});
                    return true;
                };
                frame.rect = [](void* data, float x, float y, float w, float h, unsigned rgb) {
                    auto& c = *static_cast<Canvas*>(data);
                    if (!c.Visible(x,y,w,h)) return;
                    const auto u = std::min(x+w,c.bounds.w), v = std::min(y+h,c.bounds.h);
                    x = std::max(x,0.f);
                    y = std::max(y,0.f);
                    if (u > x && v > y)
                        c.marks->push_back({Mark::Box, c.bounds.x+x, c.bounds.y+y, u-x, v-y, rgb});
                };
                frame.line = [](void* data, float x, float y, float u, float v, unsigned rgb) {
                    auto& c = *static_cast<Canvas*>(data);
                    if (!c.Visible(x,y,u,v)) return;
                    // Clip parametric line to the dock. Clamping endpoints would
                    // leave spurious strokes along the panel's borders.
                    float first = 0, last = 1;
                    const auto clip = [&](float p, float q) {
                        if (p == 0) return q >= 0;
                        if (p < 0) first = std::max(first,q/p);
                        else last = std::min(last,q/p);
                        return first <= last;
                    };
                    const float dx = u-x, dy = v-y;
                    if (clip(-dx,x) && clip(dx,c.bounds.w-x) && clip(-dy,y) && clip(dy,c.bounds.h-y))
                        c.marks->push_back({Mark::Line, c.bounds.x+x+first*dx, c.bounds.y+y+first*dy,
                                           c.bounds.x+x+last*dx, c.bounds.y+y+last*dy, rgb});
                };
                frame.text = [](void* data, float x, float y, const char* text, unsigned rgb) {
                    auto& c = *static_cast<Canvas*>(data);
                    if (!text || !c.Visible(x,y,0,0) || x < 0 || y < 0 || x >= c.bounds.w ||
                        y + 20 > c.bounds.h || c.labels >= 512) return;
                    UIntSize n{};
                    while (n <= 1024 && text[n]) ++n;
                    if (!n || n > 1024) return;
                    ++c.labels;
                    c.marks->push_back({Mark::Text, c.bounds.x+x, c.bounds.y+y, c.bounds.w-x, 20, rgb,
                                        std::string(text,n)});
                };
                return frame;
            }
        };

        unsigned Code(Key key)
        {
            if (key >= Key::A && key <= Key::Z) return 'A' + unsigned(key) - unsigned(Key::A);
            if (key >= Key::Digit0 && key <= Key::Digit9) return '0' + unsigned(key) - unsigned(Key::Digit0);
            if (key >= Key::Left && key <= Key::Down) return 256 + unsigned(key) - unsigned(Key::Left);
            switch (key)
            {
            case Key::Escape: return 27;
            case Key::Enter: return 13;
            case Key::Delete: return 127;
            case Key::Backspace: return 8;
            case Key::Space: return 32;
            case Key::Tab: return 9;
            case Key::Minus: return '-';
            case Key::Period: return '.';
            case Key::Comma: return ',';
            default: return 0;
            }
        }

        auto Normalize(std::string_view keys) -> std::string
        {
            std::string text;
            for (const unsigned char ch : keys)
                if (ch != '+' && !std::isspace(ch)) text += char(std::toupper(ch));
            return text;
        }

        auto Chord(const Platform::InputFrame& input) -> std::string
        {
            std::string chord;
            if (input.Down(Key::Control)) chord += "CTRL";
            if (input.Down(Key::Shift)) chord += "SHIFT";
            if (input.Down(Key::Alt)) chord += "ALT";
            for (auto k : input.Presses())
            {
                if (k >= Key::F1 && k <= Key::F12) return chord + 'F' + std::to_string(int(k)-int(Key::F1)+1);
                if (k == Key::Space) return chord + "SPACE";
                if (k == Key::Delete) return chord + "DELETE";
                if (k == Key::Enter) return chord + "ENTER";
                if (k == Key::Tab) return chord + "TAB";
                if (const auto n = Code(k); n > 32 && n < 127) return chord + char(n);
            }
            return {};
        }

        auto Bind(const Controller& app, const SDK::Placement& p, UInt64 object = 0, UInt64 asset = 0) -> Button
        {
            Button b{p.label, p.shortcut ? p.shortcut : "", p.tip ? p.tip : "", p.command,
                     p.arguments ? p.arguments : "{}"};
            const auto insert = [&](std::string_view key, UInt64 value) {
                for (auto pos = b.arguments.find(key); pos != std::string::npos; pos = b.arguments.find(key))
                {
                    if (!value) b.enabled = false;
                    b.arguments.replace(pos, key.size(), std::to_string(value));
                }
            };
            insert("$asset", asset ? asset : app.asset);
            insert("$object", object ? object : app.Document().Selected());
            const auto& catalog = app.commands.List();
            const auto command = std::ranges::find(catalog, b.command, &Command::id);
            if (command == catalog.end()) b.enabled = false;
            else if (auto reason = app.commands.Reason(app, *command); !reason.empty() &&
                     !(reason == "Requires arguments" && b.arguments != "{}"))
            {
                b.tip = reason;
                b.enabled = false;
            }
            return b;
        }
    }

    void ExtensionUI::Attach(Controller& app)
    {
        app.desktop.DetachProviders();
        for (const auto& view : app.extensions.Views())
        {
            if (view.flags & SDK::Overlay) continue;
            const auto known = app.desktop.Find(view.id) != Panel::Count;
            const auto panel = app.desktop.Register({view.id, {}, {}, view.title});
            if (panel == Panel::Count) throw std::runtime_error("Invalid editor panel or panel limit reached");
            for (int i = PanelCount+1; i < app.desktop.Slots(); ++i)
            {
                const auto* id = app.desktop.Identity(Panel(i));
                if (!id->available && id->type == view.id)
                    (void)app.desktop.Register({view.id, id->instance, id->document, view.title});
            }
            if (!known && (view.flags & SDK::Open)) Show(app, view.id);
        }
        m_requested.clear();
        app.Reflow();
    }

    void ExtensionUI::RestoreFocus(Controller& app)
    {
        const auto panel = app.desktop.Find(m_requested);
        if (panel != Panel::Count)
        {
            const auto view = *app.desktop.Identity(panel);
            Show(app,view.type,view.instance,view.document);
        }
        else Focus(Panel::Count);
        m_requested.clear();
    }

    void ExtensionUI::Detach(Controller& app)
    {
        Cancel(app);
        for (int i = PanelCount+1; i < app.desktop.Slots(); ++i)
            if (app.desktop.HostOf(Panel(i)) >= 0) Close(app, Panel(i));
        app.desktop.DetachProviders();
        app.context = {};
        app.menu = Action::None;
        app.tip = {};
        *this = {};
    }

    void ExtensionUI::Show(Controller& app, std::string_view viewId, std::string_view instance, std::string_view document)
    {
        const auto* view = Lookup(app, viewId);
        if (!view || (view->flags & SDK::Overlay)) throw std::runtime_error("View is unavailable");
        auto& desk = app.desktop;
        std::string title = view->title;
        if (*view->type && app.extensions.Count() > 1 && app.extensions.Supports(view->type))
        {
            if (document.empty())
            {
                const auto files = app.extensions.Documents(view->type);
                for (auto it = files.rbegin(); it != files.rend(); ++it)
                    Show(app,viewId,instance,(*it)->Resource());
                return;
            }
            const auto* file = app.extensions.ForView(view->type,document);
            if (!file) throw std::runtime_error("Unavailable view document");
            auto name = file->Name();
            if (name.ends_with(".json") && name.size() > 5) name.resize(name.size()-5);
            if (name.size() > 40)
            {
                std::size_t length = 40;
                while (length && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80) --length;
                name.resize(length);
                name += "...";
            }
            if (title.size()+name.size()+3 <= 160) title += " / " + name;
        }
        const auto panel = desk.Register({view->id, std::string(instance), std::string(document), title});
        if (panel == Panel::Count) throw std::runtime_error("Invalid view identity or panel limit reached");
        const auto inspector = desk.HostOf(Panel::Inspector);
        if ((view->flags & SDK::Inspector) && inspector >= 0 && desk.HostOf(panel) < 0)
            desk.Dock(panel, {inspector, desk.GroupOf(Panel::Inspector), Zone::Tab});
        else desk.Show(panel);
        m_requested = desk.Key(panel);
        FocusDocument(app,panel);
        app.Reflow();
    }

    void ExtensionUI::FocusDocument(Controller& app, Panel panel)
    {
        Focus(panel);
        auto& desk = app.desktop;
        const auto* source = desk.Identity(panel);
        if (!source || source->document.empty()) return;
        const auto* view = Lookup(app,source->type);
        if (!view || !app.extensions.ForView(view->type,source->document)) return;
        // Follow a matching document only inside an already visible sibling
        // group. Preserve hidden, detached and independently selected tools.
        for (int i = PanelCount+1; i < desk.Slots(); ++i)
        {
            const auto peer = Panel(i);
            const auto* id = desk.Identity(peer);
            if (!id->available || id->document != source->document || id->instance != source->instance ||
                desk.HostOf(peer) != desk.HostOf(panel) || desk.GroupOf(peer) == desk.GroupOf(panel)) continue;
            const auto* other = Lookup(app,id->type);
            if (!other || std::string_view(other->type) != view->type ||
                !((other->flags ^ view->flags) & SDK::Inspector)) continue;
            const auto group = desk.GroupOf(peer);
            if (group < 0) continue;
            const auto* active = desk.Identity(desk.nodes[group].active);
            if (active && active->type == id->type && active->instance == id->instance) desk.Activate(peer);
        }
    }

    bool ExtensionUI::Animate(const Controller& app) const
    {
        for (const auto& view : app.extensions.Views())
            if (view.flags & SDK::Continuous)
            {
                if (view.flags & SDK::Overlay)
                {
                    if (app.Showing(Panel::View)) return true;
                }
                else for (int i = PanelCount+1; i < app.desktop.Slots(); ++i)
                    if (app.desktop.Identity(Panel(i))->type == view.id && app.Showing(Panel(i))) return true;
            }
        return false;
    }

    auto ExtensionUI::Paint(const Controller& app, Panel panel) const -> std::vector<Mark>
    {
        std::vector<Mark> marks;
        const auto overlay = panel == Panel::View;
        const auto* id = app.desktop.Identity(panel);
        const auto r = overlay ? SceneBounds(app) : app.Area(panel);
        if (!(r.w > 0 && r.h > 0)) return marks;
        Canvas canvas{app, r, &marks};
        if (!overlay && (!id || !id->available || !Lookup(app, id->type)))
        {
            marks.push_back({Mark::Text,r.x+12,r.y+12,r.w-24,20,0xffb05f,"Extension unavailable"});
            if (id) marks.push_back({Mark::Text,r.x+12,r.y+38,r.w-24,20,0xb4bbb3,id->type});
            return marks;
        }
        for (const auto& view : app.extensions.Views())
        {
            if (overlay ? !(view.flags & SDK::Overlay) : id->type != view.id) continue;
            if (!Applicable(app, view,overlay ? "" : id->document))
            {
                if (!overlay)
                {
                    const std::string_view type = view.type;
                    marks.push_back({Mark::Text,r.x+12,r.y+12,r.w-24,20,0xb4bbb3,
                        type == "mesh" ? "Select a mesh in Assets" : type == "object" ?
                        "Select an object in Hierarchy" : "Open a " + std::string(type) + " document"});
                }
                continue;
            }
            auto frame = canvas.Make(Event::Paint, overlay ? "" : id->instance.c_str());
            if (id) frame.resource = id->document.c_str();
            app.extensions.Send(app,view,frame);
        }
        return marks;
    }

    auto ExtensionUI::Actions(const Controller& app, std::string_view surface, std::string_view target,
                              UInt64 object, UInt64 asset) const -> std::vector<Button>
    {
        std::vector<Button> result;
        const auto scoped = std::string(surface) + "/" + std::string(target);
        for (const auto& placement : app.extensions.Placements())
            if (placement.surface == surface || (!target.empty() && placement.surface == scoped))
                result.push_back(Bind(app, placement, object, asset));
        return result;
    }

    bool ExtensionUI::HistoryControls(Controller& app)
    {
        const auto* focus = app.desktop.Identity(m_focus);
        if (!focus || !focus->available || !app.Showing(m_focus)) return false;
        const auto* view = Lookup(app,focus->type);
        if (!view || !view->type || !Applicable(app,*view,focus->document)) return false;
        const std::string_view type = view->type;
        const bool mesh = type == "mesh";
        const auto* doc = app.extensions.ForView(type,focus->document);
        if (!mesh && !doc) return false;
        // Reuse the stock glyphs. Route clicks by command ID so focus cannot
        // change the receiver between painting the toolbar and activating it.
        const auto add = [&](Action glyph, float x, float width, const char* id, const char* label,
                             const char* keys, bool enabled) {
            auto b = Bind(app,{"toolbar",id,label,keys});
            if (doc)
            {
                b.arguments = "{" + doc->Address() + "}";
                if (app.commands.Leased(doc->Target())) b.enabled = false;
            }
            b.enabled &= enabled && !app.Playing();
            app.controls.PushBack({glyph,buttons.size(),{x,8,width,32},b.enabled,false,true});
            buttons.push_back(std::move(b));
        };
        add(mesh ? Action::SaveAssets : Action::Save,234,34,mesh ? "assets.save" : "document.save",
            mesh ? "Save asset recipes" : "Save document","Ctrl+S",mesh || !doc->Previewing());
        add(Action::Undo,272,31,mesh ? "assets.undo" : "document.undo",
            mesh ? "Undo asset edit" : "Undo document edit","Ctrl+Z",
            mesh ? app.Scene().recipes.CanUndo() : doc->CanStep(false));
        add(Action::Redo,304,31,mesh ? "assets.redo" : "document.redo",
            mesh ? "Redo asset edit" : "Redo document edit","Ctrl+Y",
            mesh ? app.Scene().recipes.CanRedo() : doc->CanStep(true));
        return true;
    }

    void ExtensionUI::ToolbarControls(Controller& app)
    {
        const auto end = app.width - (app.Playing() ? 335.f : 258.f);
        for (auto& action : Actions(app, "toolbar"))
        {
            const auto width = std::clamp(17.f + 7.f * action.label.size(), 52.f, 158.f);
            if (toolbarEnd + width > end) break;
            app.controls.PushBack({Action::None, buttons.size(), {toolbarEnd, 8, width, 32}, action.enabled, false, true});
            buttons.push_back(std::move(action));
            toolbarEnd += width + 5;
        }
    }

    void ExtensionUI::MenuControls(Controller& app, float y)
    {
        const auto window = app.menu == Action::WindowMenu;
        const std::string root = window ? "window" : "edit";
        const std::string scope = path.empty() ? root : path;
        const auto add = [&](Button b) {
            app.controls.PushBack({Action::None, buttons.size(), {window ? 144. : 94., y, MenuWidth, 31}, b.enabled, true, true});
            buttons.push_back(std::move(b));
            y += 31;
        };
        if (!path.empty()) add({"<   Back", {}, {}, {}, {}, scope.substr(0,scope.rfind('/'))});
        std::vector<std::string> seen;
        for (const auto& p : app.extensions.Placements())
        {
            const std::string_view surface = p.surface;
            if (surface == scope)
            {
                add(Bind(app,p));
                continue;
            }
            if (!surface.starts_with(scope + '/')) continue;
            const auto rest = surface.substr(scope.size()+1);
            const auto child = std::string(rest.substr(0,rest.find('/')));
            if (std::ranges::find(seen,child) != seen.end()) continue;
            seen.push_back(child);
            add({child, ">", {}, {}, {}, scope + '/' + child});
        }
        if (!window || !path.empty()) return;
        for (const auto& view : app.extensions.Views())
        {
            if (view.flags & SDK::Overlay) continue;
            const auto open = std::string(view.id) + ".open";
            const auto placed = std::ranges::any_of(app.extensions.Placements(), [&](const auto& p) {
                return p.command == open && std::string_view(p.surface).starts_with("window");
            });
            if (!placed && app.commands.Exposed(open)) add({view.title, {}, {}, open, "{}"});
        }
    }

    void ExtensionUI::Activate(Controller& app, UInt64 id)
    {
        if (id >= buttons.size()) return;
        const auto button = buttons[id]; // A command may rebuild all controls.
        if (!button.enabled) return;
        if (!button.path.empty())
        {
            path = button.path == "edit" || button.path == "window" ? "" : button.path;
            app.menu = button.path.starts_with("window") ? Action::WindowMenu : Action::EditMenu;
            app.menuHost = app.host;
        }
        else app.commands.RunNative(app,button.command,button.arguments);
        app.Reflow();
    }

    void ExtensionUI::Cancel(Controller& app)
    {
        m_click = {};
        if (!Captured()) return;
        auto target = std::move(m_capture);
        m_capture = {};
        if (const auto* view = Lookup(app,target.view))
        {
            Canvas canvas{app,target.bounds};
            auto frame = canvas.Make(Event::Cancel,target.instance.c_str());
            frame.resource = target.resource.c_str();
            app.extensions.Send(app,*view,frame);
        }
    }

    void ExtensionUI::Close(Controller& app, Panel panel)
    {
        if (panel == m_focus) Focus(Panel::Count);
        if (m_capture.key == app.desktop.Key(panel)) Cancel(app);
        if (auto* id = app.desktop.Identity(panel))
        {
            if (const auto* view = Lookup(app,id->type))
            {
                Canvas canvas{app,app.Area(panel)};
                const auto instance = id->instance;
                auto frame = canvas.Make(Event::Close, instance.c_str());
                frame.resource = id->document.c_str();
                app.extensions.Send(app,*view,frame);
            }
        }
    }

    bool ExtensionUI::RightClick(Controller& app)
    {
        if (!app.viewport.Contains(app.mouse)) return false;
        Canvas canvas{app, SceneBounds(app)};
        for (const auto& view : app.extensions.Views() | std::views::reverse)
        {
            if (!(view.flags & SDK::Overlay) || !Applicable(app,view)) continue;
            auto frame = canvas.Make(Event::RightClick,"");
            if (app.extensions.Send(app,view,frame)) return true;
        }
        return false;
    }

    bool ExtensionUI::Input(Controller& app, const Platform::InputFrame& input)
    {
        const auto click = input.Pressed(Key::MouseLeft);
        const auto x = float(app.mouse.X()), y = float(app.mouse.Y());
        const auto overlay = app.viewport.Contains(app.mouse);
        if (Captured())
        {
            const auto target = m_capture;
            const auto* view = Lookup(app,target.view);
            const auto panel = app.desktop.Find(target.key);
            const auto bounds = panel == Panel::View ? SceneBounds(app) : app.Area(panel);
            if (!view || input.Pressed(Key::Escape) || !Applicable(app,*view,target.resource) || app.host != target.host ||
                !app.Showing(panel) || bounds.w != target.bounds.w || bounds.h != target.bounds.h ||
                bounds.x != target.bounds.x || bounds.y != target.bounds.y ||
                app.Generation() != target.generation || app.Document().Revision() != target.revision)
            {
                Cancel(app);
                return true;
            }
            Canvas canvas{app,bounds};
            const bool end = !input.Down(Key::MouseLeft) || input.Released(Key::MouseLeft);
            const auto instance = target.instance;
            if (end) m_capture = {};
            auto frame = canvas.Make(end ? Event::Up : Event::Move,instance.c_str(),&input);
            frame.resource = target.resource.c_str();
            app.extensions.Send(app,*view,frame);
            return true;
        }
        if (app.menu != Action::None || app.PointerCaptured() || app.Dragging() || !input.focused ||
            input.captureLost || input.quit) return false;
        const auto hit = app.Hit(app.mouse);
        if (hit.extension && click)
        {
            if (hit.enabled) Activate(app,hit.id);
            return true;
        }
        if (app.extensions.Views().empty() && app.extensions.Placements().empty()) return false;
        if (click || input.Pressed(Key::MouseRight))
        {
            Focus(Panel::Count);
            if (hit.action == Action::Tab) Focus(Panel(hit.id));
            else for (int i = PanelCount+1; i < app.desktop.Slots(); ++i)
                if (app.Area(Panel(i)).Contains(x,y)) { Focus(Panel(i)); break; }
        }
        const auto* focus = app.desktop.Identity(m_focus);
        if (focus && focus->available && app.Area(m_focus).w > 0 && !input.Presses().empty())
        {
            if (const auto* view = Lookup(app,focus->type); view && Applicable(app,*view,focus->document))
            {
                const std::string_view type = view->type ? view->type : "";
                const bool mesh = type == "mesh";
                const auto* doc = app.extensions.ForView(type,focus->document);
                if ((mesh || doc) && input.Down(Key::Control) &&
                    (input.Pressed(Key::S) || input.Pressed(Key::Z) || input.Pressed(Key::Y)))
                {
                    const auto cmd = input.Pressed(Key::S) ? (mesh ? "assets.save" : "document.save") :
                        input.Pressed(Key::Y) || input.Down(Key::Shift) ? (mesh ? "assets.redo" : "document.redo") :
                        (mesh ? "assets.undo" : "document.undo");
                    app.commands.RunNative(app,cmd,"{}",doc ? doc->Target() : "");
                    app.Reflow();
                    return true;
                }
                Canvas canvas{app,app.Area(m_focus)};
                for (auto key : input.Presses())
                    if (const auto code = Code(key))
                    {
                        const auto id = *focus;
                        auto frame = canvas.Make(Event::Key,id.instance.c_str(),&input);
                        frame.resource = id.document.c_str();
                        frame.key = code;
                        if (app.extensions.Send(app,*view,frame)) return true;
                        break;
                    }
            }
        }
        if (const auto chord = Chord(input); !chord.empty())
        {
            const SDK::Placement* chosen{};
            for (const auto& p : app.extensions.Placements())
            {
                if (!p.shortcut || Normalize(p.shortcut) != chord) continue;
                if (chosen && std::string_view(chosen->command) != p.command)
                {
                    app.message = "Shortcut conflict    /    " + std::string(p.shortcut);
                    return true;
                }
                chosen = &p;
            }
            if (chosen)
            {
                const auto b = Bind(app,*chosen);
                if (b.enabled) app.commands.RunNative(app,b.command,b.arguments);
                else app.message = b.tip;
                return true;
            }
        }
        if (!click && !input.wheel && !input.Pressed(Key::MouseRight) && !input.deltaX && !input.deltaY)
            return false;
        const auto previous = m_click;
        if (click) m_click = {};
        const auto now = std::chrono::steady_clock::now();
        const auto dispatch = [&](const SDK::View& view, Panel panel) {
            const auto* id = app.desktop.Identity(panel);
            const auto bounds = id ? app.Area(panel) : SceneBounds(app);
            Target target{view.id, id ? id->instance : "", id ? id->document : "", app.desktop.Key(panel), bounds, app.host,
                          app.Generation(), app.Document().Revision()};
            Canvas canvas{app,bounds};
            if (click && previous.view == target.view && previous.host == app.host && previous.key == target.key &&
                previous.generation == target.generation && now-m_time <= std::chrono::milliseconds(450) &&
                std::abs(x-m_x) <= 5 && std::abs(y-m_y) <= 5)
            {
                auto frame = canvas.Make(Event::DoubleClick,target.instance.c_str(),&input);
                frame.resource = target.resource.c_str();
                if (app.extensions.Send(app,view,frame)) return true;
            }
            auto event = click ? Event::Down : input.wheel ? Event::Wheel :
                         input.Pressed(Key::MouseRight) ? Event::RightClick : Event::Move;
            auto frame = canvas.Make(event,target.instance.c_str(),&input);
            frame.resource = target.resource.c_str();
            if (!app.extensions.Send(app,view,frame)) return false;
            if (click)
            {
                m_click = target;
                m_time = now;
                m_x = x;
                m_y = y;
                if (input.Down(Key::MouseLeft)) m_capture = target;
                else
                {
                    auto up = canvas.Make(Event::Up,target.instance.c_str(),&input);
                    up.resource = target.resource.c_str();
                    app.extensions.Send(app,view,up);
                }
            }
            return true;
        };
        if (overlay)
        {
            if (input.Pressed(Key::MouseRight)) return false; // Preserve fly until release.
            for (const auto& view : app.extensions.Views() | std::views::reverse)
                if ((view.flags & SDK::Overlay) && Applicable(app,view) && dispatch(view,Panel::View)) return true;
        }
        else for (int i = PanelCount+1; i < app.desktop.Slots(); ++i)
        {
            if (!app.Area(Panel(i)).Contains(x,y)) continue;
            const auto& id = *app.desktop.Identity(Panel(i));
            const auto* view = Lookup(app,id.type);
            if (view && id.available && Applicable(app,*view,id.document) && dispatch(*view,Panel(i))) return true;
            break;
        }
        return false;
    }
}
