#include "../src/Controller.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Editor;
    using Platform::Key;

    struct Events
    {
        int commands{}, down{}, up{}, cancel{}, close{};
        bool projected{}, painted{};
    } events;

    bool Canvas(const SDK::Frame& frame) noexcept
    {
        switch (frame.event)
        {
        case SDK::Event::Paint:
        {
            frame.rect(frame.canvas,-4,-1,50,21,0x114422);
            frame.line(frame.canvas,-5,50,50,50,0x114422);
            frame.text(frame.canvas,2,20,"Brush",0x114422);
            const double point[]{0,0,0};
            float xy[2]{};
            events.projected |= frame.project(frame.canvas,point,xy);
            events.painted |= !frame.Invoke("fixture.run");
            break;
        }
        case SDK::Event::Down: ++events.down; break;
        case SDK::Event::Up: ++events.up; break;
        case SDK::Event::Cancel: ++events.cancel; break;
        case SDK::Event::Close: ++events.close; break;
        default: return false;
        }
        return true;
    }

    bool Run(const SDK::Call&, SDK::Writer out) noexcept
    {
        ++events.commands;
        out.Set("{}");
        return true;
    }

    constexpr SDK::View Views[]{{"fixture.brush","Brush",Canvas,SDK::Inspector|SDK::Open},
                                 {"fixture.overlay","Tool",Canvas,SDK::Overlay}};
    constexpr SDK::Command Commands[]{{"fixture.run","Test brush",Run}};
    constexpr SDK::Placement Places[]{{"edit/Test","fixture.run","Run brush","Ctrl+Alt+J"},
                                      {"context/asset","fixture.run","Inspect source"},
                                      {"double/asset","fixture.run","Open source"},
                                      {"toolbar","fixture.run","Brush","Ctrl+Alt+J","Run one brush"}};
    constexpr SDK::Extension Plugin{.id="fixture", .version="1",
        .commands=Commands, .commandCount=1, .views=Views, .viewCount=2, .placements=Places, .placementCount=4};

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Test(const char* pack, const char* content, const char* scratch)
    {
        namespace fs = std::filesystem;
        fs::create_directories(scratch);
        const auto path = fs::path(scratch) / "palette.scene.json";
        fs::copy_file(fs::path(content) / "grove.scene.json", path, fs::copy_options::overwrite_existing);
        Containers::Vector<Source> projects;
        projects.PushBack({"Grove", {path, pack}, Pipeline::ThreeD});
        Controller app(std::move(projects));
        const auto& palette = app.palette;
        const auto original = app.Snapshot();
        const auto selected = app.Document().Selected();
        Platform::InputFrame input;
        input.focused = true;
        const auto send = [&] { app.Update(input, 1. / 60); input.BeginFrame(); };
        const auto tap = [&](Key key) { input.Set(key, true); input.Set(key, false); send(); };
        const auto type = [&](std::u32string_view query) {
            for (auto c : query) input.Type(c);
            send();
        };
        const auto click = [&](Rect r) {
            input.MoveTo((r.x + r.w / 2) * app.scale, (r.y + r.h / 2) * app.scale);
            tap(Key::MouseLeft);
        };
        const auto button = [&](Action action) {
            const auto it = std::ranges::find(app.controls, action, &Control::action);
            Check(it != app.controls.end() && it->enabled, "Expected an active control");
            const auto b = it->box;
            click({float(b.x), float(b.y), float(b.width), float(b.height)});
        };
        const auto current = [&]() -> const Palette::Match& { return palette.Matches().at(palette.Selected()); };
        const auto open = [&] {
            tap(Key::F1);
            Check(palette.Visible(app) && palette.Query().empty(), "F1 must open a fresh command search");
        };

        for (auto menu : {Action::EditMenu, Action::WindowMenu})
        {
            button(menu);
            int rows{};
            for (const auto& c : app.controls)
            {
                if (!c.popup) continue;
                const auto* command = app.commands.Binding(c.action, c.id);
                Check(command && !command->label.empty() && command->parameters.empty() &&
                      command->actionValue == c.id && app.commands.Reason(app, *command).empty() == c.enabled,
                      "Menu and registry disagree about a command");
                ++rows;
            }
            Check(rows == (menu == Action::WindowMenu ? PanelCount + (app.landscapeTools ? 7 : 5) : 9),
                  "Missing menu binding");
            tap(Key::Escape);
        }
        open();
        type(U"inspector.postProcessing");
        tap(Key::Enter);
        Check(app.post.open && app.Showing(Panel::Inspector), "Palette did not reveal the scene inspector");
        tap(Key::Escape);
        Check(!app.post.open && app.Document().Selected() == selected, "Closing scene settings lost the object selection");
        button(Action::Field);
        tap(Key::F1);
        Check(!palette.Active() && app.Document().Editing(), "Palette interrupted an active inspector edit");
        tap(Key::Escape);
        tap(Key::P);
        input.Set(Key::Control, true);
        tap(Key::P);
        input.Set(Key::Control, false);
        Check(!palette.Active(), "P without both modifiers took input");
        const auto initialGrid = app.grid;
        tap(Key::G);
        Check(app.grid != initialGrid, "Plain navigation shortcut was swallowed");
        tap(Key::G);

        input.Set(Key::Control, true);
        tap(Key::D);
        input.Set(Key::Control, false);
        Check(app.Document().Dirty() && app.Document().CanUndo(), "Create a native history entry");
        open();
        type(U"undo");
        Check(current().reason.empty() && !current().shortcut.empty(), "Discover undo and its shortcut");
        tap(Key::Enter);
        Check(!palette.Active() && !app.Document().Dirty() && app.Snapshot() == original,
              "Palette and native controls did not share undo history");

        open();
        type(U"measure bounds");
        Check(current().id == "example.bounds", "Missing bounds extension");
        tap(Key::Enter);
        Check(!palette.Active() && app.message.contains("\"count\""), "No result from the bounds extension");

        open();
        type(U"edit.find");
        tap(Key::Enter);
        Check(!palette.Active() && app.Searching() == Panel::Tree, "Search did not transfer focus to hierarchy");
        type(U"needle");
        Check(app.Scene().treeFilter == "needle", "Hierarchy did not receive text");
        tap(Key::Escape);
        Check(app.Searching() == Panel::Count && app.Scene().treeFilter.empty(), "Hierarchy search did not close");

        int ran{};
        bool available{};
        const auto extension = [&](Controller&, const Arguments&) -> std::string { ++ran; return "{}"; };
        Check(app.commands.Add({.id="nursery.sapling", .label="Plant sapling", .description="Place a young birch",
            .run=extension, .disabled=[&](const Controller&) -> std::string {
                return available ? "" : "Choose a seed first";
            }, .shortcut="Ctrl+F10"}), "Register extension");
        open();
        Check(std::ranges::all_of(palette.Matches(), [](const auto& m) { return m.reason.empty(); }),
              "Browse contained unavailable commands");
        type(U"SaPlIng nursery");
        Check(palette.Matches().size() == 1 && current().reason == "Choose a seed first", "Disabled reason");
        tap(Key::Enter);
        Check(palette.Active() && !ran, "Disabled command executed");
        available = true;
        send();
        Check(current().reason.empty() && current().shortcut == "Ctrl+F10", "Availability did not refresh");
        input.Set(Key::Control, true);
        tap(Key::A);
        input.Set(Key::Control, false);
        type(U"ctrl f10");
        Check(palette.Query() == "ctrl f10" && current().id == "nursery.sapling", "Shortcut search");
        tap(Key::Enter);
        Check(!palette.Active() && ran == 1, "Keyboard extension dispatch");

        input.Set(Key::Control, true);
        input.Set(Key::Shift, true);
        tap(Key::P);
        input.Set(Key::Control, false);
        input.Set(Key::Shift, false);
        Check(palette.Active(), "Ctrl Shift P did not open the palette");
        type(U"no matches Ω");
        tap(Key::Backspace);
        Check(palette.Query() == "no matches " && palette.Matches().empty(), "UTF-8 backspace");
        tap(Key::Enter);
        tap(Key::F5);
        tap(Key::G);
        Check(palette.Active() && !app.Playing() && app.grid == initialGrid && ran == 1, "Empty results leaked input");
        click(palette.Bounds(app).Clear());
        Check(palette.Query().empty(), "Clear search");
        type(U"young birch");
        Check(current().id == "nursery.sapling", "Description lookup");
        const auto row = palette.Bounds(app).Row(palette.Selected());
        input.MoveTo((row.x + 10) * app.scale, (row.y + 10) * app.scale);
        send();
        Check(palette.Cursor(app) == Platform::Cursor::Hand, "Missing pointer on enabled command");
        click(row);
        Check(!palette.Active() && ran == 2, "Click did not dispatch the extension");

        app.desktop.windows[0].bounds.scale = 1.5f;
        app.Resize(1512, 810);
        button(Action::Palette);
        Check(palette.Active(), "Commands button");
        const auto grid = app.grid;
        type(U"view.grid");
        Check(current().id == "view.grid", "Stable command ID");
        click(palette.Bounds(app).Row(palette.Selected()));
        Check(!palette.Active() && app.grid != grid && app.Document().Selected() == selected, "Grid or click-through");

        open();
        for (int i = 0; i < 13; ++i)
            Check(app.commands.Add({.id="sample.marker" + std::to_string(i), .label="Marker " + std::to_string(i),
                  .description="Show marker", .run=extension}), "Add command while open");
        type(U"sample.marker");
        Check(palette.Matches().size() == 13, "Commands added while open were undiscoverable");
        const auto origin = app.camera.Origin();
        input.wheel = -1;
        send();
        Check(palette.Bounds(app).first && app.camera.Origin() == origin, "Wheel did not stay in palette");
        tap(Key::Down);
        tap(Key::Tab);
        tap(Key::Up);
        Check(palette.Selected() == 4, "Keyboard navigation");
        const auto stale = current().id;
        Check(app.commands.Remove(stale), "Unregister extension");
        click(palette.Bounds(app).Row(palette.Selected()));
        Check(palette.Active() && ran == 2 && current().id != stale, "Removed command activated its neighbor");
        click(palette.Bounds(app).Close());
        Check(!palette.Active(), "Close affordance");
        open();
        click({0,0,10,10});
        Check(!palette.Active(), "Outside click");
        open();
        tap(Key::Escape);
        Check(!palette.Active() && app.Document().Selected() == selected, "Escape leaked out of the palette");
        open();
        input.LoseFocus();
        send();
        Check(!palette.Active() && app.Snapshot() == original && !app.Document().Dirty(), "Focus loss changed scene");

        input.focused = true;
        app.desktop.windows[0].bounds.scale = 1.f;
        app.Resize(1440,900);
        const SDK::Extension* linked[]{&Plugin};
        app.extensions.Attach(app,{},linked);
        app.ui.Attach(app);
        const auto dock = app.desktop.Find("fixture.brush");
        Check(dock != Panel::Count && app.Showing(dock) && app.Showing(Panel::View), "Brush not anchored to inspector");
        const auto marks = app.ui.Paint(app,dock);
        const auto r = app.Area(dock);
        Check(marks.size() == 3 && marks[0].x == r.x && marks[0].u == 46 && marks[1].x == r.x &&
              events.painted && !events.commands, "Canvas clipping or paint mutation");
        Check(app.ui.Paint(app,Panel::View).size() == 3 && events.projected, "Overlay canvas projection");
        auto placed = [&](std::string_view label) {
            for (const auto& c : app.controls)
                if (c.extension && app.ui.buttons.at(c.id).label == label)
                    return Rect{float(c.box.x), float(c.box.y), float(c.box.width), float(c.box.height)};
            throw std::runtime_error("Missing contribution " + std::string(label));
        };
        const auto tool = placed("Brush");
        input.MoveTo(tool.x+4,tool.y+6);
        send();
        app.Update(input,.55);
        Check(app.tip.reason == "Run one brush", "Missing extension hover information");
        click(tool);
        button(Action::EditMenu);
        click(placed("Test"));
        click(placed("Run brush"));
        input.Set(Key::Control,true);
        input.Set(Key::Alt,true);
        tap(Key::J);
        input.Set(Key::Alt,false);
        input.Set(Key::Control,false);
        Check(events.commands == 3 && app.menu == Action::None, "Menus, shortcuts and toolbar did not share the command");
        click(r);
        Check(events.down == 1 && events.up == 1 && !app.PointerCaptured(), "Tap did not close the gesture");
        const auto scene = app.viewport;
        input.MoveTo(float(scene.x+scene.width/2),float(scene.y+scene.height/2));
        input.Set(Key::MouseLeft,true);
        send();
        Check(app.PointerCaptured() && events.down == 2, "Overlay did not capture");
        input.MoveTo(r.x+1,r.y+4);
        send();
        input.LoseCapture();
        send();
        Check(!app.PointerCaptured() && events.cancel == 1 && app.Document().Selected() == selected,
              "Lost capture failed to cancel or selected through an overlay");
        app.Invoke(Action::Tab, UInt64(Panel::Assets));
        const auto it = std::ranges::find(app.controls,Action::Asset,&Control::action);
        Check(it != app.controls.end(), "Missing mesh target");
        const auto mesh = it->id;
        input.MoveTo(float(it->box.x+16),float(it->box.y+13));
        tap(Key::MouseRight);
        Check(app.asset == mesh && app.context.host == app.host &&
              app.context.items.back().command == "fixture.run", "Asset context binding failed");
        tap(Key::Escape);
        tap(Key::MouseLeft);
        tap(Key::MouseLeft);
        Check(events.commands == 4 && app.asset == mesh, "Plugin double-click did not consume the asset action");
        app.ui.Show(app,"fixture.brush","b","sample");
        const auto extra = app.desktop.Find("fixture.brush#b@sample");
        Check(app.Showing(extra) && !app.Showing(dock), "Independent instance lost its tab");
        app.ui.Detach(app);
        app.extensions.Shutdown();
        app.Reflow();
        Check(events.close == 2 && !app.commands.Exposed("fixture.run") &&
              app.ui.Paint(app,extra).front().text == "Extension unavailable", "Stale controls after teardown");
        app.landscapeTools = false;
        app.Invoke(Action::Show,UInt64(Panel::Landscape));
        input.Set(Key::Control,true);
        tap(Key::Digit8);
        Check(!app.Showing(Panel::Landscape), "Disabled landscape tools reopened");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4, "Expected pack, scenes and scratch");
    Test(argv[1], argv[2], argv[3]);
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
