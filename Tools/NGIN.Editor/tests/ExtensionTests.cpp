#include "../src/Controller.hpp"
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
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
