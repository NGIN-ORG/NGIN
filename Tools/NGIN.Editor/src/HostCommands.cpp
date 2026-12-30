#include "Controller.hpp"
#include <NGIN/Graphics/DiagnosticLog.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using A = Action;
        using Error = std::runtime_error;
        constexpr std::string_view Panels = "Stable panel key from window.list";
        constexpr std::array<std::string_view, 4> PostModes{"none", "histogram", "falseColor", "calibration"};

        auto PanelId(const Controller& app, Arguments args, std::string_view key = "panel") -> Panel
        {
            const auto panel = app.desktop.Find(*args.Find(key)->TryString());
            if (panel != Panel::Count && (panel != Panel::Landscape || app.landscapeTools)) return panel;
            throw Error("Unknown panel");
        }

        auto Index(Arguments args, std::string_view key, UInt64 count) -> UInt64
        {
            const auto value = args.Find(key)->TryUInt64();
            if (!value || *value >= count) throw Error(std::string(key) + " is out of range");
            return *value;
        }

        auto Scalar(Arguments args, std::string_view key, double current, double low, double high) -> double
        {
            const auto field = args.Find(key);
            if (!field) return current;
            const auto value = *field->TryDouble();
            if (!std::isfinite(value) || value < low || value > high) throw Error(std::string(key) + " is out of range");
            return value;
        }

        auto Unavailable(const Controller& app, A action) -> std::string
        {
            const bool window = app.commands.windowed;
            switch (action)
            {
            case A::Redo: return app.Document().CanRedo() ? "" : "Nothing to redo";
            case A::Undo: return app.Document().CanUndo() ? "" : "Nothing to undo";
            case A::Step: case A::Pause: return app.Playing() ? "" : "Start play mode first";
            case A::Play:
                if (!app.Playing() && app.previewLit && app.projectPlayRequired && !app.previewPlay)
                    return "Wait for the first project frame";
                return "";
            case A::KeepPose: return app.Playing() && app.paused && app.Document().Selected() ? "" : "Pause and select an object";
            case A::Reimport: return app.sources[app.active].files.assetInputs.Size() ? "" : "No import sources";
            case A::Parent: return app.Document().Selected() && app.Document().Find(app.Document().Selected())->parent ? "" : "No parent";
            case A::CopySource:
                if (app.sources.Size() < 2) return "Open a workspace with multiple scenes";
                if (app.Document().Dirty()) return "Save this scene first";
                [[fallthrough]];
            case A::Instantiate: return !app.Scene().prefabRoot && app.Document().Selected() ? "" : "Select an original object";
            case A::Tint: case A::Rename: case A::Duplicate: case A::Delete: case A::Reset:
            case A::Assign: case A::ClearMesh:
                return app.Document().Selected() ? "" : "Select an object first";
            case A::SourceObject: case A::RefreshLink: case A::RevertLink: case A::Unlink:
                return app.Scene().prefabRoot ? "" : "Select a linked object";
            case A::RecallLayout: return app.bookmarkAvailable ? "" : "No saved layout";
            case A::SaveLayout: return app.layoutBookmark.empty() ? "No workspace layout" : "";
            case A::OpenCopy: case A::ForgetDraft: return app.Recovering() ? "" : "No recovery pending";
            case A::SaveFirst: case A::Discard: return app.Recovering() ? "Resolve recovery first" : "";
            case A::Reload: case A::Project: return app.Unsaved() ? "Save changes first" : "";
            case A::TileBrush: return app.camera.orthographic ? "" : "Requires a 2D viewport";
            case A::Preview: return app.Playing() ? "Stop play first" : app.previewAvailable ? "" : "No live renderer";
            case A::ReloadShaders: return app.shaderReloadAvailable ? "" : "Launch with --shader-path to enable live 3D lighting";
            case A::CaptureGraph: if (app.previewLit || !app.Snapshot().objects.Size()) return "Requires a cooked mesh"; break;
            case A::PassStep: return app.capture.passes.Size() ? "" : "Capture a frame first";
            case A::Freeze: return app.InspectMesh() ? "" : "Select a diagnostic overlay";
            case A::TerrainMode: case A::Brush: case A::Radius: case A::Strength:
                if (!app.landscapeSupported) return "This preview cannot apply terrain edits";
                [[fallthrough]];
            case A::WorldTool: case A::MapOrigin: case A::MapCamera:
            case A::Angle: case A::Wind: case A::AddKey: case A::RemoveKey: case A::Route: case A::Timeline:
                return app.camera.orthographic ? "Requires a 3D viewport" : "";
            case A::Overlay: case A::Float: case A::DockBack: case A::Tab: case A::Maximize:
            case A::Show: case A::Hide: case A::ResetLayout: case A::Arrange: case A::DividerDrag:
                break;
            default: return "";
            }
            return window ? "" : "Requires the windowed editor";
        }

        auto CameraState(const Camera& c) -> std::string
        {
            return std::format(R"({{"x":{},"y":{},"z":{},"distance":{},"pitch":{},"yaw":{},"fov":{},"orthographic":{}}})",
                c.focus.X(), c.focus.Y(), c.focus.Z(), c.distance, c.pitch, c.yaw, c.fov, c.orthographic);
        }

        auto Windows(const Controller& app) -> std::string
        {
            std::string list;
            for (int i = 0; i < app.desktop.Slots(); ++i)
            {
                const auto panel = Panel(i);
                if (!app.desktop.Valid(panel) || (panel == Panel::Landscape && !app.landscapeTools)) continue;
                if (!list.empty()) list += ',';
                const auto group = app.desktop.GroupOf(panel);
                const auto* view = app.desktop.Identity(panel);
                list += std::format(R"({{"panel":{},"window":{},"group":{},"active":{},"available":{},"type":{},"instance":{},"document":{}}})",
                    Quote(app.desktop.Key(panel)), app.desktop.HostOf(panel), group, group >= 0 && app.desktop.nodes[group].active == panel,
                    !view || view->available, Quote(view ? view->type : app.desktop.Key(panel)),
                    Quote(view ? view->instance : ""), Quote(view ? view->document : ""));
            }
            std::string splits;
            for (int i = 0; i < int(app.desktop.nodes.size()); ++i)
            {
                const auto& node = app.desktop.nodes[i];
                if (node.Group()) continue;
                if (!splits.empty()) splits += ',';
                splits += std::format(R"({{"index":{},"vertical":{},"ratio":{},"first":{},"second":{}}})",
                    i, node.vertical, node.ratio, node.first, node.second);
            }
            return "{\"panels\":[" + list + "],\"splits\":[" + splits + "]}";
        }

        auto Job(const Controller& app) -> std::string
        {
            const auto& jobs = app.jobs;
            constexpr std::string_view states[]{"idle","running","stopping","cancelled","failed","complete"};
            return std::format(R"({{"jobId":"{}","state":{},"action":{},"project":{},"summary":{},"lines":{}}})",
                jobs.serial, Quote(states[int(jobs.state)]), Quote(JobTitle(jobs.action)), Quote(jobs.project),
                Quote(jobs.summary), jobs.lines.size());
        }
    }

    void RegisterHostCommands(CommandRegistry& registry)
    {
        const auto add = [&](Command c) {
            if (c.id.starts_with("terrain.") || c.id == "window.terrain" || c.id == "window.show.landscape")
            {
                if constexpr (!Controller::HasLandscapeWorkspace) return;
                c.owner = "@landscape";
            }
            if (!registry.Add(std::move(c))) throw Error("Duplicate host command");
        };
        // Input bindings and programmatic invocations share the original editor operations.
        const auto execute = [](Controller& app, A action, UInt64 id) -> std::string {
            app.m_commandFailed = false;
            app.Execute(action, id);
            if (app.m_commandFailed) throw Error(app.message);
            if (action == A::Step) app.PlayFrame({}, 0);
            return "{}";
        };
        const auto button = [&](A action, std::string key, std::string label, std::string shortcut = {},
                                Access access = Access::Edit, UInt64 value = 0) {
            add({.id=std::move(key), .label=label, .description=label, .access=access,
                 .run=[=](Controller& app, const Arguments&) { return execute(app, action, value); },
                 .disabled=[=](const Controller& app) -> std::string {
                     if (action == A::Arrange && value == UInt64(Arrangement::Terrain) && app.camera.orthographic)
                         return "Requires a 3D viewport";
                     if (action == A::PasteLink && (!app.m_sourceObject || app.sources[app.active].name == app.m_sourceProject))
                         return "Copy a source in another scene first";
                     return Unavailable(app, action);
                 },
                 .shortcut=std::move(shortcut), .action=action, .actionValue=value});
        };
        const auto local = [&](A a, std::string key, std::string label, std::string shortcut = {}) {
            button(a, std::move(key), std::move(label), std::move(shortcut), Access::Local);
        };
        local(A::Palette, "palette.show", "Find a command", "Ctrl Shift P");
        add({.id="editor.disconnect", .label="Disconnect all paired clients",
             .description="Close the live command channel for this editor session", .access=Access::Local,
             .run=[](Controller& app, const Arguments&) {
                 app.commands.Disconnect(app, {});
                 app.commands.paired = app.commands.writable = false;
                 app.message = "Live commands disconnected";
                 return "{}";
             }, .disabled=[](const Controller& app) {return app.commands.paired ? "" : "No live command channel";},
             .shortcut="Ctrl Shift F12"});
        local(A::Close, "window.close", "Close editor", "Alt F4");
        local(A::WindowMenu, "window.menu", "Open Window menu");
        local(A::EditMenu, "edit.menu", "Open Edit menu");
        local(A::SaveFirst, "dialog.save", "Save and continue");
        local(A::Discard, "dialog.discard", "Discard and continue");
        button(A::Cancel, "dialog.cancel", "Cancel dialog");
        button(A::OpenCopy, "dialog.recover", "Recover as a separate copy", {}, Access::Save);
        button(A::ForgetDraft, "dialog.forget", "Forget recovery draft", {}, Access::Destructive);
        button(A::Save, "scene.save", "Save scene", "Ctrl S", Access::Save);
        button(A::Reload, "scene.reload", "Reopen saved scene");
        button(A::Undo, "scene.undo", "Undo", "Ctrl Z");
        button(A::Redo, "scene.redo", "Redo", "Ctrl Y");
        button(A::Play, "play.toggle", "Start or stop play", "F5");
        button(A::Pause, "play.pause", "Pause or resume play", "F7");
        button(A::Step, "play.step", "Advance one tick", "F6");
        add({.id="play.simulate", .label="Replay fixed input",
             .description="Start or continue paused play for 1 to 120 fixed ticks. Send held keys only to the simulation.",
             .access=Access::Edit, .parameters={{"ticks",Kind::Integer,"Number of fixed ticks",true},
                {"keys",Kind::String,"Held game keys A-Z, 0-9, literal space for Space, e.g. WJ",true}},
             .run=[](Controller& app,const Arguments& args) {
                 const auto count=Index(args,"ticks",121);
                 if (!count) throw Error("At least one tick required");
                 Platform::InputFrame input;
                 input.focused=true;
                 for (char key:*args.Find("keys")->TryString())
                 {
                     using K = Platform::Key;
                     if (key >= 'A' && key <= 'Z') input.Set(K(int(K::A)+key-'A'),true);
                     else if (key >= '0' && key <= '9') input.Set(K(int(K::Digit0)+key-'0'),true);
                     else if (key == ' ') input.Set(K::Space,true);
                     else throw Error("Expected A-Z, 0-9 or space");
                 }
                 if (!app.Playing())
                 {
                     if (const auto why = Unavailable(app, A::Play); !why.empty()) throw Error(why);
                     app.Execute(A::Play,0);
                 }
                 if (!app.Playing()) throw Error(app.message);
                 app.paused=true;
                 for (UInt64 i=0;i<count;++i)
                 {
                     app.m_step=true;
                     app.PlayFrame(input,0);
                     if (!app.Playing()) throw Error(app.message);
                     input.BeginFrame();
                 }
                 const auto p=app.camera.Origin();
                 return std::format(R"({{"tick":"{}","eye":[{},{},{}],"project":{},"status":{}}})",
                     app.Snapshot().tick,p.X(),p.Y(),p.Z(),app.previewPlay!=nullptr,Quote(app.message));
             }});
        button(A::KeepPose, "play.keepPose", "Keep selected pose and stop");
        button(A::Frame, "view.frame", "Frame selection", "F");
        button(A::Grid, "view.grid", "Toggle grid", "G");
        button(A::Matrix, "inspector.matrix", "Toggle matrix fields");
        button(A::Snap, "tools.snap", "Toggle snapping", "X");
        button(A::Reset, "inspector.reset", "Reset selected transform");
        button(A::Tint, "inspector.tint", "Toggle color picker");
        button(A::CopySource, "prefab.copy", "Copy link source", "Ctrl Shift C");
        button(A::PasteLink, "prefab.paste", "Paste linked object", "Ctrl Shift V");
        button(A::SourceObject, "prefab.source", "Select prefab source");
        button(A::Preview, "view.preview", "Toggle live preview", "F8");
        button(A::Freeze, "view.freeze", "Freeze visibility");
        button(A::CaptureGraph, "view.capture", "Capture or release frame graph");
        button(A::ReloadShaders, "view.reloadShaders", "Recompile live 3D lighting", "Ctrl Shift F5", Access::Jobs);
        button(A::ReloadAssets, "assets.reload", "Reload cooked assets", "Ctrl R");
        button(A::Reimport, "assets.reimport", "Reimport assets in memory", "Ctrl Shift R");
        button(A::SaveLayout, "window.save", "Save window layout", {}, Access::Save);
        button(A::RecallLayout, "window.restore", "Restore saved layout");
        button(A::ResetLayout, "window.reset", "Reset window layout", "Ctrl 0");
        button(A::TerrainMode, "terrain.toggle", "Paint terrain in viewport", "B");
        if constexpr (Controller::HasLandscapeWorkspace)
        for (UInt64 i = 0; i < std::size(WorldTools::Tools); ++i)
        {
            const auto& item = WorldTools::Tools[i];
            button(A::WorldTool, "terrain.plan." + std::string(item.command), std::string(item.tip), {}, Access::Local, i);
        }
        button(A::TileBrush, "tiles.toggle", "Toggle tile painting", "B");
        button(A::MapOrigin, "terrain.origin", "Return map to origin");
        button(A::MapCamera, "terrain.camera", "Center map on camera");
        button(A::AddKey, "timeline.add", "Add camera key");
        button(A::RemoveKey, "timeline.remove", "Remove camera key", {}, Access::Destructive);
        button(A::Route, "timeline.play", "Play or stop camera track");

        // Selection-relative conveniences are local. Automation targets explicit IDs via scene.*.
        local(A::Create, "edit.create", "Create object", "Ctrl N");
        local(A::Duplicate, "edit.duplicate", "Duplicate selection", "Ctrl D");
        local(A::Delete, "edit.delete", "Delete selection", "Delete");
        local(A::Rename, "edit.rename", "Rename selection", "F2");
        local(A::Parent, "edit.detach", "Detach from parent");
        local(A::Assign, "edit.assign", "Assign selected mesh");
        local(A::ClearMesh, "edit.clearMesh", "Clear mesh");
        local(A::Instantiate, "edit.instantiate", "Create linked copy", "Ctrl Shift D");
        local(A::RefreshLink, "edit.refresh", "Refresh linked copy");
        local(A::RevertLink, "edit.revert", "Revert prefab overrides");
        local(A::Unlink, "edit.unlink", "Unlink prefab");
        local(A::Select, "edit.clearSelection", "Clear selection", "Esc");
        button(A::Find, "edit.find", "Find in hierarchy", "Ctrl F", Access::Local, UInt64(Panel::Tree));
        button(A::ClearFind, "edit.clearFind", "Clear hierarchy filter", {}, Access::Local, UInt64(Panel::Tree));
        button(A::Mode, "tools.move", "Move tool", "W", Access::Edit, 0);
        button(A::Mode, "tools.rotate", "Rotate tool", "E", Access::Edit, 1);
        button(A::Mode, "tools.scale", "Scale tool", "R", Access::Edit, 2);
        button(A::Arrange, "window.terrain", "Terrain layout", "Ctrl 8", Access::Edit, 1);
        button(A::Arrange, "window.rendering", "Rendering layout", "Ctrl 9", Access::Edit, 2);

        const auto choose = [&](A action, std::string key, std::string label, std::string options, UInt64 count) {
            add({.id=std::move(key), .label=label, .description=label, .access=Access::Edit,
                 .parameters={{"index", Kind::Integer, std::move(options), true}},
                 .run=[=](Controller& app, const Arguments& args) {
                     const auto limit = action == A::Overlay && app.previewLit && app.supportsSunViews
                                            ? UInt64(PreviewView::SunCascades) + 1 : count;
                     return execute(app, action, Index(args, "index", limit ? limit : app.sources.Size()));
                 }, .disabled=[=](const Controller& app) { return Unavailable(app, action); }, .action=action});
        };
        choose(A::Overlay,"view.overlay","Select viewport overlay","0 scene, 1 levels, 2 overdraw, 3 motion, 4 bounds. Live preview uses lit, normals, materials, distance, levels. Streamed worlds use lit, LOD, blend, error, normals. Sun-enabled previews add 5 visibility and 6 cascades.",5);
        choose(A::Project,"project.open","Switch project","Zero-based project index from project.list",0);
        choose(A::Brush,"terrain.brush","Select landscape brush","Brush index 0 to 7",8);
        choose(A::PassStep,"view.pass","Inspect adjacent render pass","0 previous, 1 next",2);
        choose(A::Radius,"terrain.radius","Change brush radius","0 smaller, 1 larger",2);
        choose(A::Strength,"terrain.strength","Change strength or variant","0 previous, 1 next",2);
        choose(A::Wind,"terrain.wind","Adjust wind","0 decrease, 1 increase",2);
        choose(A::Angle,"view.angle","Adjust field of view","0 narrower, 1 wider",2);

        const auto panel = [&](A a, std::string id, std::string label) {
            add({.id=std::move(id), .label=label, .description=label, .access=Access::Edit,
                 .parameters={{"panel",Kind::String,std::string(Panels),true}},
                 .run=[=](Controller& app, const Arguments& args) {
                     const auto p = PanelId(app, args);
                     const auto host = app.desktop.HostOf(p);
                     if (host < 0 && a != A::Show) throw Error("Panel is hidden");
                     if (host >= 0) app.UseWindow(host);
                     return execute(app, a, UInt64(p));
                 }, .disabled=[=](const Controller& app) { return Unavailable(app, a); }, .action=a});
        };
        panel(A::Show, "window.show","Show panel");
        panel(A::Tab, "window.activate","Activate tab");
        panel(A::Float, "window.float","Float panel");
        panel(A::DockBack, "window.return","Return panel to main window");
        panel(A::Maximize, "window.maximize","Toggle maximized panel");
        panel(A::Hide, "window.hide","Hide panel");
        for (int i = 0; i < PanelCount; ++i)
            button(A::Show, "window.show." + std::string(PanelNames[i]), "Show " + std::string(TitleOf(Panel(i))),
                   "Ctrl " + std::to_string(i + 1), Access::Local, UInt64(i));
        add({.id="window.list", .label="Inspect layout", .description="Show panel, host and split identities",
             .run=[](Controller& app,const Arguments&) { return Windows(app); }});
        add({.id="window.dock", .label="Dock a panel", .access=Access::Edit,
             .parameters={{"panel",Kind::String,std::string(Panels),true},{"target",Kind::String,std::string(Panels),true},
                          {"side",Kind::Integer,"0 tab, 1 left, 2 right, 3 top, 4 bottom",true}},
             .run=[](Controller& app, const Arguments& args) {
                 const auto p = PanelId(app, args), to = PanelId(app, args, "target");
                 if (to == p || app.desktop.GroupOf(to) < 0) throw Error("Choose a different visible target");
                 app.desktop.Dock(p, {app.desktop.HostOf(to), app.desktop.GroupOf(to), Zone(Index(args,"side",5)), to});
                 app.UseWindow(app.desktop.HostOf(p));
                 app.Reflow();
                 return Windows(app);
             }, .disabled=[](const Controller& app){return Unavailable(app,A::Tab);}});
        add({.id="window.resize", .label="Resize a split", .access=Access::Edit,
             .parameters={{"index",Kind::Integer,"Split index from window.list",true},{"ratio",Kind::Number,"Fraction from 0.1 to 0.9",true}},
             .run=[](Controller& app, const Arguments& args) {
                 auto& split = app.desktop.nodes[Index(args,"index",app.desktop.nodes.size())];
                 if (split.Group()) throw Error("Expected a split");
                 split.ratio = float(Scalar(args,"ratio",.5,.1,.9));
                 app.Reflow();
                 return Windows(app);
             }, .disabled=[](const Controller& app){return Unavailable(app,A::DividerDrag);}, .action=A::DividerDrag});
        const auto postDisabled = [](const Controller& app) -> std::string {
            return app.previewLit && app.supportsPostProcessing ? "" : "Requires a live post-processing preview";
        };
        const auto describeExposure = [](const Controller& app) {
            return std::format(R"({{"available":{},"frozen":{},"mode":"{}"}})",
                               app.previewLit && app.supportsPostProcessing, app.freezeExposure, PostModes.at(app.postDebug));
        };
        add({.id="view.exposure", .label="Inspect exposure preview",
             .description="Read preview availability, exposure freeze and diagnostic view.",
             .run=[=](Controller& app, const Arguments&) { return describeExposure(app); }});
        add({.id="view.freezeExposure", .label="Hold preview exposure", .access=Access::Edit,
             .parameters={{"frozen", Kind::Boolean, "Hold automatic exposure without changing the scene", true}},
             .run=[=](Controller& app, const Arguments& args) {
                 app.freezeExposure = *args.Find("frozen")->TryBool();
                 return describeExposure(app);
             }, .disabled=postDisabled});
        add({.id="view.postDebug", .label="Set exposure debug view", .access=Access::Edit,
             .parameters={{"mode", Kind::String, "none, histogram, falseColor or calibration", true}},
             .run=[=](Controller& app, const Arguments& args) {
                 const auto mode = std::ranges::find(PostModes, *args.Find("mode")->TryString());
                 if (mode == PostModes.end()) throw Error("Unknown exposure debug view");
                 app.postDebug = unsigned(mode - PostModes.begin());
                 return describeExposure(app);
             }, .disabled=postDisabled});
        const auto weatherDisabled = [](const Controller& app) -> std::string {
            return app.previewLit && app.supportsWeather ? "" : "Requires a live weather preview";
        };
        const auto describeWeather = [](PreviewWeather w) {
            return std::format(R"({{"azimuth":{},"elevation":{},"intensity":{},"cloud":{},"fog":{},"wetness":{},"exposure":{},"wind":{},"quality":{}}})",
                               w.azimuth, w.elevation, w.intensity, w.cloud, w.fog, w.wetness, w.exposure, w.wind, w.quality);
        };
        add({.id="view.weather", .label="Inspect lighting and weather",
             .run=[=](Controller& app,const Arguments&) {return describeWeather(app.previewWeather);},
             .disabled=weatherDisabled});
        add({.id="view.setWeather", .label="Adjust lighting and weather", .access=Access::Edit,
             .parameters={{"azimuth",Kind::Number,"Degrees from +Z toward +X, -360 to 360"},
                          {"elevation",Kind::Number,"Sun elevation in degrees, 2 to 88"},
                          {"intensity",Kind::Number,"Sun and sky strength, 0.1 to 4"},
                          {"cloud",Kind::Number,"Cloud cover, 0 to 1"},
                          {"fog",Kind::Number,"Mist density multiplier, 0 to 3"},
                          {"wetness",Kind::Number,"Surface wetness, 0 to 1"},
                          {"exposure",Kind::Number,"Exposure multiplier, 0.1 to 6"},
                          {"wind",Kind::Number,"Wind speed multiplier, 0 to 5"},
                          {"quality",Kind::Integer,"0 economical, 1 balanced, 2 fine"}},
             .run=[=](Controller& app,const Arguments& args) {
                 auto w = app.previewWeather;
                 w.azimuth = float(Scalar(args,"azimuth",w.azimuth,-360,360));
                 w.elevation = float(Scalar(args,"elevation",w.elevation,2,88));
                 w.intensity = float(Scalar(args,"intensity",w.intensity,.1,4));
                 w.cloud = float(Scalar(args,"cloud",w.cloud,0,1));
                 w.fog = float(Scalar(args,"fog",w.fog,0,3));
                 w.wetness = float(Scalar(args,"wetness",w.wetness,0,1));
                 w.exposure = float(Scalar(args,"exposure",w.exposure,.1,6));
                 w.wind = float(Scalar(args,"wind",w.wind,0,5));
                 if (args.Find("quality")) w.quality = unsigned(Index(args,"quality",3));
                 app.previewWeather = w;
                 return describeWeather(w);
             }, .disabled=weatherDisabled});
        const auto preset = [&](std::string id, std::string label, PreviewWeather value) {
            add({.id=std::move(id), .label=std::move(label), .access=Access::Edit,
                 .run=[=](Controller& app,const Arguments&) {
                     app.previewWeather = value;
                     return describeWeather(value);
                 }, .disabled=weatherDisabled});
        };
        preset("view.weather.day", "Weather / Midday", {});
        preset("view.weather.sunset", "Weather / Last light",
               {.azimuth=163.f,.elevation=8.f,.cloud=.38f,.fog=1.35f,.exposure=1.55f});
        preset("view.weather.rain", "Weather / After rain",
               {.cloud=.94f,.fog=1.8f,.wetness=1.f,.exposure=1.35f,.wind=1.3f});
        add({.id="view.camera", .label="Inspect camera", .description="View focus, distance and angles in radians",
             .run=[](Controller& app,const Arguments&) {return CameraState(app.camera);}});
        const auto streamDisabled = [](const Controller& app) -> std::string {
            if (!app.Streaming()) return "Requires a streamed preview";
            return app.Playing() ? "Stop play first" : "";
        };
        const auto lightingDisabled = [=](const Controller& app) -> std::string {
            if (app.supportsSurfaceGI && app.previewLit) return app.Playing() ? "Stop play first" : "";
            if (const auto reason = streamDisabled(app); !reason.empty()) return reason;
            return app.supportsStreamLighting ? "" : "This preview has no GI controls";
        };
        static constexpr std::string_view modes[]{"ambient", "surface", "indirect", "patches", "direct"};
        const auto lightingState = [](const Controller& app) {
            return std::format(R"({{"mode":{}}})", Quote(modes[unsigned(app.previewLighting)]));
        };
        add({.id="view.gi", .label="Inspect GI mode",
             .run=[=](Controller& app,const Arguments&) {return lightingState(app);},
             .disabled=lightingDisabled});
        const auto lighting = [&](PreviewLighting mode, std::string label) {
            add({.id="view.gi." + std::string(modes[unsigned(mode)]), .label="GI / " + label, .access=Access::Edit,
                 .run=[=](Controller& app,const Arguments&) {
                     app.previewLighting = mode;
                     app.previewView = PreviewView::Lit;
                     app.Reflow();
                     return lightingState(app);
                 }, .disabled=[=](const Controller& app) -> std::string {
                     if (mode == PreviewLighting::Patches && app.previewRendering.indirect != PreviewIndirect::Surface)
                         return "Select the surface cache to inspect patches";
                     if (app.supportsSurfaceGI && mode != PreviewLighting::Surface && mode != PreviewLighting::Direct)
                         return "This preview supports cached GI and direct-only lighting";
                     return lightingDisabled(app);
                 }});
        };
        lighting(PreviewLighting::Ambient, "Ambient sky");
        lighting(PreviewLighting::Surface, "Cached diffuse lighting");
        lighting(PreviewLighting::Indirect, "Indirect light only");
        lighting(PreviewLighting::Patches, "Inspect surface patches");
        lighting(PreviewLighting::Direct, "Direct light only");
        const auto renderDisabled = [](const Controller& app) -> std::string {
            if (!app.previewLit || !app.supportsRendering) return "Select a compatible lit preview";
            return app.Playing() ? "Stop play first" : "";
        };
        static constexpr std::string_view samples[]{"off", "spatial", "quality", "ssaa"};
        const auto renderingState = [](const Controller& app) {
            return std::format(R"({{"indirect":{},"aa":{}}})",
                               Quote(PreviewIndirectNames[unsigned(app.previewRendering.indirect)]),
                               Quote(samples[unsigned(app.previewRendering.aa)]));
        };
        add({.id="view.rendering", .label="Inspect rendering choices",
             .run=[=](Controller& app,const Arguments&) {return renderingState(app);}, .disabled=renderDisabled});
        static constexpr std::string_view methods[]{"Off", "Surface cache", "Irradiance probes", "Hybrid", "DDGI", "Split RC"};
        for (unsigned mode = 1; mode < std::size(PreviewIndirectNames); ++mode)
            add({.id="view.indirect." + std::string(PreviewIndirectNames[mode]),
                 .label="GI / " + std::string(methods[mode]), .access=Access::Edit,
                 .run=[=](Controller& app,const Arguments&) {
                     app.previewRendering.indirect = PreviewIndirect(mode);
                     app.previewLighting = PreviewLighting::Surface;
                     app.previewView = PreviewView::Lit;
                     app.Reflow();
                     return renderingState(app);
                 }, .disabled=[=](const Controller& app) -> std::string {
                     if (const auto reason = renderDisabled(app); !reason.empty()) return reason;
                     if (!(app.indirectMask & (1u << mode))) return "This project does not support this GI method";
                     return lightingDisabled(app);
                 }});
        for (unsigned i = 0; i < std::size(samples); ++i)
            add({.id="view.aa." + std::string(samples[i]), .label="Antialiasing / " + std::string(samples[i]),
                 .access=Access::Edit,
                 .run=[=](Controller& app,const Arguments&) {
                     app.previewRendering.aa = PreviewSampling(i);
                     return renderingState(app);
                 }, .disabled=renderDisabled});
        const auto surfaceState = [](const Controller& app) {
            const auto& q = app.previewRendering.surface;
            if (q.model == Scene::SurfaceModel::Atlas)
                return std::format(R"({{"model":"atlas","batches":{},"slices":{}}})", q.batches, q.slices);
            return std::format(R"({{"model":"patches","filter":{},"rays":{},"history":{},"accumulation":{}}})",
                               Quote(Scene::SurfaceFilters[unsigned(q.filter)]), q.rays, q.history,
                               Quote(q.settle ? "settle" : "live"));
        };
        const auto surfaceDisabled = [=](const Controller& app) -> std::string {
            if (const auto reason = renderDisabled(app); !reason.empty()) return reason;
            if (app.previewRendering.indirect != PreviewIndirect::Surface) return "Select surface GI first";
            if (app.previewRendering.surface.model == Scene::SurfaceModel::Default) return "No surface quality controls";
            return "";
        };
        add({.id="view.surface", .label="Inspect surface GI settings",
             .run=[=](Controller& app,const Arguments&) {return surfaceState(app);}, .disabled=surfaceDisabled});
        add({.id="view.surface.controls", .label="Toggle surface GI controls", .access=Access::Edit,
             .run=[](Controller& app,const Arguments&) {
                 app.lighting.surfaceOpen = !app.lighting.surfaceOpen;
                 app.Reflow();
                 return std::format(R"({{"expanded":{}}})", app.lighting.surfaceOpen);
             }, .disabled=surfaceDisabled});
        for (unsigned i = 0; i < std::size(SurfaceChoices); ++i)
        {
            const auto item = LightItem(unsigned(LightItem::PatchOriginal) + i);
            const auto model = item < LightItem::Batches4 ? Scene::SurfaceModel::Patches : Scene::SurfaceModel::Atlas;
            add({.id=std::string(SurfaceChoices[i].command),
                 .label="Surface GI / " + std::string(LightLabels[unsigned(item)]), .access=Access::Edit,
                 .run=[=](Controller& app,const Arguments&) {
                     SurfaceChoices[i].apply(app.previewRendering.surface);
                     return surfaceState(app);
                 }, .disabled=[=](const Controller& app) -> std::string {
                     if (const auto reason = surfaceDisabled(app); !reason.empty()) return reason;
                     return app.previewRendering.surface.model == model ? "" : "Requires a different surface GI provider";
                 }});
        }
        const auto shadowState = [](const Controller& app) {
            const auto& r = app.previewRendering;
            return std::format(R"({{"policy":"{}","size":{},"budget":{}}})",
                               r.fixedResolution ? "resolution" : "coverage", r.shadowSize, r.shadowBudget);
        };
        const auto shadowDisabled = [=](const Controller& app) -> std::string {
            if (!app.supportsLights) return "Select a project with local lighting";
            return renderDisabled(app);
        };
        add({.id="view.shadows", .label="Inspect local shadow settings",
             .run=[=](Controller& app,const Arguments&) { return shadowState(app); }, .disabled=shadowDisabled});
        for (const bool fixed : {false,true})
            add({.id=fixed ? "view.shadow.resolution" : "view.shadow.coverage",
                 .label=fixed ? "Shadows / Preserve resolution" : "Shadows / Preserve coverage", .access=Access::Edit,
                 .run=[=](Controller& app,const Arguments&) {
                     app.previewRendering.fixedResolution = fixed;
                     return shadowState(app);
                 }, .disabled=shadowDisabled});
        for (const unsigned size : {512u,1024u,2048u})
            add({.id="view.shadow." + std::to_string(size), .label="Shadows / " + std::to_string(size) + " px",
                 .access=Access::Edit,
                 .run=[=](Controller& app,const Arguments&) {
                     app.previewRendering.shadowSize = size;
                     return shadowState(app);
                 }, .disabled=shadowDisabled});
        add({.id="view.shadow.budget", .label="Limit shadowed local lights", .access=Access::Edit,
             .parameters={{"lights",Kind::Integer,"Number of local lights to shadow, 0 to 512",true}},
             .run=[=](Controller& app,const Arguments& args) {
                 app.previewRendering.shadowBudget = unsigned(Index(args,"lights",Scene::MaxLights+1));
                 return shadowState(app);
             }, .disabled=shadowDisabled});
        const auto pinnedDisabled = [=](const Controller& app) -> std::string {
            if (const auto reason = streamDisabled(app); !reason.empty()) return reason;
            return app.pinnedView ? "" : "Pin a view first";
        };
        add({.id="view.stream", .label="Inspect world streaming",
             .description="Current eye and pin in metres. Page counters reflect the last draw. Levels run fine to coarse.",
             .run=[](Controller& app,const Arguments&) {
                 const auto eye = [](const Camera& c) {
                     const auto p = c.Origin();
                     return std::format("[{},{},{}]", p.X(), p.Y(), p.Z());
                 };
                 const auto& s = app.previewStats;
                 const auto& n = s.levels;
                 return std::format(R"({{"eye":{},"pinnedEye":{},"overlay":{},"levels":[{},{},{},{},{},{}],)"
                                    R"("residentBytes":{},"peakBytes":{},"uploadedBytes":{},"pages":{},"selected":{},)"
                                    R"("visible":{},"pending":{},"fallback":{},"evictions":{},"transitions":{},"denied":{},)"
                                    R"("triangles":{},"stems":{},"proxies":{}}})",
                     eye(app.camera),app.pinnedView ? eye(app.pinnedCamera) : "null",unsigned(app.previewView),
                     n[0],n[1],n[2],n[3],n[4],n[5],s.arenaBytes,s.peakBytes,s.uploadBytes,s.pages,s.selected,
                     s.cells,s.pending,s.missed,s.evictions,s.transitions,s.denied,s.triangles,s.trees,s.proxies);
             }, .disabled=[](const Controller& app)->std::string { return app.Streaming() ? "" : "Requires a streamed preview"; }});
        add({.id="view.teleport", .label="Teleport to a world position",
             .description="Set the eye in metres. Omit Y to stand on the ground. Angles match scene camera keys.",
             .access=Access::Edit,
             .parameters={{"x",Kind::Number,"East in metres",true},{"z",Kind::Number,"South in metres",true},
                          {"y",Kind::Number,"Eye height above sea level"},
                          {"yaw",Kind::Number,"Radians from -Z toward +X"},{"pitch",Kind::Number,"Radians up from horizontal"}},
             .run=[](Controller& app,const Arguments& args) {
                 const auto x = Scalar(args,"x",0,-app.streamExtent[0],app.streamExtent[0]);
                 const auto z = Scalar(args,"z",0,-app.streamExtent[1],app.streamExtent[1]);
                 const auto y = Scalar(args,"y",1.62 + std::max(0.f,app.Ground(F32(x),F32(z))),-1e6,1e6);
                 auto c = app.camera;
                 c.yaw = -Scalar(args,"yaw",-c.yaw,-1e6,1e6);
                 c.pitch = -Scalar(args,"pitch",-c.pitch,-1.52,1.52);
                 c.focus = {};
                 c.focus = Math::Vector3D{x,y,z} - c.Origin();
                 app.land.running = false;
                 app.camera = c;
                 app.Reflow();
                 return CameraState(c);
             }, .disabled=streamDisabled});
        add({.id="view.pin", .label="Pin current view for streaming", .access=Access::Edit,
             .run=[](Controller& app,const Arguments&) {
                 app.pinnedCamera = app.camera;
                 app.pinnedView = true;
                 return CameraState(app.pinnedCamera);
             }, .disabled=streamDisabled});
        add({.id="view.swap", .label="Swap with pinned view", .access=Access::Edit,
             .run=[](Controller& app,const Arguments&) {
                 app.land.running = false;
                 std::swap(app.camera,app.pinnedCamera);
                 app.Reflow();
                 return CameraState(app.camera);
             }, .disabled=pinnedDisabled});
        add({.id="view.unpin", .label="Release pinned view", .access=Access::Edit,
             .run=[](Controller& app,const Arguments&) {
                 app.pinnedView = false;
                 return CameraState(app.camera);
             }, .disabled=pinnedDisabled});
        add({.id="view.nextKey", .label="Jump to next saved camera", .access=Access::Edit,
             .run=[](Controller& app,const Arguments&) {
                 const auto& keys = app.Document().Document().landscape.camera;
                 if (!keys.Size()) throw Error("No saved cameras");
                 const auto key = std::ranges::find_if(keys,[&](const auto& k){return k.tick > app.land.tick;});
                 app.land.running = false;
                 app.Seek(key == keys.end() ? keys[0].tick : key->tick);
                 app.Reflow();
                 return CameraState(app.camera);
             }, .disabled=streamDisabled});
        add({.id="view.setCamera", .label="Position camera", .access=Access::Edit,
             .parameters={{"x",Kind::Number,"Focus X in metres"},{"y",Kind::Number,"Focus Y in metres"},{"z",Kind::Number,"Focus Z in metres"},
                          {"yaw",Kind::Number,"Radians"},{"pitch",Kind::Number,"Radians in [-1.56,1.56]"},
                          {"distance",Kind::Number,"Metres in [0.01,100000]"},{"fov",Kind::Number,"Radians in [0.1,3]"}},
             .run=[](Controller& app,const Arguments& args) {
                 auto c = app.camera;
                 c.focus = Math::Vector3D{Scalar(args,"x",c.focus.X(),-1e6,1e6), Scalar(args,"y",c.focus.Y(),-1e6,1e6), Scalar(args,"z",c.focus.Z(),-1e6,1e6)};
                 c.distance = Scalar(args,"distance",c.distance,.01,1e5);
                 c.yaw = Scalar(args,"yaw",c.yaw,-1e6,1e6);
                 c.pitch = Scalar(args,"pitch",c.pitch,-1.56,1.56);
                 c.fov = Scalar(args,"fov",c.fov,.1,3.);
                 app.land.running = false;
                 app.camera = c;
                 app.Reflow();
                 return CameraState(c);
             }});
        add({.id="timeline.seek", .label="Seek camera track", .access=Access::Edit,
             .parameters={{"tick",Kind::Number,"Position on the 60 Hz track",true}},
             .run=[](Controller& app,const Arguments& args) {
                 const auto tick = Scalar(args,"tick",0,0,app.TrackLength());
                 app.land.running = false;
                 app.Seek(tick);
                 return CameraState(app.camera);
             }, .disabled=[](const Controller& app){return Unavailable(app,A::Timeline);}, .action=A::Timeline});
        const auto byId = [&](A action, std::string key, std::string label) {
            add({.id=std::move(key), .label=label, .access=Access::Edit,
                 .parameters={{"id",Kind::Id,action == A::Fold ? "Object ID" : "Mesh asset ID",true}},
                 .run=[=](Controller& app,const Arguments& args) {
                     const auto id = ReadId(*args.Find("id")->TryString());
                     if (action == A::Fold ? !app.Document().Find(id) : !app.Scene().pack.Mesh({id}))
                         throw Error("Unknown target ID");
                     return execute(app,action,id);
                 }, .action=action});
        };
        byId(A::Fold,"hierarchy.fold","Toggle hierarchy branch");
        byId(A::Asset,"assets.choose","Select mesh asset");
        byId(A::AssetUse,"assets.next","Frame next mesh use");
        add({.id="editor.filter", .label="Filter hierarchy or assets", .access=Access::Edit,
             .parameters={{"panel",Kind::String,"tree or assets",true},{"text",Kind::String,"Search or empty to clear",true}},
             .run=[](Controller& app,const Arguments& args) {
                 const auto panel = PanelId(app, args);
                 if (panel != Panel::Tree && panel != Panel::Assets) throw Error("Expected tree or assets");
                 const auto text = *args.Find("text")->TryString();
                 if (text.size() > 256) throw Error("Filter exceeds 256 bytes");
                 (panel == Panel::Tree ? app.m_scene->treeFilter : app.m_scene->assetFilter) = text;
                 app.m_scene->Filter();
                 app.Reflow();
                 return "{}";
             }});
        add({.id="project.list", .label="List workspace projects",
             .run=[](Controller& app,const Arguments&) {
                 std::string list;
                 for (const auto& source : app.sources)
                 {
                     if (!list.empty()) list += ',';
                     list += Quote(source.name);
                 }
                 return "{\"projects\":[" + list + "]}";
             }});
        add({.id="project.job", .label="Start project job", .description="Execute a trusted project task",
             .access=Access::Jobs, .parameters={{"index",Kind::Integer,"0 validate, 1 cook, 2 build, 3 launch, 4 package",true}},
             .run=[=](Controller& app,const Arguments& args) {
                 if (app.jobs.Running()) throw Error("Another task is running");
                 execute(app,A::ProjectJob,Index(args,"index",5));
                 if (!app.jobs.Running()) throw Error(app.message);
                 return Job(app);
             }, .disabled=[](const Controller& app){return app.jobs.Enabled() ? "" : "No trusted project tools";}, .action=A::ProjectJob});
        add({.id="project.status", .label="Inspect latest project job",
             .run=[](Controller& app,const Arguments&) {return Job(app);}});
        add({.id="project.cancel", .label="Stop project job", .access=Access::Jobs,
             .parameters={{"jobId",Kind::Id,"Running job ID",true}},
             .run=[=](Controller& app,const Arguments& args) {
                 if (!app.jobs.Running() || app.jobs.serial != ReadId(*args.Find("jobId")->TryString()))
                     throw Error("Job is no longer active");
                 execute(app,A::ProjectJob,UInt64(JobAction::Stop));
                 return Job(app);
             }});
        add({.id="view.events", .label="Inspect diagnostic events",
             .parameters={{"minimum",Kind::String,"info, warn or error"},{"subsystem",Kind::String,"Filter by source"}},
             .run=[](Controller&,const Arguments& args) {
                 const auto level = args.Find("minimum") ? *args.Find("minimum")->TryString() : "info";
                 if (level != "info" && level != "warn" && level != "error") throw Error("Unknown severity");
                 const auto tag = args.Find("subsystem") ? *args.Find("subsystem")->TryString() : "";
                 auto minimum = level == "warn" ? Log::LogLevel::Warn : level == "error" ? Log::LogLevel::Error : Log::LogLevel::Info;
                 return std::format(R"({{"events":{}}})", Graphics::DiagnosticLog::Current().Events(minimum, tag));
             }});
        add({.id="view.report", .label="Save issue report", .access=Access::Save,
             .run=[](Controller& app,const Arguments&) -> std::string {
                 if (!Graphics::DiagnosticLog::Current().Export()) throw Error("Could not write issue report");
                 app.message = "Issue report saved";
                 return R"({"saved":true})";
             }, .shortcut="F4"});
        add({.id="view.diagnostics", .label="Inspect frame metrics",
             .run=[](Controller& app,const Arguments&) {
                 std::string passes;
                 if (app.previewLit)
                 {
                     const auto& s = app.previewStats;
                     for (unsigned i = 0; i < std::min<std::size_t>(s.passCount, s.passes.size()); ++i)
                     {
                         if (i) passes += ',';
                         const auto& p = s.passes[i];
                         passes += std::format(R"({{"name":{},"us":{},"queue":{}}})",Quote(p.name),p.us,p.queue);
                     }
                     return std::format(R"({{"provider":{},"available":{},"frame":{},"draws":{},"uploadBytes":{},)"
                         R"("visible":{},"tested":null,"triangles":{},"trees":{},"residentBytes":{},"pending":{},)"
                         R"("revision":{},"editPresentMs":{},"cpuMs":{},"gpuTimers":{},"gpuUs":{},"gpuAge":{},"missedTimings":{},)"
                         R"("lightOverflow":null,"passes":[{}],"capture":0,"selectedPass":0}})",
                         Quote(s.provider ? s.provider : "plugin"), s.frame != 0, s.frame,
                         s.hasDraws ? std::to_string(s.draws) : "null", s.uploadBytes, s.cells, s.triangles,
                         s.trees, s.arenaBytes, s.pending, s.revision,
                         app.lastLandscapePresentMs >= 0 ? std::to_string(app.lastLandscapePresentMs) : "null", s.cpuMs, s.hasGpuTimers,
                         s.gpuUs >= 0 ? std::to_string(s.gpuUs) : "null",
                         s.gpuFrame ? std::to_string(s.frame-s.gpuFrame) : "null", s.missedTimings, passes);
                 }
                 for (const auto& p : app.metrics.passes)
                 {
                     if (!passes.empty()) passes += ',';
                     passes += std::format(R"({{"name":{},"us":{}}})",Quote(p.name),p.us);
                 }
                 return std::format(R"({{"provider":"cooked","available":{},"draws":{},"uploadBytes":{},"visible":{},"tested":{},"passes":[{}],"capture":{},"selectedPass":{}}})",
                     app.metrics.passes.Size() != 0,app.metrics.draws,app.metrics.uploadBytes,app.metrics.visible,app.metrics.tested,passes,app.capture.frame,app.capture.selected);
             }, .disabled=[](const Controller& app){return Unavailable(app,A::Overlay);}});
    }
}
