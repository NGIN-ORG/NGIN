#include "../src/Controller.hpp"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>

extern "C" const NGIN::Editor::SDK::Extension* NGIN_QueryEditorExtension(unsigned, unsigned) noexcept;

namespace
{
    using namespace NGIN;
    using namespace NGIN::Editor;
    using Platform::Key;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Test(const char* pack, const char* scene, const char* scratch)
    {
        namespace fs = std::filesystem;
        fs::create_directories(scratch);
        auto path = fs::path(scratch)/"spline.scene.json";
        fs::copy_file(scene,path,fs::copy_options::overwrite_existing);
        Containers::Vector<Source> projects;
        projects.PushBack({"Mere", {path,pack}, Pipeline::ThreeD});
        Controller app(std::move(projects));
        app.EnableLandscape(false);
        Check(!app.commands.Exposed("terrain.toggle") && !app.commands.Exposed("window.terrain") &&
              !app.commands.Exposed("window.show.landscape") && app.commands.Exposed("scene.landscape.inspect") &&
              app.commands.Exposed("scene.landscape.preview"), "Inconsistent domain/workspace split");
        const auto* plugin = NGIN_QueryEditorExtension(SDK::Version,SDK::Build);
        const SDK::Extension* linked[]{plugin};
        app.extensions.Attach(app,{},linked);
        app.ui.Attach(app);
        app.Resize(1440,900);
        const auto panel = app.desktop.Find("spline.route");
        Check(app.Showing(panel) && app.Showing(Panel::View), "Map did not open beside scene");
        const auto& doc = app.Document();
        const auto original = doc.Document().landscape;
        const auto anchor = [&] {
            for (const auto& route : app.Document().Document().landscape.world.routes)
                if (route.id == 120)
                    for (const auto& p : route.points) if (p.id == 3) return p.z;
            throw std::runtime_error("Missing bend");
        };
        Check(anchor() == -9 && !doc.Dirty(), "Unexpected fixture");
        app.groundHeight = [](float, float, const Scene::Landscape&) { return 0.f; };
        app.camera = {.distance=36, .yaw=0, .pitch=1.35};
        Check(app.ui.Paint(app,panel).size() > 40 && app.ui.Paint(app,Panel::View).size() > 40,
              "Spline paint did not sample the world");
        Platform::InputFrame input;
        input.focused = true;
        const auto send = [&] { app.Update(input,.016); input.BeginFrame(); };
        const auto tap = [&](Key k) { input.Set(k,true); input.Set(k,false); send(); };
        const auto move = [&](double z) {
            const auto xy = app.camera.Project(app.viewport,Math::Vector3D{0,.15,z});
            Check(xy && app.viewport.Contains(*xy),"Synthetic 3D point is outside viewport");
            input.MoveTo(float(xy->X())*app.scale,float(xy->Y())*app.scale);
        };
        const auto drag = [&](double end, bool lose = false) {
            move(-9);
            input.Set(Key::MouseLeft,true);
            send();
            Check(app.PointerCaptured(), "Bend handle did not capture");
            move(end);
            send();
            if (lose) input.LoseCapture();
            else input.Set(Key::MouseLeft,false);
            send();
            Check(!app.PointerCaptured(),"Released handle retained input");
        };
        drag(9,true);
        Check(!doc.Editing() && !doc.Dirty() && anchor() == -9,"Cancelled gesture changed the road");
        drag(0);
        Check(!doc.Editing() && !doc.Dirty() && anchor() == -9 && app.message.contains("9821"),
              "Protected maple did not reject the drag");
        tap(Key::Escape);
        const auto map = app.Area(panel);
        const auto side = std::min({map.w-28,map.h-246,420.f});
        const auto choose = [&](bool right) {
            input.MoveTo((right ? map.x+map.w-30 : map.x+20)*app.scale,(map.y+148+side)*app.scale);
            tap(Key::MouseLeft);
        };
        choose(true);
        Check(doc.Landscaping() && anchor() == 9, "Map did not stage a valid north bend");
        choose(false);
        Check(!doc.Editing() && !doc.Dirty() && anchor() == -9, "Map cancellation failed");
        drag(9);
        Check(doc.Landscaping() && anchor() == 9, "Viewport preview missing");
        tap(Key::Escape);
        Check(!doc.Editing() && anchor() == -9, "Escape did not cancel local preview");
        drag(9);
        tap(Key::Enter);
        Check(!doc.Editing() && doc.Dirty() && anchor() == 9, "Enter did not accept the preview");
        app.Invoke(Action::Undo);
        Check(!doc.Dirty() && anchor() == -9 && !doc.CanUndo(), "Bend required multiple history edits");
        app.Invoke(Action::Redo);
        Check(doc.Dirty() && anchor() == 9 && doc.Document().landscape.trees[0] == original.trees[0],
              "Redo lost the bend or moved the protected tree");
        Check(app.commands.RunNative(app,"scene.save") && !doc.Dirty(),"Save failed");
        app.ui.Detach(app);
        app.extensions.Shutdown();
        app.Invoke(Action::Reload);
        Check(anchor() == 9 && !app.Document().Dirty(), "Recorded bend depended on the removed workspace");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4, "Expected pack, Mere and scratch");
    Test(argv[1],argv[2],argv[3]);
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
