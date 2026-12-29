#include "../src/Controller.hpp"
#include "../src/PostPanel.hpp"

#include <format>
#include <fstream>
#include <thread>
#include <iostream>
#include <stdexcept>

using namespace NGIN;
using namespace NGIN::Editor;
namespace JSON = NGIN::Serialization::JSON;

namespace
{
    void LightInspector(Controller& app)
    {
        using Platform::Key;
        app.Resize(1408,900);
        if (!app.commands.Run(app, "inspector.lights")) throw std::runtime_error(app.message);
        Platform::InputFrame input;
        input.focused = true;
        const auto move = [&](LightItem item, int delta, bool held) {
            for (const auto& c : app.controls)
                if (c.action == Action::LightControl && c.enabled && c.id == UInt64(item))
                {
                    input.MoveTo(float(c.box.x + c.box.width*.5 + delta), float(c.box.y + 14));
                    input.Set(Key::MouseLeft,held);
                    app.Update(input,0);
                    input.BeginFrame();
                    return;
                }
            throw std::runtime_error("Missing native lighting control");
        };
        move(LightItem::Add,0,true);
        move(LightItem::Enabled,0,false);
        const auto revision = app.Document().Revision();
        move(LightItem::Intensity,0,true);
        move(LightItem::Intensity,50,true);
        if (app.LightPreview()[0].intensity != 1.5f || app.Document().Document().lights[0].intensity != 1)
            throw std::runtime_error("Drag affected scene before release");
        input.Set(Key::Escape,true);
        move(LightItem::Intensity,50,false);
        input.Set(Key::Escape,false);
        if (app.LightPreview()[0].intensity != 1 || app.Document().Revision() != revision)
            throw std::runtime_error("Cancel changed light history");
        move(LightItem::Intensity,0,true);
        move(LightItem::Intensity,50,true);
        move(LightItem::Intensity,50,false);
        if (app.Document().Revision() != revision+1 || app.LightPreview()[0].intensity != 1.5f)
            throw std::runtime_error("Light drag didn't commit exactly one edit");
        move(LightItem::Switch,0,true);
        move(LightItem::Switch,0,false);
        if (app.LightPreview()[0].enabled) throw std::runtime_error("Circuit switch did not disable light");
        move(LightItem::Add,0,true);
        move(LightItem::Add,0,false);
        move(LightItem::Switch,0,true);
        move(LightItem::Switch,0,false);
        if (app.LightPreview().size() != 2 || app.LightPreview()[0].enabled || app.LightPreview()[1].enabled)
            throw std::runtime_error("A mixed circuit should switch off first");
        for (int i=0; i<5; ++i) app.Invoke(Action::Undo);
        app.Invoke(Action::Author);
        if (app.lighting.open || !app.LightPreview().empty() || app.Document().Dirty())
            throw std::runtime_error("Native light undo left changes");
    }

    void PostInspector(Controller& app)
    {
        using Platform::Key;
        app.Resize(1408, 900);
        if (!app.commands.Run(app, "inspector.postProcessing")) throw std::runtime_error(app.message);
        const auto control = [&](PostItem item) {
            for (const auto& c : app.controls)
                if (c.action == Action::PostControl && c.enabled && c.id == UInt64(item)) return c.box;
            throw std::runtime_error("Missing native post-processing control");
        };
        Platform::InputFrame input;
        input.focused = true;
        const auto move = [&](PostItem item, float t, bool held) {
            const auto box = control(item);
            input.MoveTo(float(box.x + 7 + t*(box.width-14)), float(box.y + 15));
            input.Set(Key::MouseLeft, held);
            app.Update(input, 0);
            input.BeginFrame();
        };
        const auto original = app.PostPreview();
        move(PostItem::Exposure, .25f, true);
        move(PostItem::Exposure, .75f, true);
        if (app.PostPreview().ev != 2 || app.Document().Dirty())
            throw std::runtime_error("Slider did not preview an isolated change");
        input.Set(Key::Escape, true);
        move(PostItem::Exposure, .75f, false);
        input.Set(Key::Escape, false);
        if (app.PostPreview() != original || !app.post.open) throw std::runtime_error("Cancel lost the preview baseline");
        move(PostItem::Exposure, .25f, true);
        move(PostItem::Exposure, .75f, true);
        move(PostItem::Exposure, .75f, false);
        if (!app.Document().Dirty() || app.Document().Document().postProcessing.ev != 2)
            throw std::runtime_error("Release did not author scene exposure");
        app.Invoke(Action::Undo);
        if (app.PostPreview() != original || app.Document().Dirty()) throw std::runtime_error("Drag required multiple undos");
        move(PostItem::Canopy, .5f, true);
        move(PostItem::Canopy, .5f, false);
        if (app.PostPreview().tone != Scene::ToneMapper::AgX || app.PostPreview().contrast != 1.08f ||
            app.PostPreview().saturation != 1.05f || app.PostPreview().ev != original.ev)
            throw std::runtime_error("Canopy preset failed");
        app.Invoke(Action::Undo);
        app.Invoke(Action::Author);
        if (app.post.open || app.Document().Dirty()) throw std::runtime_error("Could not return to the object inspector");
    }

