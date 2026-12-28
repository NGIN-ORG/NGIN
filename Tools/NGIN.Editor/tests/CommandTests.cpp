#include "../src/Controller.hpp"

#include <format>
#include <fstream>
#include <thread>
#include <iostream>
#include <stdexcept>

using namespace NGIN;
using namespace NGIN::Editor;
namespace JSON = NGIN::Serialization::JSON;

int main(int argc, char** argv)
try
{
    if (argc != 4) return 2;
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
