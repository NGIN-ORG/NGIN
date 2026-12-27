#include "../src/Controller.hpp"

#include <filesystem>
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
        move(Button(app, Action::Project, 1));
        input.wheel = -1;
        send();
        Check(app.projectScroll == 1 && app.scroll == 0 && Button(app, Action::Project, 3).Y() < app.height - 65,
              "Long project list did not scroll independently");
        input.wheel = 1;
        send();
        click(Action::Select, 1);
        Check(doc.Selected() == 1 && !doc.Dirty(), "Selecting the root changed the scene");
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
        Check(doc.Editing() && app.Snapshot() != start, "Root gizmo failed to preview descendants");
        input.Set(Key::MouseLeft, false);
        send();
        const auto moved = app.Snapshot();
        Check(doc.Dirty() && !doc.Editing(), "Drag did not commit");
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
        key(Key::Enter);
        Check(app.Document().Find(2)->local(0, 3) == -1.25, "Typed position");
        click(Action::Undo);
        Check(app.Snapshot() == moved, "Undo after reopen");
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
        click(Action::Select, 2);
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
        click(Action::Project, 0);
        Check(app.Snapshot() == moved, "Discard modified the file");
        click(Action::Reset);
        click(Action::Project, 1);
        click(Action::SaveFirst);
        click(Action::Project, 0);
        Check(app.Document().Find(2)->local == Math::AffineMatrix3D{}, "Save before switching failed");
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