    // McpTests.py supplies a disposable copy with a unit-basis pine at X=0.
    // Drive individual inspector fields independently of the remote batch code.
    void SaveFromInspector(const char* pack, const char* scene)
    {
        using Platform::Key;
        const auto check = [](bool ok, const char* why) { if (!ok) throw std::runtime_error(why); };
        Containers::Vector<Source> sources;
        sources.PushBack({"Grove", {scene, pack}, Pipeline::ThreeD});
        Controller app(std::move(sources));
        Platform::InputFrame input;
        input.focused = true;
        const auto press = [&](Key key, bool ctrl = false) {
            input.Set(Key::Control, ctrl);
            input.Set(key, true);
            input.Set(key, false);
            app.Update(input, 0);
            input.BeginFrame();
        };
        const auto field = [&](UInt64 index, std::initializer_list<Key> value) {
            for (const auto& item : app.controls)
            {
                if (item.action != Action::Field || item.id != index || !item.enabled) continue;
                const auto box = item.box;
                input.MoveTo(float(box.x + box.width / 2), float(box.y + box.height / 2));
                press(Key::MouseLeft);
                for (auto digit : value) press(digit);
                press(Key::Enter);
                return;
            }
            throw std::runtime_error("Missing native inspector field");
        };
        constexpr UInt64 id = 9007199254741017ULL;
        app.Invoke(Action::Select, id);
        check(app.Selected(id), "Inspector did not select the 64-bit target");
        const auto original = app.Snapshot();
        field(0, {Key::Digit1});
        field(12, {Key::Period, Key::Digit5});
        field(13, {Key::Period, Key::Digit2, Key::Digit5});
        const auto edited = app.Snapshot();
        check(edited != original && app.Document().Dirty(), "Inspector did not apply edits");
        for (int i = 0; i < 3; ++i) press(Key::Z, true);
        check(app.Snapshot() == original && !app.Document().Dirty(), "Inspector undo did not restore original");
        for (int i = 0; i < 3; ++i) press(Key::Y, true);
        check(app.Snapshot() == edited && app.Document().Dirty(), "Inspector redo diverged");
        press(Key::S, true);
        check(!app.Document().Dirty(), "Native save failed");
        app.Invoke(Action::Reload);
        check(app.Snapshot() == edited && !app.Document().CanUndo(), "Native reload diverged");
        press(Key::F5);
        press(Key::Space);
        const auto tick = app.Snapshot().tick;
        press(Key::F6);
        check(app.Playing() && app.paused && app.Snapshot().tick == tick + 1, "Native step failed");
        press(Key::F5);
        check(app.Snapshot() == edited && !app.Document().Dirty(), "Native play changed authored state");
    }
}

