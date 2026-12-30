#include "../src/Controller.hpp"
#include "../src/ExtensionDocument.hpp"
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Editor;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    struct Events
    {
        std::array<char,16> order{};
        unsigned count{}, calls{}, neighbors{};
        void Record(char c) noexcept { order.at(count++) = c; }
        auto Trace() const -> std::string_view { return {order.data(),count}; }
    } events;

    constexpr int Table = 42;
    constexpr SDK::Service Services[]{{"zoo.sample",1,sizeof(Table),&Table}};
    constexpr const char* RequiresZoo[]{"zoo"};
    constexpr const char* RequiresAtlas[]{"atlas"};
    constexpr SDK::Command Queries[]{
        {"atlas.inspect","Inspect sample",[](const SDK::Call& call, SDK::Writer out) noexcept {
            ++events.calls;
            auto* service = call.service(call.context,"zoo.sample",1,sizeof(Table));
            out.Set(R"({"sample":42})");
            return service == &Table;
        },SDK::Mode::Read},
        {"atlas.local","Local operation",[](const SDK::Call&, SDK::Writer out) noexcept {
            out.Set("{}");
            return true;
        }}
    };
    constexpr SDK::View Views[]{{"zoo.panel","Zoo",[](const SDK::Frame&) noexcept { return true; }}};
    constexpr SDK::Placement Places[]{{"edit/Test","atlas.inspect","Inspect sample"}};
    constexpr SDK::Extension Provider{
        .id="zoo", .version="1", .views=Views, .viewCount=1, .services=Services, .serviceCount=1,
        .start=[](SDK::Writer) noexcept { events.Record('P'); return true; },
        .stop=[]() noexcept { events.Record('p'); }};
    constexpr SDK::Extension Consumer{
        .id="atlas", .version="1", .dependencies=RequiresZoo, .dependencyCount=1,
        .commands=Queries, .commandCount=2, .placements=Places, .placementCount=1,
        .start=[](SDK::Writer) noexcept { events.Record('C'); return true; },
        .stop=[]() noexcept { events.Record('c'); }};
    constexpr SDK::Extension Observer{.id="observer", .version="1"};

    void Rejections(Controller& app)
    {
        const auto count = app.commands.List().size();
        const auto reject = [&](std::initializer_list<const SDK::Extension*> selection, std::string_view reason) {
            events = {};
            try
            {
                app.extensions.Attach(app,{}, {selection.begin(),selection.size()});
            }
            catch (const std::runtime_error& error)
            {
                Check(std::string_view(error.what()).contains(reason),error.what());
                Check(!app.extensions.Has("atlas") && !app.extensions.Has("zoo") &&
                      !app.extensions.Service("atlas","zoo.sample",1,sizeof(Table)), "Failed owner still active");
                Check(app.extensions.Views().empty() && app.extensions.Placements().empty() &&
                      app.commands.List().size() == count && !app.commands.Exposed("zoo.panel.open") &&
                      !app.commands.Exposed("atlas.inspect"), "Incomplete rollback of contributions");
                return;
            }
            throw std::runtime_error("Invalid extension set accepted, expected " + std::string(reason));
        };
        reject({&Consumer},"requires missing extension");
        reject({&Provider,&Provider},"duplicate extension identity");
        auto cyclic = Provider;
        cyclic.dependencies = RequiresAtlas;
        cyclic.dependencyCount = 1;
        reject({&Consumer,&cyclic},"cycle");
        auto incompatible = Provider;
        ++incompatible.abi;
        reject({&incompatible},"Incompatible");
        incompatible = Provider;
        --incompatible.size;
        reject({&incompatible},"Incompatible");
        incompatible = Provider;
        ++incompatible.build;
        reject({&incompatible},"Incompatible");

        auto consumer = Consumer;
        const SDK::Command duplicates[]{Queries[0],Queries[0]};
        consumer.commands = duplicates;
        reject({&Provider,&consumer},"Duplicate command");
        Check(events.Trace().empty(),"Duplicate command ran startup");
        auto foreign = Queries[0];
        foreign.id = "zoo.foreign";
        consumer.commandCount = 1;
        consumer.commands = &foreign;
        reject({&Provider,&consumer},"outside owner namespace");

        // A bad later schema must unwind registrations that preceded it.
        constexpr SDK::Parameter reserved{"revision",SDK::Value::String,"Reserved write context"};
        SDK::Command invalid[]{Queries[0],Queries[1]};
        invalid[1].parameters = &reserved;
        invalid[1].parameterCount = 1;
        consumer = Consumer;
        consumer.commands = invalid;
        reject({&Provider,&consumer},"schema");
        Check(events.Trace().empty() || events.Trace() == "PCcp","Schema failure leaked started owners");

        consumer = Consumer;
        consumer.start = [](SDK::Writer error) noexcept {
            events.Record('F');
            error.Set("rolled back");
            return false;
        };
        reject({&consumer,&Provider},"rolled back");
        Check(events.Trace() == "PFcp","Failed startup did not unwind in reverse order");
    }

    void Lifecycle(Controller& app)
    {
        events = {};
        auto& registry = app.commands;
        auto& host = app.extensions;
        Check(registry.Add({.id="peer.query",.label="atlas.inspect alternate",
            .run=[](Controller&, const Arguments&) { ++events.neighbors; return std::string("{}"); },
            .owner="peer"}),"Register independent owner");
        const auto before = registry.List().size();
        const SDK::Extension* linked[]{&Consumer,&Observer,&Provider};
        host.Attach(app,{},linked);
        Check(events.Trace() == "PC" && host.Has("zoo") && host.Has("atlas") &&
              host.Views().size() == 1 && host.Placements().size() == 1,"Provider must start before its consumer");
        Check(host.Service("atlas","zoo.sample",1,sizeof(Table)) == &Table &&
              host.Service("zoo","zoo.sample",1,sizeof(Table)) == &Table &&
              !host.Service("atlas","zoo.sample",2,sizeof(Table)) &&
              !host.Service("atlas","zoo.sample",1,sizeof(Table)+1) &&
              !host.Service("observer","zoo.sample",1,sizeof(Table)) &&
              !host.Service("absent","zoo.sample",1,sizeof(Table)),"Service dependency or version boundary");
        const auto dispatch = [&](std::string_view name, Access access) {
            return registry.Dispatch(app,"{\"command\":" + Quote(name) + ",\"arguments\":{}}",access,"sdk-test");
        };
        Check(!dispatch("editor.commands",Access::All).contains(R"("id":"atlas.inspect")") &&
              dispatch("atlas.inspect",Access::All).contains(R"("code":"denied")"),"Default extension exposure leaked");
        Check(!registry.Remove("atlas.inspect") && registry.RunNative(app,"atlas.inspect") &&
              events.calls == 1,"Local service query unavailable or removed by another owner");

        app.palette.Open(app,"atlas.inspect");
        Check(app.palette.Matches().size() == 2 && app.palette.Matches().front().id == "atlas.inspect",
              "Missing extension or neighboring palette row");
        host.Shutdown();
        host.Shutdown();
        Check(events.Trace() == "PCcp" && registry.List().size() == before &&
              registry.Exposed("peer.query") && registry.Exposed("editor.state") &&
              !registry.Exposed("atlas.inspect") && !registry.Exposed("zoo.panel.open") &&
              !host.Service("atlas","zoo.sample",1,sizeof(Table)), "Owner-scoped shutdown failed");
        Platform::InputFrame input;
        input.focused = true;
        input.Set(Platform::Key::Enter,true);
        Check(app.palette.Update(app,input) && app.palette.Active() && app.palette.Matches().size() == 1 &&
              app.palette.Matches().front().id == "peer.query" && !events.neighbors && events.calls == 1,
              "Stale palette selection invoked a retired command or its neighbor");
        input.BeginFrame();
        input.Set(Platform::Key::Escape,true);
        Check(app.palette.Update(app,input) && !app.palette.Active(),"Close stale search");
        registry.Retire("peer");

        host.Attach(app,{},linked,true);
        Check(dispatch("editor.commands",Access::Read).contains(R"("id":"atlas.inspect")") &&
              dispatch("atlas.inspect",Access::Read).contains(R"("sample":42)") &&
              dispatch("atlas.local",Access::All).contains(R"("code":"denied")") &&
              events.calls == 2,"Explicit exposure or local-only command policy failed");
        host.Shutdown();
        Check(dispatch("atlas.inspect",Access::Read).contains(R"("code":"unknown")"),"Retired command still dispatches");
    }

    void DocumentTeardown(Controller& app, const std::filesystem::path& file)
    {
        static constexpr SDK::Codec codecs[]{{"draft.test",1,[](const char*, SDK::Writer) noexcept {
            return true;
        },nullptr}};
        static constexpr SDK::Command commands[]{{"draft.propose","Propose",[](const SDK::Call&, SDK::Writer out) noexcept {
            out.Set(R"({"version":1,"value":8})");
            return true;
        },SDK::Mode::Preview,nullptr,0,"draft.test"}};
        static constexpr SDK::View views[]{{"draft.canvas","Draft",[](const SDK::Frame&) noexcept {
            return false;
        },SDK::Open,"draft.test"}};
        static constexpr SDK::Extension plugin{.id="draft",.version="1",.commands=commands,.commandCount=1,
            .views=views,.viewCount=1,.codecs=codecs,.codecCount=1};
        constexpr auto original = R"({"version":1,"value":1})";
        std::ofstream(file) << original;
        const SDK::Extension* linked[]{&plugin};
        auto& host = app.extensions;
        auto& registry = app.commands;
        for (const bool remote : {false,true})
        {
            host.Attach(app,{},linked,remote);
            host.Open("draft.test",file);
            if (remote)
            {
                const auto state = registry.Dispatch(app,R"({"command":"editor.state","arguments":{}})",Access::Read,"test");
                const auto json = Serialization::JSON::Parse(state);
                const auto root = *json->Root().TryObject();
                const auto request = std::format(
                    R"({{"command":"draft.propose","arguments":{{}},"document":"{}","revision":"{}","requestId":"preview"}})",
                    *root.Find("document")->TryString(),*root.Find("revision")->TryString());
                const auto result = registry.Dispatch(app,request,Access::Edit,"test");
                Check(result.contains(R"("ok":true)") && registry.Previewing(),"Remote draft not owned");
            }
            else
            {
                app.ui.Attach(app);
                app.ui.Show(app,"draft.canvas");
                const auto click = [&](Action action) {
                    app.Reflow();
                    const auto it = std::ranges::find(app.controls,action,&Control::action);
                    Check(it != app.controls.end() && it->enabled && it->extension,"Wrong toolbar target");
                    Platform::InputFrame input;
                    input.focused = true;
                    input.MoveTo((it->box.x+8)*app.scale,(it->box.y+8)*app.scale);
                    input.Set(Platform::Key::MouseLeft,true);
                    input.Set(Platform::Key::MouseLeft,false);
                    app.Update(input,1./60);
                };
                Check(registry.RunNative(app,"draft.propose") && registry.RunNative(app,"document.commit") &&
                      host.Dirty(),"Prepare an independent draft edit");
                click(Action::Undo);
                Check(!host.Dirty() && !app.Document().Dirty(),"Toolbar undo touched the wrong document");
                click(Action::Redo);
                Check(host.Dirty(),"Toolbar redo failed");
                click(Action::Undo);
                click(Action::Save);
                Check(registry.RunNative(app,"draft.propose") && registry.LocalCancel() == "document.cancel",
                      "Missing native draft lifecycle");
                app.ui.Detach(app);
            }
            Check(host.Previewing(),"Expected an extension draft");
            host.Shutdown();
            Check(!host.DocumentOpen() && !host.Previewing() && !registry.Previewing() && registry.LocalCancel().empty() &&
                  registry.LocalCommit().empty() && !registry.Exposed("document.cancel") && !registry.Exposed("draft.propose"),
                  "Retiring a codec retained its document, lease or commands");
            std::string text;
            std::ifstream(file) >> text;
            Check(text == original,"Teardown published an uncommitted draft");
        }
    }

    void MultiDocument(Controller& app, const std::filesystem::path& directory)
    {
        static constexpr SDK::Codec codecs[]{{"notes.text",1,
            [](const char*, SDK::Writer) noexcept { return true; },
            [](const char* text, SDK::Writer out) noexcept { out.Set(text); return true; }}};
        static constexpr SDK::Command commands[]{{"notes.change","Update note",
            [](const SDK::Call& call, SDK::Writer out) noexcept {
                if (!call.target || !*call.target || !call.revision) return false;
                out.Set(R"({"version":1,"value":8})");
                return true;
            },SDK::Mode::Preview,nullptr,0,"notes.text"}};
        static constexpr SDK::View views[]{
            {"notes.canvas","Notes",[](const SDK::Frame& frame) noexcept {
                if (!frame.target || !*frame.target || !frame.revision) return false;
                if (frame.event == SDK::Event::Down)
                    return frame.Invoke("notes.change") && frame.Invoke("document.commit");
                return std::string_view(frame.Read("document.state")).contains(frame.document);
            },SDK::Open | SDK::Continuous,"notes.text"},
            {"notes.details","Details",[](const SDK::Frame&) noexcept { return true; },
                SDK::Open | SDK::Inspector,"notes.text"}};
        static constexpr SDK::Extension plugin{.id="notes",.version="1",.commands=commands,.commandCount=1,
            .views=views,.viewCount=2,.codecs=codecs,.codecCount=1};
        const SDK::Extension* linked[]{&plugin};
        auto& host = app.extensions;
        auto& registry = app.commands;
        const auto first = directory / "a.note.json", second = directory / "b.note.json";
        std::ofstream(first) << R"({"version":1,"value":1})";
        std::ofstream(second) << R"({"version":1,"value":2})";
        host.Attach(app,{},linked,true);
        const auto a = host.Open("notes.text",first), b = host.Open("notes.text",second);
        Check(a != b && host.Open("notes.text",first) == a && host.Count() == 2,"Canonical files not shared");
        auto* left = host.Find(a);
        auto* right = host.Find(b);
        Check(left && right && !host.Find(""),"Ambiguous default document");
        const auto request = [&](const char* who, const char* command, std::string args = "{}") {
            static int serial{};
            const auto state = registry.Dispatch(app,R"({"command":"editor.state","arguments":{}})",Access::Read,who);
            const auto json = Serialization::JSON::Parse(state);
            const auto root = *json->Root().TryObject();
            return registry.Dispatch(app,std::format(
                R"({{"command":"{}","arguments":{},"document":"{}","revision":"{}","requestId":"op-{}"}})",
                command,args,*root.Find("document")->TryString(),*root.Find("revision")->TryString(),++serial),Access::All,who);
        };
        const auto address = [](const ExtensionDocument& doc) { return "{" + doc.Address() + "}"; };
        const auto ok = [](const std::string& response) {
            Check(response.contains(R"("ok":true)"),response.c_str());
        };
        auto list = request("first","document.list");
        Check(list.contains(a) && list.contains(b) && list.contains("a.note.json") && list.contains("b.note.json"),
              "Missing extension targets");
        Check(request("first","notes.change").contains("Specify a target") &&
              request("first","notes.change","{\"target\":" + Quote(a) + "}").contains("require baseRevision"),
              "Untargeted or unguarded write");
        const auto stale = address(*left);
        const CookTicket oldCook{a,left->Revision()};
        const auto cooked = left->Cook();
        Check(host.CompleteCook(oldCook,cooked) == cooked,"Fresh cook rejected");
        const auto rejectCook = [&](const CookTicket& ticket) {
            try { (void)host.CompleteCook(ticket,cooked); }
            catch (const std::runtime_error&) { return; }
            throw std::runtime_error("Stale cook was published");
        };
        ok(request("first","notes.change",stale));
        rejectCook(oldCook);
        Check(request("first","document.commit",stale).contains(R"("code":"conflict")") &&
              request("second","document.commit",address(*left)).contains(R"("code":"busy")"),
              "Wrong revision or caller accepted");
        ok(request("second","notes.change",address(*right)));
        Check(left->Previewing() && right->Previewing() && !registry.ModalPreview(app),"Leases block unrelated tabs");
        registry.Disconnect(app,"first");
        Check(!left->Previewing() && right->Previewing() && !left->Dirty(),"Disconnect crossed clients");
        ok(request("second","document.commit",address(*right)));
        Check(right->Dirty() && !left->CanStep(false) && !registry.Previewing(),"History crossed files");
        ok(request("second","document.undo",address(*right)));
        Check(!host.Dirty() && right->CanStep(true),"Independent undo");
        app.ui.Attach(app);
        app.ui.Show(app,"notes.canvas");
        const auto panel = [&](const char* view, const ExtensionDocument& doc) {
            return app.desktop.Find(std::string(view) + "@" + doc.Resource());
        };
        const auto timeline = panel("notes.canvas",*right);
        const auto inspector = panel("notes.details",*right);
        Check(timeline != Panel::Count && inspector != Panel::Count,"Missing document tabs");
        app.Invoke(Action::Tab,UInt64(timeline));
        Check(app.Showing(timeline) && app.Showing(inspector),"Inspector did not follow document tab");
        SDK::Frame frame{};
        frame.resource = left->Resource().c_str();
        frame.event = SDK::Event::Down;
        ok(request("second","notes.change",address(*right)));
        Check(host.Send(app,views[0],frame) && left->Dirty() && right->Previewing(),"View lost its bound document");
        frame.resource = right->Resource().c_str();
        Check(!host.Send(app,views[0],frame),"Local view took remote edit");
        frame.event = SDK::Event::Paint;
        Check(host.Send(app,views[0],frame),"Presentation or query blocked by another lease");
        registry.Disconnect(app,"second");
        const auto checkpoint = first.string() + ".ngin-recover";
        Check(std::filesystem::exists(checkpoint) && !std::filesystem::exists(second.string() + ".ngin-recover"),
              "Cross-document recovery file");
        app.ui.Detach(app);
        const CookTicket reopen{b,right->Revision()};
        const auto oldAddress = address(*right);
        host.Close(b);
        const auto next = host.Open("notes.text",second);
        Check(next != b && request("first","notes.change",oldAddress).contains(R"("code":"conflict")"),
              "Reopened file reused an old target");
        rejectCook(reopen);
        host.Shutdown();
        host.Attach(app,{},linked,true);
        left = host.Find(host.Open("notes.text",first));
        right = host.Find(host.Open("notes.text",second));
        ok(request("first","document.recover",address(*left)));
        Check(left->Dirty() && !right->Dirty(),"Recovery restored the wrong target");
        ok(request("first","document.save",address(*left)));
        Check(!host.Dirty() && !std::filesystem::exists(checkpoint),"Targeted save left recovery");
        host.Shutdown();
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4,"Expected pack, scenes and scratch");
    namespace fs = std::filesystem;
    fs::create_directories(argv[3]);
    const auto path = fs::path(argv[3]) / "extensions.scene.json";
    fs::copy_file(fs::path(argv[2]) / "grove.scene.json",path,fs::copy_options::overwrite_existing);
    Containers::Vector<Source> projects;
    projects.PushBack({"Grove",{path,argv[1]},Pipeline::ThreeD});
    Controller app(std::move(projects));
    Rejections(app);
    Lifecycle(app);
    DocumentTeardown(app,fs::absolute(path.parent_path() / "scratch.draft.json"));
    MultiDocument(app,fs::absolute(path.parent_path()));
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
