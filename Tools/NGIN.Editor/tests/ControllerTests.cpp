#include "../src/Controller.hpp"

#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Editor;
    using Platform::Key;
    using Platform::InputFrame;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Button(const Controller& app, Action action, UInt64 id = 0) -> Math::Vector2D
    {
        for (const auto& c : app.controls)
            if (c.action == action && c.id == id && c.enabled)
                return Math::Vector2D{c.box.x + c.box.width / 2, c.box.y + c.box.height / 2};
        throw std::runtime_error("Missing enabled control");
    }

    void Gestures(const char* pack, const char* content)
    {
        const auto root = std::filesystem::path(content);
        Containers::Vector<Source> sources;
        sources.PushBack({"Grove", {root / "grove.scene.json",pack}, Pipeline::ThreeD});
        sources.PushBack({"Checker", {root / "quad.scene.json",pack}, Pipeline::TwoD});
        Controller app(std::move(sources));
        InputFrame input;
        input.focused = true;
        const auto send = [&](double dt = 1./60) { app.Update(input, dt); input.BeginFrame(); };
        const auto key = [&](Key k) { input.Set(k,true); input.Set(k,false); send(); };
        const auto move = [&](Math::Vector2D p) { input.MoveTo(float(p.X() * app.scale), float(p.Y() * app.scale)); };
        const auto click = [&](Action action, UInt64 id = 0) {
            move(Button(app, action, id));
            key(Key::MouseLeft);
        };
        const auto doubleClick = [&](Action action, UInt64 id) { click(action,id); click(action,id); };
        const auto drag = [&](UInt64 mesh, Math::Vector2D end) {
            move(Button(app,Action::Asset,mesh));
            input.Set(Key::MouseLeft,true);
            send();
            move(end);
            send();
            input.Set(Key::MouseLeft,false);
            send();
        };
        const auto center = [&] {
            auto v = app.viewport;
            return Math::Vector2D{v.x + v.width/2, v.y + v.height/2};
        };
        const auto right = [&](Action action, UInt64 id) {
            move(Button(app,action,id));
            key(Key::MouseRight);
        };
        const auto& doc = app.Document();
        const auto before = app.camera;
        for (const auto& c : app.controls)
            if (c.action == Action::Undo) move(Math::Vector2D{c.box.x+5,c.box.y+5});
        send();
        send(.44);
        Check(app.tip.label.empty(), "Hover opened before delay");
        send(.02);
        Check(app.tip.label == "Undo" && app.tip.reason == "Nothing to undo" && !app.tip.shortcut.empty(),
              "Disabled tooltip missing action, reason or keys");
        key(Key::Shift);
        Check(app.tip.label.empty(), "Input retained tooltip");

        move(center());
        input.Set(Key::Shift,true);
        input.Set(Key::MouseRight,true);
        send();
        move(center() + Math::Vector2D{20,0});
        send();
        Check(app.camera.yaw != before.yaw && app.camera.focus == before.focus && !app.flying, "Shift orbit");
        input.Set(Key::MouseRight,false);
        input.Set(Key::Shift,false);
        send();
        Check(app.context.host == -1, "Orbit release opened a menu");

        app.Invoke(Action::Float, UInt64(Panel::View));
        const auto floating = app.desktop.HostOf(Panel::View);
        app.UseWindow(floating);
        for (const float scale : {1.f,1.25f,1.5f,2.f})
        {
            app.desktop.windows[floating].bounds.scale = scale;
            app.Resize(900,650);
            move(Button(app,Action::Mode,2));
            send();
            send(.5);
            Check(app.tip.label == "Scale tool" && app.tip.shortcut == "R" && app.inputHost == floating,
                  "Detached scale tooltip or DPI conversion");
        }
        move(center());
        input.Set(Key::MouseRight,true);
        send();
        input.wheel = 100;
        move(Math::Vector2D{-30,50});
        input.Set(Key::W,true);
        input.Set(Key::E,true);
        send();
        Check(app.PointerCaptured() && app.flying && app.flightSpeed == 128 && app.speedHint > 0 &&
              app.tool == Tool::Move && app.camera.distance == before.distance, "Flight capture or wheel clamp");
        input.wheel = -100;
        send();
        Check(app.flightSpeed == .5, "Flight minimum speed");
        input.Set(Key::E,false);
        input.Set(Key::W,false);
        key(Key::Escape);
        Check(!app.PointerCaptured() && !app.flying && app.context.host == -1, "Escape did not release flight");
        input.Set(Key::MouseRight,false);
        send();
        move(center());
        input.Set(Key::MouseRight,true);
        send();
        input.LoseCapture();
        send();
        Check(!app.flying && app.context.host == -1 && !app.PointerCaptured(), "Capture loss opened a menu");
        input.Set(Key::MouseRight,true);
        input.wheel = 2;
        send();
        input.Set(Key::MouseRight,false);
        send();
        Check(app.context.host == -1, "Wheel release opened a menu");
        key(Key::MouseRight);
        Check(app.context.host == floating && !app.context.items.empty(), "Detached viewport context");
        key(Key::Escape);
        doubleClick(Action::Tab,UInt64(Panel::View));
        Check(app.desktop.windows[floating].maximized >= 0, "Double click did not maximize");
        doubleClick(Action::Tab,UInt64(Panel::View));
        Check(app.desktop.windows[floating].maximized < 0, "Double click did not restore");
        app.Invoke(Action::ResetLayout);
        app.camera = before;
        doubleClick(Action::Select,3);
        Check(doc.Selected() == 3 && app.camera.focus != before.focus, "Hierarchy double click did not frame");
        input.Set(Key::Control,true);
        click(Action::Select,2);
        input.Set(Key::Control,false);
        right(Action::Select,3);
        Check(app.selection.Size() == 2 && app.Selected(3) && app.context.host == 0 &&
              app.context.items.size() == 1, "Right click replaced group or exposed a single-object edit");
        key(Key::Escape);
        right(Action::Select,4);
        Check(doc.Selected() == 4 && app.selection.Size() == 1, "Right click did not target row");
        const auto count = app.Snapshot().objects.Size();
        for (const auto& item : app.context.items)
        {
            key(Key::Down);
            if (item.command == "scene.duplicate") break;
        }
        key(Key::Enter);
        Check(app.context.host < 0 && app.Snapshot().objects.Size() == count+1, "Keyboard context action");
        click(Action::Undo);
        Check(!doc.Dirty(), "One context edit needed multiple undos");
        click(Action::Tab,UInt64(Panel::Assets));
        doubleClick(Action::Asset,101);
        Check(app.studio.mesh == 101 && app.studio.page == AssetPage::Mesh && !doc.Dirty(),
              "Double click opened the selected object's mesh instead of the asset");
        key(Key::Escape);
        right(Action::Asset,102);
        Check(app.context.host == 0 && app.asset == 102, "Asset context");
        const auto row = app.context.Row(0);
        move(Math::Vector2D{row.x+10,row.y+10});
        key(Key::MouseLeft);
        Check(app.studio.mesh == 102 && app.context.host == -1, "Pointer context action");
        key(Key::Escape);

        app.camera = before;
        app.snap = true;
        app.groundHeight = [](float x,float z,const Scene::Landscape&) { return .32f + .1f*x - .25f*z; };
        drag(101,center());
        Check(app.Snapshot().objects.Size() == count+1, "Slope placement failed");
        const auto& pose = doc.Find(doc.Selected())->local;
        Check(std::abs(pose(1,3) - app.Ground(float(pose(0,3)),float(pose(2,3)))) < 1e-5,
              "Dropped mesh missed the ground after horizontal snap");
        click(Action::Undo);
        Check(!doc.Dirty(), "Slope drop undo");
        app.landscapeSupported = false;
        app.Invoke(Action::Show,UInt64(Panel::Landscape));
        key(Key::B);
        Check(!app.PaintInScene(), "Unsupported provider accepted painting");
        for (const auto& c : app.controls)
            if (c.action == Action::Surface || c.action == Action::Brush) Check(!c.enabled,"Unsupported brush enabled");

        app.Invoke(Action::Project,1);
        move(center());
        const auto flat = app.camera;
        input.Set(Key::MouseRight,true);
        send();
        move(center() + Math::Vector2D{21,12});
        send();
        input.Set(Key::MouseRight,false);
        send();
        Check(app.context.host == -1 && app.camera.focus != flat.focus && !app.flying, "2D pan changed modes");
        app.Invoke(Action::Tab,UInt64(Panel::Assets));
        app.snap = false;
        const auto at = app.camera.Placement(app.viewport,center());
        drag(101,center());
        const auto& checker = app.Document();
        Check(checker.Dirty() && Math::Distance(checker.Find(checker.Selected())->local.Translation(),at) < 1e-4,
              "2D mesh placement moved off plane");
        app.Invoke(Action::Undo);
    }

    void Test(const char* pack, const char* content, const char* scratch)
    {
        namespace fs = std::filesystem;
        fs::create_directories(scratch);
        const auto edited = fs::path(scratch) / "copy.scene.json";
        fs::copy_file(fs::path(content) / "grove.scene.json", edited, fs::copy_options::overwrite_existing);
        Containers::Vector<Source> sources;
        sources.PushBack({"Grove", {edited, pack}, Pipeline::ThreeD});
        sources.PushBack({"Checker", {fs::path(content) / "quad.scene.json", pack}, Pipeline::TwoD});
        sources.PushBack({"Third", {edited, pack}, Pipeline::ThreeD});
        sources.PushBack({"Fourth", {edited, pack}, Pipeline::ThreeD});
        Controller app(std::move(sources));
        const auto& doc = app.Document();
        InputFrame input;
        input.focused = true;
        const auto send = [&] { app.Update(input, 1. / 60); input.BeginFrame(); };
        const auto key = [&](Key k) { input.Set(k, true); input.Set(k, false); send(); };
        const auto move = [&](Math::Vector2D pixel) { input.MoveTo(float(pixel.X()), float(pixel.Y())); };
        const auto click = [&](Action action, UInt64 id = 0) {
            move(Button(app, action, id));
            key(Key::MouseLeft);
        };
        const auto initialCamera = app.camera;
        app.shaderReloadAvailable = true;
        input.Set(Key::Control, true);
        input.Set(Key::Shift, true);
        key(Key::F5);
        input.Set(Key::Control, false);
        input.Set(Key::Shift, false);
        Check(app.reloadShaders && !app.Playing() &&
              app.commands.Dispatch(app, R"({"command":"editor.history","arguments":{}})", Access::Read, "test")
                  .contains("view.reloadShaders"), "Shader shortcut bypassed command routing");
        app.shaderReloadAvailable = app.reloadShaders = false;
        key(Key::F8);
        Check(!app.previewLit, "Unavailable renderer activated");
        app.previewAvailable = true;
        app.Reflow();
        click(Action::Preview);
        Check(app.previewLit, "Lit scene toggle");
        UInt64 pickId = 2;
        app.previewContext = &pickId;
        app.previewPick = [](void* context, const PreviewRay& ray, PreviewHit& hit) noexcept {
            const auto [x,y,z] = ray.direction;
            hit.object = *static_cast<UInt64*>(context);
            hit.tree = 22;
            return std::abs(x*x+y*y+z*z - 1) < 1e-8;
        };
        const auto corner = Math::Vector2D{app.viewport.x + 2, app.viewport.y + 2};
        Check(app.Pick(corner) == 2 && app.previewHit.tree == 22, "Provider pick or normalized ray");
        pickId = 998;
        Check(!app.Pick(corner) && !app.previewHit.tree, "Stale provider object accepted");
        app.Invoke(Action::Overlay, UInt64(PreviewView::Materials));
        Check(app.previewLit && app.previewView == PreviewView::Materials, "Provider inspection switched pipelines");
        Check(!app.commands.Run(app, "view.gi.surface"), "Enabled GI on an ordinary preview");
        app.streamExtent = {512, 512};
        Check(!app.commands.Run(app, "view.gi.surface"), "Enabled GI without provider support");
        app.supportsStreamLighting = true;
        Check(app.commands.Run(app, "view.gi.surface") && app.previewLighting == PreviewLighting::Surface &&
              app.previewView == PreviewView::Lit && !doc.Dirty(), "GI mode did not reveal the lit image");
        Check(app.commands.Run(app, "view.gi.ambient") && app.previewLighting == PreviewLighting::Ambient,
              "Ambient preview was not restored");
        app.supportsStreamLighting = false;
        app.streamExtent = {};
        key(Key::F8);
        Check(!app.previewLit && !app.previewContext && !app.previewPick, "Preview shortcut");
        move(Math::Vector2D{600,430});
        input.Set(Key::MouseRight, true);
        input.Set(Key::W, true);
        input.Set(Key::E, true);
        input.wheel = 2;
        send();
        Check(app.NeedsContinuousFrames() && app.flying && app.flightSpeed == 16 &&
              std::abs(Math::Distance(initialCamera.Origin(), app.camera.Origin()) - 16. / 60) < 1e-8 &&
              app.tool == Tool::Move, "Flight speed or shortcut collision");
        input.LoseFocus();
        send();
        Check(!app.flying && !app.NeedsContinuousFrames() && !doc.Dirty(), "Flying persisted when focus was lost");
        input.focused = true;
        app.camera = initialCamera;
#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
        app.Invoke(Action::Show, UInt64(Panel::Landscape));
        click(Action::Brush, 3);
        const auto center = Button(app, Action::Surface);
        move(center);
        input.Set(Key::MouseLeft, true);
        send();
        move(center + Math::Vector2D{100, 0});
        send();
        Check(app.SurfacePreview().strokes.Size() > 5 && !doc.Dirty(), "Drag preview mutated the document");
        input.Set(Key::MouseLeft, false);
        send();
        Check(doc.Document().landscape.Sample(0,0).exclude && doc.Document().landscape.Sample(17,0).exclude,
              "Cross-cell drag did not fill intermediate scatter samples");
        click(Action::Undo);
        Check(!doc.Dirty() && !doc.Document().landscape.strokes.Size(), "Drag must undo in one step");
        click(Action::Brush, 4);
        click(Action::Strength, 1);
        click(Action::Surface);
        Check(doc.Document().landscape.Sample(0, 0).biome == Scene::Biome::Spruce, "Biome stamp");
        click(Action::Brush, 5);
        click(Action::Strength, 1);
        click(Action::Radius, 1);
        click(Action::Surface);
        const auto planted = doc.Document().landscape.trees[0];
        Check(planted.species == Scene::Tree::Birch && planted.scale == 1.25f, "Tree species or scale");
        click(Action::Brush, 6);
        move(center);
        input.Set(Key::MouseLeft, true);
        send();
        move(center + Math::Vector2D{50, 0});
        send();
        input.Set(Key::MouseLeft, false);
        send();
        const auto& trees = doc.Document().landscape.trees;
        Check(trees.Size() == 1 && trees[0].x > 5 && trees[0].id == planted.id, "Tree drag changed identity");
        click(Action::Brush, 7);
        move(center + Math::Vector2D{50, 0});
        key(Key::MouseLeft);
        Check(!doc.Document().landscape.trees.Size(), "Tree eraser");
        click(Action::Undo);
        click(Action::Undo);
        Check(doc.Document().landscape.trees[0] == planted, "Tree move undo");
        click(Action::Undo);
        click(Action::Undo);
        Check(!doc.Dirty(), "Tree and biome history");
        const auto plan = [&](WorldTools::Button button) { click(Action::WorldTool, UInt64(button)); };
        plan(WorldTools::Button::Open);
        plan(WorldTools::Button::Road);
        const auto origin = Button(app,Action::Surface);
        for (auto offset : {-55.,0.,55.})
        {
            move(origin + Math::Vector2D{offset,0});
            key(Key::MouseLeft);
        }
        Check(app.land.plan.draft && !doc.Dirty() && app.SurfacePreview().world.routes[0].points.Size() == 3,
              "Road sketch failed to collect three anchors");
        move(origin);
        input.Set(Key::MouseLeft,true); send();
        move(origin + Math::Vector2D{0,32}); send();
        input.Set(Key::MouseLeft,false); send();
        const auto path = app.SurfacePreview().world.routes[0];
        Check(path.points.Size() == 3 && path.points[1].z > 3, "Anchor drag appended an extra point");
        plan(WorldTools::Button::Before);
        Check(!app.SurfacePreview().world.id, "Before view did not restore committed world");
        plan(WorldTools::Button::Before);
        plan(WorldTools::Button::Apply);
        Check(doc.Document().landscape.world.routes[0] == path && doc.Dirty(), "World draft failed to commit");
        click(Action::Undo);
        Check(!doc.Dirty() && !doc.Document().landscape.world.id, "Road edit must undo in one step");
        plan(WorldTools::Button::Habitat);
        click(Action::Surface);
        plan(WorldTools::Button::Rules);
        plan(WorldTools::Button::Kind);
        Check(app.SurfacePreview().world.zones[0].rules.Size() > 0, "Rule graph not connected to selected habitat");
        plan(WorldTools::Button::Change);
        const auto& nodes = app.SurfacePreview().world.zones[0].rules;
        Check(nodes[nodes.Size()-1].op == Scene::RuleOp::Smoothstep, "Compatible rule replacement failed");
        key(Key::Escape);
        Check(!app.land.plan.draft && !doc.Dirty() && doc.CanRedo(), "Cancelled habitat damaged history");
        plan(WorldTools::Button::Classic);
        move(center + Math::Vector2D{60,0});
        input.wheel = 1;
        send();
        Check(app.land.center.X() > 5 && app.land.extent == 32, "Cursor-anchored map zoom");
        const auto zoomed = app.land.center;
        input.Set(Key::MouseMiddle, true);
        send();
        move(center);
        send();
        input.Set(Key::MouseMiddle, false);
        send();
        Check(app.land.center.X() > zoomed.X(), "Map pan");
        app.groundHeight = [](float x, float z, const Scene::Landscape& land) {
            return 3.f + land.Sample(x, z).raise;
        };
        input.Set(Key::Control, true);
        key(Key::MouseLeft);
        input.Set(Key::Control, false);
        Check(Math::Distance(app.camera.focus, Math::Vector3D{app.land.center.X(), 3, 0}) < .001,
              "Jump to map point failed to sample terrain");
        click(Action::Brush, 0);
        click(Action::Strength, 1);
        key(Key::B);
        const auto view = app.viewport;
        const auto aim = Math::Vector2D{view.x+.5*view.width,view.y+.5*view.height};
        const auto point = app.TerrainHit(aim);
        Check(app.PaintInScene() && point && Math::Distance(*point, app.land.center) < .001,
              "Viewport hit missed provider terrain");
        move(aim);
        input.Set(Key::MouseLeft, true);
        send();
        send();
        Check(app.SurfacePreview().strokes.Size() == 1 && !doc.Dirty(), "Stationary pen repeated stamp");
        key(Key::Escape);
        input.Set(Key::MouseLeft, false);
        send();
        Check(!doc.Dirty() && !app.SurfacePreview().strokes.Size(), "Canceled terrain stroke committed");
        key(Key::MouseLeft);
        Check(doc.Dirty() && std::abs(app.Ground(F32(point->X()), F32(point->Y())) - 3.5f) < .001f,
              "Direct scene brush changed the wrong height");
        click(Action::Undo);
        key(Key::B);
        click(Action::MapCamera);
        Check(!app.PaintInScene() && std::abs(app.land.center.Y()-app.camera.Origin().Z()) < .001, "Follow eye");
        click(Action::MapOrigin);
        Check(app.land.center == Math::Vector2D{} && app.land.extent == 64, "Restore map origin");
        app.groundHeight = nullptr;
        app.camera = initialCamera;
        click(Action::Angle, 1);
        Check(app.camera.fov > initialCamera.fov, "Vertical field of view");
        click(Action::Wind, 1);
        Check(doc.Document().landscape.wind == 1.25f, "Set wind");
        click(Action::AddKey);
        click(Action::Timeline);
        const auto eye = app.camera.Origin();
        app.camera.focus += Math::Vector3D{5, 0, 0};
        click(Action::AddKey);
        const auto docked = app.desktop.Save();
        app.Invoke(Action::Float, UInt64(Panel::View));
        Check(app.desktop.HostOf(Panel::View) == 1, "Detach scene during camera preview");
        click(Action::Route);
        for (int i = 0; i < 150; ++i)
        {
            Check(app.NeedsContinuousFrames(), "Idle desktop throttled the camera preview");
            send();
            app.UseWindow(1);
            Check(app.viewport.width && app.NeedsContinuousFrames(), "Detached scene lost playback");
            app.UseWindow(0);
        }
        Check(std::abs(app.camera.Origin().X() - eye.X() - 2.5) < .02, "Camera track playback");
        click(Action::Route);
        Check(!app.NeedsContinuousFrames(), "Paused camera prevented idle throttling");
        click(Action::Route);
        for (int i = 0; i < 150; ++i) send();
        Check(!app.NeedsContinuousFrames() && std::abs(app.camera.Origin().X() - eye.X() - 5) < .02,
              "End of track did not return the desktop to idle");
        Check(app.desktop.Restore(docked), "Restore scene layout after playback");
        app.UseWindow(0);
        click(Action::Undo);
        click(Action::Undo);
        click(Action::Undo);
        Check(!doc.Dirty() && !doc.Document().landscape.camera.Size(), "Wind and track undo");
        app.camera = initialCamera;
        app.Invoke(Action::Hide, UInt64(Panel::Landscape));
#endif
        app.sources.PushBack({"Fifth", {edited, pack}, Pipeline::ThreeD});
        app.sources.PushBack({"Sixth", {edited, pack}, Pipeline::ThreeD});
        move(Button(app, Action::Project, 1));
        input.wheel = -1;
        send();
        Check(app.projectScroll == 1 && app.scroll == 0 && Button(app, Action::Project, 3).Y() < app.height - 25,
              "Long project list did not scroll independently");
        input.wheel = 1;
        send();
        click(Action::Select, 1);
        Check(doc.Selected() == 1 && !doc.Dirty(), "Selecting the root changed the scene");
        const auto observed = Serialization::JSON::Parse(app.commands.Dispatch(app,
            R"({"command":"editor.state","arguments":{}})", Access::Read, "test"));
        const auto state = *observed->Root().TryObject();
        const auto request = std::format(
            R"({{"command":"scene.edit.apply","document":{},"revision":{},"requestId":"from-idle",)"
            R"("arguments":{{"edits":[{{"id":"1","translate":[1,0,0]}}]}}}})",
            Quote(*state.Find("document")->TryString()), Quote(*state.Find("revision")->TryString()));
        const auto start = app.Snapshot();
        const auto handle = app.camera.Handles(app.viewport, app.Pivot())[0];
        move(handle.end);
        input.Set(Key::MouseLeft, true);
        send();
        for (int i = 1; i <= 5; ++i)
        {
            move(handle.end + (handle.end - handle.start) * (i * .06));
            send();
        }
        Check(doc.Editing() && doc.Dirty() && app.Snapshot() != start, "Root gizmo failed to preview descendants");
        const auto dragged = app.Snapshot();
        const auto reject = app.commands.Dispatch(app, request, Access::Edit, "test");
        Check((reject.contains("\"conflict\"") || reject.contains("\"unavailable\"")) &&
              doc.Editing() && app.Snapshot() == dragged && doc.Dirty(), "Remote edit interrupted a local drag");
        input.Set(Key::MouseLeft, false);
        send();
        const auto moved = app.Snapshot();
        Check(doc.Dirty() && !doc.Editing(), "Drag did not commit");
        Check(app.commands.Dispatch(app, request, Access::Edit, "test").contains("\"conflict\"") &&
              app.Snapshot() == moved, "Stale edit overwrote a released drag");
        click(Action::Undo);
        Check(app.Snapshot() == start && !doc.CanUndo(), "Drag created multiple commands");
        click(Action::Redo);
        Check(app.Snapshot() == moved, "Redo lost the transform");
        click(Action::Save);
        Check(!doc.Dirty(), "Save did not establish a clean version");
        click(Action::Reload);
        Check(app.Snapshot() == moved && !app.Document().CanUndo(), "Reopen did not restore saved scene");

        click(Action::Field, 0);
        key(Key::Minus);
        key(Key::Digit1);
        key(Key::Period);
        key(Key::Digit2);
        key(Key::Digit5);
        const auto beforeCommit = std::chrono::steady_clock::now();
        key(Key::Enter);
        Check(app.Document().Find(2)->local(0, 3) == -1.25, "Typed position");
        const auto committed = app.LastTransformCommit();
        Check(committed >= beforeCommit && committed <= std::chrono::steady_clock::now(), "Missing transform commit time");
        click(Action::Undo);
        Check(app.LastTransformCommit() == committed, "Undo impersonated a property commit");
        Check(app.Snapshot() == moved, "Undo after reopen");
        click(Action::Field, 12);
        key(Key::Digit2);
        key(Key::Enter);
        Check(app.ActiveField() == 12 && app.Snapshot() == moved, "Invalid tint escaped preview validation");
        key(Key::Delete);
        key(Key::Period);
        key(Key::Digit5);
        key(Key::Tab);
        Check(app.ActiveField() == 13 && app.Snapshot().objects[0].tint.channels[0] == .5f, "Tint edit and tab");
        key(Key::Escape);
        key(Key::F5);
        Check(app.Snapshot().objects[0].tint.channels[0] == .5f, "Play lost material override");
        key(Key::F5);
        click(Action::Undo);
        Check(app.Snapshot() == moved, "Undo material override");
        click(Action::Tint);
        click(Action::Hue);
        Check(app.Snapshot() == moved && std::abs(app.tintPicker.hue - .5f) < .02f,
              "Changing hue at zero saturation affected the document");
        const auto square = Button(app, Action::Saturation);
        move(square);
        input.Set(Key::MouseLeft, true);
        send();
        const auto color = app.Snapshot().objects[0].tint.channels;
        Check(app.Document().Editing() && std::abs(color[0] - .25f) < .02f &&
              std::abs(color[1] - .5f) < .02f && std::abs(color[2] - .5f) < .02f,
              "Hue and saturation failed to preview cyan");
        move(square + Math::Vector2D{30, 20});
        send();
        input.Set(Key::MouseLeft, false);
        send();
        const auto tinted = app.Snapshot();
        click(Action::Opacity);
        Check(std::abs(app.Snapshot().objects[0].tint.channels[3] - .5f) < .01f, "Opacity click");
        click(Action::Undo);
        Check(app.Snapshot() == tinted, "Opacity undo");
        move(Button(app, Action::Hue));
        input.Set(Key::MouseLeft, true);
        send();
        move(square + Math::Vector2D{0,-300});
        send();
        key(Key::Escape);
        input.Set(Key::MouseLeft, false);
        send();
        Check(app.Snapshot() == tinted && !app.Document().Editing(), "Picker cancel");
        click(Action::Undo);
        Check(app.Snapshot() == moved, "Color drag created multiple commands");
        click(Action::Tint);
        click(Action::Field, 3);
        key(Key::Digit9);
        key(Key::Digit0);
        key(Key::Enter);
        Check(app.Snapshot() != moved, "Typed rotation");
        click(Action::Field, 6);
        key(Key::Digit2);
        key(Key::Enter);
        Check(std::abs(app.Properties().values[6] - 2.) < 1e-8, "Scale field");
        const auto beforePlay = app.Snapshot();
        const auto camera = app.camera;
        key(Key::Escape);
        key(Key::F5);
        Check(app.Playing() && !app.Document().Selected(), "Play required a selection");
        const auto generation = app.Generation();
        const auto activePlay = app.Snapshot();
        const auto originalPack = app.sources[0].files.pack;
        app.sources[0].files.pack = edited;
        app.Invoke(Action::ReloadAssets);
        Check(app.Generation() == generation && !app.message.empty() && app.Scene().pack.Mesh({102}) &&
              app.Playing() && app.Document().Dirty(), "Failed reimport displaced working play state");
        app.sources[0].files.pack = originalPack;
        app.Invoke(Action::ReloadAssets);
        Check(app.Generation() == generation + 1, "Hot reload did not rebind the pack");
        Check(app.Playing() && app.Document().Dirty(), "Hot reload displaced unsaved play state");
        Check(app.Snapshot() == activePlay, "Hot reload displaced the active tick");
        app.Invoke(Action::Reimport);
        Check(app.Generation() == generation + 1 && app.message.contains("No asset sources"),
              "Bare pack enabled source reimport");
        auto& files = app.sources[0].files;
        files.boundary = fs::absolute(scratch);
        for (auto relative : {"tree.asset.json", "checker.asset.json", "quad.asset.json", "palette.asset.json"})
        {
            files.assetInputs.PushBack(fs::path(relative));
            fs::copy_file(fs::path(content) / relative, files.boundary / relative, fs::copy_options::overwrite_existing);
        }
        const auto palette = files.boundary / "palette.asset.json";
        const auto revision = app.Scene().pack.Mesh({102})->revision;
        std::ofstream(palette) << R"({"version":1,"id":202,"kind":"rgba8","width":1,"height":1,"rgba8":[7,8,9,255]})";
        input.Set(Key::Control, true);
        input.Set(Key::Shift, true);
        key(Key::R);
        input.Set(Key::Control, false);
        input.Set(Key::Shift, false);
        Check(app.message.contains("In memory only") && app.message.contains("2 reused") &&
              app.Generation() == generation + 2 && app.Scene().pack.Texture({202})->width == 1 &&
              app.Scene().MeshName(102).starts_with("tree") && app.Scene().pack.Mesh({102})->revision != revision,
              "Source preview failed to refresh dependent mesh");
        std::ofstream(palette) << "{bad";
        app.Invoke(Action::Reimport);
        Check(app.Generation() == generation + 2 && app.Scene().imported.Size() == 4 &&
              app.Scene().pack.Texture({202})->width == 1 && app.message.contains("Invalid JSON"),
              "Broken source displaced last good assets");
        files.assetInputs[0] = files.pack;
        app.Invoke(Action::Reimport);
        Check(app.message.contains("outside the project") && app.Generation() == generation + 2,
              "Source preview accepted input outside the project");
        files.assetInputs.Clear();
        app.Invoke(Action::ReloadAssets);
        Check(app.Snapshot() == activePlay && app.Document().Dirty() && app.Playing() &&
              !app.Scene().imported.Size() && app.Scene().pack.Mesh({102})->revision == revision,
              "In-memory import altered disk pack, scene edits or play state");
        input.Set(Key::Right, true);
        key(Key::G);
        input.Set(Key::Right, false);
        move(Math::Vector2D{600, 400});
        input.wheel = 2;
        send();
        Check(!app.grid && app.camera.distance != camera.distance && app.Snapshot().objects[0].current !=
              beforePlay.objects[0].current, "Play without a selection did not control the first mesh");
        key(Key::Escape);
        Check(!app.Playing() && !app.Document().Selected() && app.grid && app.camera.distance == camera.distance &&
              app.Snapshot() == beforePlay, "Stop leaked viewport state");
        struct Session
        {
            unsigned starts{}, stops{}, jumps{};
            float elapsed{};
            bool fail{};
        } session;
        app.previewContext = &session;
        app.previewPlay = [](void* context, PreviewStep& step) noexcept -> const char* {
            auto& game = *static_cast<Session*>(context);
            if (step.begin) ++game.starts;
            if (!step.document || step.document->objects.Size() == 0) return "Missing live scene";
            if (game.fail) return "Unavailable player";
            if (step.input.Pressed(Key::Space)) ++game.jumps;
            game.elapsed += step.elapsed;
            step.eye = {1,2,3};
            step.forward = {0,0,-1};
            step.fov = .75f;
            return nullptr;
        };
        app.previewStop = [](void* context) noexcept { ++static_cast<Session*>(context)->stops; };
        key(Key::F5);
        key(Key::Space);
        key(Key::G);
        Check(session.starts == 1 && session.jumps == 1 && app.Playing() && !app.paused && app.grid &&
              app.camera.fov == .75 && app.camera.Origin() == Math::Vector3D{1,2,3}, "Project input or camera");
        key(Key::F7);
        const auto elapsed = session.elapsed;
        key(Key::Space);
        Check(app.paused && elapsed == session.elapsed && session.jumps == 1, "Paused project received game input");
        key(Key::F6);
        Check(std::abs(session.elapsed - elapsed - 1./60) < 1e-6, "Project step elapsed");
        key(Key::Escape);
        Check(session.stops == 1 && !app.Playing() && app.camera.fov == camera.fov &&
              app.Snapshot() == beforePlay, "Project stop did not restore editor state");
        session.fail = true;
        app.Invoke(Action::Play);
        Check(!app.Playing() && session.stops == 2 && app.message.contains("Unavailable player"),
              "Failed project start leaked a session");
        app.previewContext = nullptr;
        app.previewPlay = nullptr;
        app.previewStop = nullptr;
        click(Action::Select, 2);
        click(Action::Play);
        input.Set(Key::Right, true);
        send();
        input.Set(Key::Right, false);
        click(Action::Pause);
        const auto pose = app.Properties().values[0];
        Check(pose != app.Document().Find(2)->local(0,3), "Live pose not inspected");
        click(Action::Select, 1);
        input.Set(Key::Up, true);
        key(Key::F6);
        input.Set(Key::Up, false);
        click(Action::Select, 2);
        click(Action::KeepPose);
        Check(!app.Playing() && app.Document().Find(2)->local(0,3) == pose && app.Document().Selected() == 2,
              "Keep pose lost selected local pose");
        click(Action::Undo);
        Check(app.Snapshot() == beforePlay, "Keep pose retained another object or broke undo");
        for (int i = 0; i < 12; ++i)
        {
            click(Action::Play);
            Check(app.Playing() && app.Snapshot() == beforePlay, "Play did not clone current edits");
            input.Set(Key::Right, true);
            send();
            Check(app.Snapshot().objects[0].current != beforePlay.objects[0].current, "Play motion missing");
            click(Action::Pause);
            const auto tick = app.Snapshot().tick;
            send();
            Check(app.Snapshot().tick == tick, "Play pause");
            key(Key::F6);
            Check(app.Snapshot().tick == tick + 1, "Play step");
            input.Set(Key::Right, false);
            click(Action::Play);
            Check(!app.Playing() && app.Snapshot() == beforePlay && app.Document().Dirty(), "Play leaked changes");
        }
        move(Button(app, Action::Field, 0));
        input.Set(Key::MouseLeft, true);
        send();
        input.MoveTo(input.mouseX + 80, input.mouseY);
        send();
        input.LoseFocus();
        send();
        input.focused = true;
        Check(!app.Document().Editing() && app.Snapshot() == beforePlay, "Focus loss did not roll back scrub");

        input.quit = true;
        send();
        input.quit = false;
        Check(!app.quit && app.Prompt(), "Unconfirmed close lost work");
        click(Action::Cancel);
        Check(!app.quit && !app.Prompt() && app.Snapshot() == beforePlay, "Cancel discarded edits");
        click(Action::Project, 1);
        Check(app.Prompt(), "Project change lost edits");
        click(Action::Discard);
        Check(app.active == 1 && app.camera.orthographic && !app.Document().Dirty(), "2D switch");
        app.Invoke(Action::Asset, 101);
        key(Key::B);
        Check(app.tileBrush && !app.PaintInScene(), "2D brush shortcut");
        const auto stroke = [&](bool cancel) {
            const auto v = app.viewport;
            move(Math::Vector2D{v.x + v.width * .08, v.y + v.height * .12});
            input.Set(Key::MouseLeft, true);
            send();
            move(Math::Vector2D{v.x + v.width * .92, v.y + v.height * .12});
            send();
            Check(app.tiles.Size() >= 2, "Tile stroke skipped cells");
            if (cancel) key(Key::Escape);
            input.Set(Key::MouseLeft, false);
            send();
        };
        stroke(true);
        Check(!app.Document().Dirty() && !app.tiles.Size(), "Tile stroke did not cancel");
        stroke(false);
        const auto count = app.Snapshot().objects.Size();
        Check(count > 1, "No tiles painted");
        input.Set(Key::Shift, true);
        stroke(false);
        input.Set(Key::Shift, false);
        Check(app.Snapshot().objects.Size() == 1, "Shift did not erase tiles");
        click(Action::Undo);
        Check(app.Snapshot().objects.Size() == count, "Tile eraser fragmented history");
        click(Action::Undo);
        Check(!app.Document().Dirty(), "Tile paint history");
        click(Action::Project, 0);
        Check(app.Snapshot() == moved, "Discard modified the file");
        click(Action::Reset);
        if (!app.Document().Dirty())
        {
            click(Action::Field, 0);
            key(Key::Digit1);
            key(Key::Enter);
        }
        const auto reset = app.Document().Find(2)->local;
        click(Action::Project, 1);
        click(Action::SaveFirst);
        click(Action::Project, 0);
        Check(app.Document().Find(2)->local == reset, "Save before switching failed");
        click(Action::Field, 0);
        key(Key::Digit3);
        input.quit = true;
        send();
        input.quit = false;
        Check(app.Prompt() && app.Document().Find(2)->local(0, 3) == 3., "Close discarded pending numeric input");
        click(Action::Cancel);
        input.Set(Key::Control, true);
        key(Key::Z);
        input.Set(Key::Control, false);
        Check(!app.Document().Dirty(), "Undo did not return to the saved revision");

        const auto saved = app.Snapshot();
        click(Action::Fold, 1);
        Check(app.Scene().visibleRows.Size() == 1, "Collapsed parent still shows children");
        input.Set(Key::Control, true);
        key(Key::F);
        input.Set(Key::Control, false);
        for (auto c : std::u32string_view{U"PiNe"}) input.Type(c);
        key(Key::Enter);
        Check(app.Scene().visibleRows.Size() == 3 && app.Document().Selected() == 2,
              "Find did not select a matching hidden descendant");
        click(Action::ClearFind, UInt64(Panel::Tree));
        Check(app.Scene().visibleRows.Size() == 1 && !app.Document().Dirty(), "Search lost disclosure state");
        click(Action::Fold, 1);
        click(Action::Select, 2);
        click(Action::EditMenu);
        click(Action::Instantiate);
        const auto linked = app.Document().Selected();
        Check(linked && linked != 2 && app.Scene().prefabRoot == linked && app.Scene().prefabSource == 2,
              "Prefab commands did not populate inspector");
        click(Action::SourceObject);
        Check(app.Document().Selected() == 2 && !app.Scene().prefabRoot, "Follow original source");
        click(Action::Select, linked);
        click(Action::RefreshLink);
        click(Action::Unlink);
        Check(!app.Scene().prefabRoot && app.Document().Find(linked), "Unlink removed object");
        click(Action::Undo);
        Check(app.Scene().prefabRoot == linked, "Undo unlink did not restore inspector");
        click(Action::Undo);
        Check(!app.Document().Dirty() && app.Snapshot() == saved && !app.Scene().prefabRoot, "Undo linked copy");
        click(Action::Create);
        const auto created = app.Document().Selected();
        key(Key::F2);
        for (auto c : std::u32string_view{U"Ås 8"}) input.Type(c);
        key(Key::Enter);
        Check(app.Document().Find(created)->Name() == "Ås 8", "Native text edit lost characters");
        click(Action::Find, UInt64(Panel::Tree));
        input.Type(U'Å');
        send();
        Check(app.Scene().visibleRows.Size() == 1, "Search lost UTF-8 input");
        key(Key::Backspace);
        key(Key::Escape);
        Check(app.Scene().visibleRows.Size() == app.Scene().rows.Size(), "Escape retained the filter");
        click(Action::Duplicate);
        const auto copy = app.Document().Selected();
        Check(copy != created && app.Document().Find(copy), "Duplicate reused a stable ID");
        click(Action::Delete);
        Check(!app.Document().Find(copy), "Deleted object still in hierarchy");
        while (app.Document().CanUndo()) click(Action::Undo);
        Check(!app.Document().Dirty() && app.Snapshot() == saved && !app.Document().Find(created), "Structure undo");

        const auto drag = [&](Action action, UInt64 id, Math::Vector2D end) {
            move(Button(app, action, id));
            input.Set(Key::MouseLeft, true);
            send();
            move(end);
            send();
            input.Set(Key::MouseLeft, false);
            send();
        };
        drag(Action::Select, 4, Button(app, Action::Select, 3));
        Check(app.Document().Find(4)->parent == 3, "Tree drop");
        click(Action::Undo);
        click(Action::Tab, UInt64(Panel::Assets));
        click(Action::Find, UInt64(Panel::Assets));
        for (auto c : std::u32string_view{U"102"}) input.Type(c);
        key(Key::Enter);
        Check(app.Scene().visibleMeshes.Size() == 1 && app.asset == 102 &&
              app.Scene().visibleRows.Size() == app.Scene().rows.Size(), "Asset search changed the hierarchy");
        click(Action::ClearFind, UInt64(Panel::Assets));
        const auto browseCamera = app.camera;
        const auto previous = app.Document().Selected();
        Check(app.Scene().meshUses.Get(102) == 3, "Asset references");
        click(Action::AssetUse, 102);
        const auto reference = app.Document().Selected();
        click(Action::AssetUse, 102);
        Check(reference != previous && reference != app.Document().Selected() && !app.Document().Dirty(),
              "Browse matching mesh instances without editing");
        app.camera = browseCamera;
        drag(Action::Asset, 101, Button(app, Action::Select, 2));
        Check(app.Document().Find(2)->mesh.value == 101 && app.Snapshot().objects.Size() == 3 &&
              app.Scene().meshUses.Get(101) == 1 && app.Scene().meshUses.Get(102) == 2,
              "Drop asset onto a hierarchy object");
        click(Action::Undo);
        drag(Action::Asset, 102, Math::Vector2D{600,430});
        Check(app.Snapshot().objects.Size() == 4 && app.Document().Selected(), "Place cooked mesh by drag");
        click(Action::Undo);
        click(Action::Select, 2);
        input.Set(Key::Control, true);
        click(Action::Select, 3);
        input.Set(Key::Control, false);
        Check(app.selection.Size() == 2, "Ctrl-click selection");
        for (auto mode : {Tool::Scale, Tool::Rotate, Tool::Move})
        {
            click(Action::Mode, UInt64(mode));
            const auto center = *app.camera.Project(app.viewport, app.Pivot());
            const auto from = mode == Tool::Rotate ? (*app.camera.Ring(app.viewport, app.Pivot(), Axis::Z))[8] :
                                                    app.camera.Handles(app.viewport, app.Pivot())[0].end;
            move(from);
            input.Set(Key::MouseLeft, true);
            send();
            move(mode == Tool::Rotate ? center + Math::Vector2D{0,-70} : from + Math::Vector2D{33,0});
            send();
            input.Set(Key::MouseLeft, false);
            send();
            Check(app.Snapshot().objects[0].current != saved.objects[0].current &&
                  app.Snapshot().objects[1].current != saved.objects[1].current, "Group gizmo edit");
            click(Action::Undo);
            Check(app.Snapshot() == saved && !app.Document().Dirty(), "Group edit undo");
        }
        const auto treeTab = UInt64(Panel::Tree);
        const auto pane = app.Area(Panel::Inspector);
        drag(Action::Tab, treeTab, Math::Vector2D{pane.x + pane.w / 2, pane.y + pane.h / 2});
        Check(app.desktop.GroupOf(Panel::Tree) == app.desktop.GroupOf(Panel::Inspector), "Tab merge");
        drag(Action::Tab, treeTab, Math::Vector2D{-500, 300});
        const auto floating = app.desktop.HostOf(Panel::Tree);
        Check(floating > 0, "Drag outside did not float the tree");
        const auto main = app.desktop.windows[0].bounds, detached = app.desktop.windows[floating].bounds;
        app.UseWindow(floating);
        drag(Action::Tab, treeTab, Math::Vector2D{double(main.x - detached.x + 425), double(main.y - detached.y + 410)});
        Check(app.desktop.HostOf(Panel::Tree) == 0 && app.desktop.windows[floating].root < 0, "Cross-window drop");
        app.UseWindow(0);
        click(Action::WindowMenu);
        click(Action::ResetLayout);
        Check(app.Area(Panel::Inspector).w > 0 && app.Area(Panel::View).w > 0 && app.Snapshot() == saved,
              "Layout reset changed the document");
        app.layoutBookmark = fs::path(scratch) / "my.layout";
        app.Invoke(Action::Float, UInt64(Panel::Assets));
        const auto bookmarked = app.desktop.Save();
        click(Action::WindowMenu);
        click(Action::SaveLayout);
        Check(app.bookmarkAvailable && fs::is_regular_file(app.layoutBookmark), "Layout bookmark save");
        input.Set(Key::Control, true);
        key(Key::Digit8);
        Check(bool(app.Area(Panel::Landscape).w) == app.landscapeTools && app.Area(Panel::View).w,
              "Terrain shortcut did not match available workspace");
        key(Key::Digit9);
        input.Set(Key::Control, false);
        Check(app.Area(Panel::Details).w && app.Area(Panel::Assets).w, "Render layout shortcut");
        app.Invoke(Action::Maximize, UInt64(Panel::Assets));
        Check(app.AssetRowHeight() > 56 && !app.Showing(Panel::Details), "Expanded asset view or hidden inspection");
        app.Invoke(Action::Maximize, UInt64(Panel::Assets));
        Check(app.Showing(Panel::Details), "Details visibility after restoring layout");
        click(Action::WindowMenu);
        click(Action::RecallLayout);
        Check(app.replaceWindows && app.desktop.Save() == bookmarked && !app.Document().Dirty(),
              "Recall lost floating windows or changed scene state");
        fs::copy_file(edited, app.layoutBookmark, fs::copy_options::overwrite_existing);
        app.Invoke(Action::RecallLayout);
        Check(app.desktop.Save() == bookmarked && app.message.starts_with("Cannot read"),
              "Invalid layout bookmark replaced the current workspace");
        const auto other = fs::path(scratch) / "links.scene.json";
        std::ofstream(other) << R"({"version":1,"objects":[{"id":2,"mesh":102}]})";
        app.sources[2].files.scene = other;
        app.Invoke(Action::Select, 2);
        click(Action::EditMenu);
        click(Action::CopySource);
        app.Invoke(Action::Project, 2);
        click(Action::EditMenu);
        click(Action::PasteLink);
        Check(app.Document().Dirty() && app.Scene().prefabProject == "Grove" && app.Scene().prefabSource == 2,
              "Cross-project link did not resolve");
        app.Invoke(Action::SourceObject);
        Check(app.Prompt() && app.active == 2, "Source navigation skipped save guard");
        click(Action::SaveFirst);
        Check(app.active == 0 && app.Document().Selected() == 2, "Source navigation opened wrong object");
        app.Invoke(Action::Project, 2);
        app.Invoke(Action::Select, app.Document().Document().objects[1].id);
        app.Invoke(Action::RefreshLink);
        Check(app.message.empty() && !app.Document().Dirty(), "Reload changed an unchanged link");
        app.sources[0].name = "Renamed";
        app.Invoke(Action::RefreshLink);
        Check(!app.message.empty() && !app.Document().Dirty(), "Missing project silently retargeted");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4, "Expected pack, scenes and scratch");
    Gestures(argv[1], argv[2]);
    Test(argv[1], argv[2], argv[3]);
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