int main(int argc, char** argv)
try
{
    if (argc != 4) return 2;
    if (std::string_view(argv[1]) == "--native-copy")
    {
        SaveFromInspector(argv[2], argv[3]);
        return 0;
    }
    const auto check = [](bool ok, std::string_view what) { if (!ok) throw std::runtime_error(std::string(what)); };
    Containers::Vector<Source> sources;
    sources.PushBack({"Grove",{std::filesystem::path(argv[2]) / "grove.scene.json",argv[1]}, Pipeline::ThreeD});
    Controller app(std::move(sources));
    auto& commands = app.commands;
    for (int i = 1; i < int(Action::Count); ++i)
        check(commands.Binding(Action(i)) != nullptr, std::format("Unbound action {}", i));
    auto send = [&](std::string_view request, Access access = Access::All, std::string_view client = "ruby") {
        return commands.Dispatch(app,request,access,client);
    };
    auto prepare = [&](std::string_view command, std::string_view id, std::string_view args = "{}") {
        const auto state = JSON::Parse(send(R"({"command":"editor.state","arguments":{}})"));
        const auto root = *state->Root().TryObject();
        return std::format(R"({{"command":{},"document":{},"revision":{},"requestId":{},"arguments":{}}})",
            Quote(command),Quote(*root.Find("document")->TryString()),Quote(*root.Find("revision")->TryString()),Quote(id),args);
    };
    const auto catalog = send(R"({"command":"editor.commands","arguments":{}})",Access::Read);
    check(catalog.contains("example.bounds") && !catalog.contains("scene.save") && !catalog.contains("view.grid"),"Read grant");
    check(!commands.Add({.id="example.bounds",.label="Duplicate",.run=[](Controller&,const Arguments&) {return "{}";}}),"Duplicate accepted");
    const auto grid = prepare("view.grid","one");
    check(send(grid,Access::Read).contains("denied") && app.grid,"Read-only client wrote");
    const auto reply = send(grid);
    check(reply.contains("\"ok\":true") && !app.grid,"Command failed");
    check(send(grid) == reply && !app.grid,"Repeated request applied twice");
    check(send(prepare("scene.save","one")).contains("conflict"),"Request ID reused");
    check(send(grid,Access::All,"teal").contains("conflict"),"Stale version accepted");
    check(send(prepare("window.show","two",R"({"panel":"ghost"})")).contains("\"ok\":false"),"Invalid panel");
    check(send(prepare("window.dock","dock",R"({"panel":"assets","target":"tree","side":0})")).contains("\"ok\":true") &&
          app.desktop.GroupOf(Panel::Assets) == app.desktop.GroupOf(Panel::Tree),"Dock");
    check(send(prepare("view.setCamera","cam",R"({"distance":33,"fov":-5})")).contains("\"ok\":false") && app.camera.distance != 33,"Partial camera edit");
    check(send(prepare("view.grid","three",R"({"path":"../other"})")).contains("\"ok\":false"),"Unexpected argument");
    check(send(prepare("scene.save","four"),Access::Edit).contains("denied"),"Edit grant saved file");
    check(send(prepare("view.reloadShaders","no-shader"),Access::Jobs).contains("unavailable") && !app.reloadShaders,
          "Shader reload requires a configured watcher");
    app.shaderReloadAvailable = true;
    check(send(prepare("view.reloadShaders","denied-shader"),Access::Edit).contains("denied") && !app.reloadShaders,
          "Edit grant compiled shaders");
    check(send(prepare("view.reloadShaders","shader"),Access::Jobs).contains("\"ok\":true") && app.reloadShaders,
          "Shader reload request failed");
    app.shaderReloadAvailable = app.reloadShaders = false;
    check(send(prepare("project.job","five",R"({"index":0})"),Access::Edit).contains("denied"),"Edit grant launched job");
    check(send(R"({"command":"editor.state","command":"view.grid","arguments":{}})").contains("\"ok\":false"),"Duplicate key");
    auto stale = prepare("view.grid","six");
    app.Invoke(Action::Create);
    check(send(stale).contains("conflict"),"Native edit missing from revision");
    app.Invoke(Action::Undo);
    check(send(stale).contains("conflict"),"Undo reused a revision");
    check(send(R"({"command":"editor.history","arguments":{}})").contains("scene.undo"),"Missing native undo");
    // The operator of the live editor has the final say about a remote preview.
    const auto selected = app.Document().Document().objects[0].id;
    const auto edits = std::format(R"({{"edits":[{{"id":"{}","translate":[1,0,0],"tint":[0.5,1,1,1]}}]}})", selected);
    const auto before = app.Document().Find(selected)->local;
    const auto press = [&](Platform::Key key, bool ctrl = false) {
        Platform::InputFrame input;
        input.focused = true;
        if (ctrl) input.Set(Platform::Key::Control,true);
        input.Set(key,true);
        app.Update(input, 0);
    };
    const auto preview = prepare("scene.edit.preview","preview",edits);
    check(send(preview).contains("\"changes\"") && app.Document().Editing(),"Start preview");
    const auto staleCommit = prepare("scene.edit.commit","commit");
    check(send(staleCommit, Access::Edit, "teal").contains("busy"),"Stole another client's preview");
    press(Platform::Key::Escape);
    check(!app.Document().Editing() && app.Document().Find(selected)->local == before &&
          send(staleCommit).contains("conflict"), "Human cancellation lost");
    check(send(prepare("scene.edit.preview","second-preview",edits)).contains("\"ok\":true"),"Restart preview");
    press(Platform::Key::Enter);
    check(!app.Document().Editing() && app.Document().Dirty() && app.Document().Find(selected)->local != before,
          "Human acceptance failed");
    press(Platform::Key::Z,true);
    check(!app.Document().Dirty() && app.Document().Find(selected)->local == before && app.Document().CanRedo(),
          "Native shortcut failed to undo the remote edit");
    check(send(prepare("scene.redo","remote-redo")).contains("\"ok\":true") && app.Document().Dirty(),
          "Remote redo of native undo");
    press(Platform::Key::Z,true);

    PostInspector(app);
    LightInspector(app);

    // Use the existing supervised child fixture. Only the trusted host supplies executable and root.
    namespace fs = std::filesystem;
    const auto root = fs::absolute(argv[3]) / "test workspace";
    fs::create_directories(root);
    auto& files = app.sources[0].files;
    files.manifest = root / "Grove & Hill.nginproj";
    files.output = root / "build/player";
    files.configuration = "Release";
    std::ofstream(files.manifest) << "<Executable/>";
    auto child = fs::canonical(argv[0]);
    child.replace_filename("EditorJobTests" + child.extension().string());
    app.jobs.Configure(child,root);
    check(send(prepare("project.job","launch",R"({"index":3})"),Access::Jobs).contains("\"jobId\":\"1\""),
          "Launch did not return a job ID");
    check(send(prepare("project.cancel","wrong",R"({"jobId":"2"})")).contains("\"ok\":false"),"Cancelled wrong job");
    check(send(prepare("project.cancel","stop",R"({"jobId":"1"})")).contains("stopping"),"Stop request failed");
    for (int i = 0; i < 500 && app.jobs.Running(); ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        app.jobs.Poll(app.message);
    }
    check(send(R"({"command":"project.status","arguments":{}})").contains("cancelled"),"Job did not cancel");
    std::cout << commands.List().size() << " commands. All native actions bound.\n";
}
catch (const std::exception& e) {std::cerr << e.what() << '\n'; return 1;}
