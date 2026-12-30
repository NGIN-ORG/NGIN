#include <NGIN/Graphics/DiagnosticLog.hpp>
#include "Display.hpp"

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <algorithm>
#include <charconv>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Editor;
    namespace fs = std::filesystem;

    auto Read(const fs::path& path) -> Text::String
    {
        IO::LocalFileSystem files;
        const auto text = path.generic_u8string();
        auto bytes = IO::ReadAllText(files, IO::Path(std::string_view(reinterpret_cast<const char*>(text.data()), text.size())));
        if (!bytes) throw std::runtime_error(path.string() + ": " + bytes.error().message.CStr());
        return std::move(*bytes);
    }

    struct Tools
    {
        fs::path cli, root;
        std::vector<std::pair<std::string,fs::path>> documents;
        std::string openView;
        bool expose{}, noLandscape{};
        std::vector<ExtensionSource> extensions;
        std::string plan;
        std::optional<Math::Vector2D> point;
    };

    auto Sources(int argc, char** argv, Options& options, bool& inspect, bool& terrain, Tools& tools)
        -> Containers::Vector<Source>
    {
        fs::path scene, pack, workspace, extra, extraPack, extraProject, extraOutput;
        Containers::Vector<fs::path> snapshots;
        bool flat = false, openExtra = false;
        Pipeline extraPipeline = Pipeline::ThreeD;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg = argv[i];
            const auto next = [&]() -> const char* {
                if (++i >= argc || !*argv[i]) throw std::runtime_error("Missing value for " + std::string(arg));
                return argv[i];
            };
            if (arg == "--scene") scene = next();
            else if (arg == "--pack") pack = next();
            else if (arg == "--workspace") workspace = next();
            else if (arg == "--product") snapshots.EmplaceBack(next());
            else if (arg == "--extra-3d" || arg == "--extra-2d")
            {
                if (!extra.empty()) throw std::runtime_error("Specify only one extra scene");
                extraPipeline = arg == "--extra-2d" ? Pipeline::TwoD : Pipeline::ThreeD;
                extra = next();
                extraPack = next();
            }
            else if (arg == "--extra-project")
            {
                if (!extraProject.empty()) throw std::runtime_error("Specify only one preview project");
                extraProject = next();
                extraOutput = next();
            }
            else if (arg == "--project-tools")
            {
                if (!tools.cli.empty()) throw std::runtime_error("Specify only one project toolchain");
                tools.cli = next();
                tools.root = next();
            }
            else if (arg == "--shader-path")
            {
                if (!options.shaderPath.empty()) throw std::runtime_error("Specify only one live shader");
                options.shaderPath = next();
                if (!options.shaderPath.is_absolute() || options.shaderPath.extension() != ".hlsl" ||
                    options.shaderPath.stem().extension() != ".ps")
                    throw std::runtime_error("--shader-path requires an absolute path to a trusted .ps.hlsl source");
            }
            else if (arg == "--extension") tools.extensions.push_back({next(),next()});
            else if (arg == "--expose-extensions") tools.expose = true;
            else if (arg == "--no-landscape") tools.noLandscape = true;
            else if (arg == "--document") tools.documents.push_back({next(),next()});
            else if (arg == "--open-view") tools.openView = next();
            else if (arg == "--preview-library")
            {
                if (!options.previewLibrary.empty()) throw std::runtime_error("Specify only one preview library");
                options.previewLibrary = next();
                if (!options.previewLibrary.is_absolute())
                    throw std::runtime_error("--preview-library requires an absolute path to a trusted native module");
            }
            else if (arg == "--open-extra") openExtra = true;
            else if (arg == "--2d") flat = true;
            else if (arg == "--vulkan") options.d3d12 = false;
#ifdef _WIN32
            else if (arg == "--d3d12") options.d3d12 = true;
#endif
            else if (arg == "--validation") options.device.validation = true;
            else if (arg == "--allow-software") options.device.allowSoftware = true;
            else if (arg == "--inspect-scene") inspect = true;
            else if (arg == "--commands") options.commands.stdio = true;
            else if (arg == "--commands-live") options.commands.pipe = next();
            else if (arg == "--palette") options.paletteQuery = next();
            else if (arg == "--terrain-tool") tools.plan = next();
            else if (arg == "--terrain-at" || arg == "--terrain-drag")
            {
                const auto read = [&](double extent) {
                    const std::string_view input = next();
                    double n{};
                    const auto result = std::from_chars(input.data(),input.data()+input.size(),n);
                    if (result.ec != std::errc{} || result.ptr != input.data()+input.size() || !(std::abs(n) <= extent))
                        throw std::runtime_error("Expected a terrain point inside world bounds");
                    return n;
                };
                (arg == "--terrain-at" ? tools.point : options.planDrag) = Math::Vector2D{read(1536),read(2560)};
            }
            else if (arg == "--asset-page")
            {
                options.assetPage = next();
                if (options.assetPage != "material" && options.assetPage != "graph" && options.assetPage != "mesh")
                    throw std::runtime_error("--asset-page requires material, graph or mesh");
            }
            else if (arg == "--allow-edit" || arg == "--allow-save" || arg == "--allow-destructive" || arg == "--allow-jobs")
            {
                const auto grant = arg == "--allow-edit" ? Access::Edit : arg == "--allow-save" ? Access::Save :
                                   arg == "--allow-destructive" ? Access::Destructive : Access::Jobs;
                options.commands.grants = Access(unsigned(options.commands.grants) | unsigned(grant));
            }
            else if (arg == "--verify") options.verify = true;
            else if (arg == "--verify-play") options.verifyPlay = true;
            else if (arg == "--verify-edit") options.verifyEdit = true;
            else if (arg == "--verify-docking") options.verifyDocking = true;
            else if (arg == "--post-panel") options.postPanel = true;
            else if (arg == "--lights-panel") options.lightsPanel = true;
            else if (arg == "--terrain-layout") terrain = true;
            else if (arg == "--capture") options.capture = next();
            else if (arg == "--capture-frame")
            {
                const std::string_view s = next();
                auto r = std::from_chars(s.data(), s.data() + s.size(), options.captureFrame);
                if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || !options.captureFrame || options.captureFrame > 256)
                    throw std::runtime_error("Choose a capture frame from 1 to 256");
            }
            else if (arg == "--frames")
            {
                const std::string_view s = next();
                auto r = std::from_chars(s.data(), s.data() + s.size(), options.frames);
                if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || !options.frames)
                    throw std::runtime_error("Use a positive frame limit");
            }
            else throw std::runtime_error("Unknown editor option " + std::string(arg));
        }
        const auto& commands = options.commands;
        if (options.captureFrame && (options.capture.empty() || options.previewLibrary.empty() || options.verify))
            throw std::runtime_error("Use --capture-frame with --capture and a preview library without verification");
        if (commands.stdio && (!commands.pipe.empty() || !options.shaderPath.empty() || !options.previewLibrary.empty()))
            throw std::runtime_error("Headless commands cannot load a live editor or preview");
        if (commands.stdio || !commands.pipe.empty())
        {
            if (inspect || options.verify || options.verifyEdit || options.verifyDocking || options.verifyPlay ||
                !options.capture.empty() || options.frames) throw std::runtime_error("Choose a single editor host mode");
        }
        else if (commands.grants != Access::Read)
            throw std::runtime_error("Access grants require an explicit command host");
        if ((options.postPanel || options.lightsPanel) && ((options.postPanel && options.capture.empty()) ||
            commands.stdio || inspect || flat || options.verify || options.verifyEdit || options.verifyPlay || options.verifyDocking ||
            !options.paletteQuery.empty() || !options.assetPage.empty() || (options.postPanel && options.lightsPanel)))
            throw std::runtime_error("Use --lights-panel in a 3D window or capture, or --post-panel in a 3D capture, without other views");
        if (!options.paletteQuery.empty() && (options.capture.empty() || options.verify))
            throw std::runtime_error("--palette requires --capture without verification");
        if (!options.assetPage.empty() && (options.capture.empty() || options.verify || !options.paletteQuery.empty()))
            throw std::runtime_error("--asset-page requires --capture without verification or a palette");
        options.device.presentation = !options.verify && options.capture.empty() && !inspect && !commands.stdio;
        if (options.verifyEdit)
        {
            if (!options.device.presentation || options.verifyPlay || options.verifyDocking || options.frames || terrain ||
                !options.previewLibrary.empty() || !options.shaderPath.empty())
                throw std::runtime_error("--verify-edit is a standalone cooked viewport test");
            options.frames = 1 + Options::WarmupCycles + Options::TestCycles;
        }
        if (options.verifyPlay)
        {
            if (!options.device.presentation || options.verifyDocking || options.frames || terrain)
                throw std::runtime_error("--verify-play is a standalone window test");
            options.frames = 2 * (Options::WarmupCycles + Options::TestCycles);
        }
        if (options.verifyDocking)
        {
            if (!options.device.presentation || options.frames)
                throw std::runtime_error("--verify-docking is a standalone window test");
            options.frames = 24;
        }
        if (options.planDrag && (!tools.point || options.capture.empty()))
            throw std::runtime_error("--terrain-drag requires --terrain-at and --capture");
        if ((!tools.plan.empty() || tools.point) && !terrain)
            throw std::runtime_error("Terrain tools require --terrain-layout");
        if (terrain && (options.verify || options.verifyDocking || inspect || flat || commands.stdio))
            throw std::runtime_error("--terrain-layout requires a 3D window or capture");
        if (options.device.presentation && !options.frames && !terrain)
        {
            const auto directory = workspace.empty() ? fs::current_path() : fs::absolute(workspace).parent_path();
            options.layout = directory / ".ngin-editor-layout";
        }
        if ((options.frames && !options.device.presentation) || (inspect && (options.verify || !options.capture.empty())))
            throw std::runtime_error("Choose one of inspection, offscreen verification/capture or windowed playback");

        if ((!extra.empty() && workspace.empty()) || (openExtra && (extra.empty() || flat)))
            throw std::runtime_error("--extra-2d or --extra-3d takes a scene and pack beside workspace products");
        if (!tools.cli.empty() && workspace.empty())
            throw std::runtime_error("--project-tools needs a trusted workspace");
        if (!extraProject.empty() && extra.empty())
            throw std::runtime_error("--extra-project needs --extra-2d or --extra-3d");
        Containers::Vector<Source> sources;
        if (!workspace.empty() && snapshots.Size() && scene.empty() && pack.empty())
        {
            const auto workspaceText = Read(workspace);
            const auto projects = ReadWorkspace(workspaceText.View());
            for (const auto& snapshot : snapshots)
            {
                const auto bytes = Read(snapshot);
                const auto& project = ResolveProduct(projects, bytes.View());
                const auto files = ResolveScene(project, bytes.View());
                sources.PushBack({project.name.CStr(), files, project.pipeline});
                if (flat && project.pipeline == Pipeline::TwoD && sources.Size() > 1)
                    std::swap(sources[0], sources[sources.Size() - 1]);
            }
            if (!extra.empty())
            {
                auto files = extraProject.empty() ? SceneFiles{extra, extraPack} :
                    ResolvePreview(workspaceText.View(), Read(extraProject).View(), extra, extraPack, extraOutput, extraPipeline);
                sources.PushBack({extra.stem().stem().string(), std::move(files), extraPipeline});
                if (openExtra) std::rotate(sources.begin(), sources.end() - 1, sources.end());
            }
        }
        else if (!scene.empty() && !pack.empty() && workspace.empty() && !snapshots.Size())
            sources.PushBack({scene.filename().string(), {scene, pack}, flat ? Pipeline::TwoD : Pipeline::ThreeD});
        else throw std::runtime_error("Supply --workspace workspace.json --product product.json or --scene file --pack file [--2d]");
        if (!options.shaderPath.empty() && (inspect || std::ranges::none_of(sources, [](const Source& source)
            { return source.pipeline == Pipeline::ThreeD; })))
            throw std::runtime_error("--shader-path needs a 3D source and a display");
        if (!options.previewLibrary.empty())
        {
            if (inspect || (extra.empty() && scene.empty()))
                throw std::runtime_error("--preview-library needs a --scene, --extra-2d or --extra-3d source and a display");
            options.previewScene = extra.empty() ? scene : extra;
        }
        return sources;
    }

    void Report(const Controller& app)
    {
        std::cout << "id,mesh,meshRevision,texture,textureRevision,m00,m01,m02,m03,m10,m11,m12,m13,m20,m21,m22,m23,red,green,blue,opacity\n"
                  << std::setprecision(17);
        for (const auto& item : app.Snapshot().objects)
        {
            const auto mesh = *app.Scene().pack.Mesh(item.mesh);
            const auto texture = *app.Scene().pack.Texture(mesh.texture);
            std::cout << item.id << ',' << item.mesh.value << ',' << mesh.revision << ','
                      << mesh.texture.value << ',' << texture.revision;
            for (UIntSize i = 0; i < 12; ++i) std::cout << ',' << item.current.Data()[i];
            for (const auto channel : item.tint.channels) std::cout << ',' << channel;
            std::cout << '\n';
        }
    }
}

int main(int argc, char** argv)
try
{
    NGIN::Editor::Options options;
    bool inspect{}, terrain{};
    Tools tools;
    NGIN::Editor::Controller app(Sources(argc, argv, options, inspect, terrain, tools));
    app.EnableLandscape(!tools.noLandscape);
    if (terrain && !app.landscapeTools) throw std::runtime_error("Terrain layout requires the Landscape workspace");
    app.commands.windowed = !options.commands.stdio;
    app.extensions.Attach(app, tools.extensions, {}, tools.expose);
    for (const auto& [type,file] : tools.documents) app.extensions.Open(type,file);
    if (!tools.extensions.empty() && app.commands.windowed)
    {
        app.ui.Attach(app);
        if (!tools.openView.empty()) app.ui.Show(app,tools.openView);
    }
    options.device.diagnostic = &Graphics::DiagnosticLog::Validation;
    auto& log = Graphics::DiagnosticLog::Current();
    log.Configure(argv[0], app.sources[app.active].files.scene, std::format("editor validation={} preview={}",
        options.device.validation, !options.previewLibrary.empty()));
    if (!tools.cli.empty()) app.jobs.Configure(tools.cli, tools.root);
    if (terrain)
    {
        app.Invoke(Action::Arrange, UInt64(Arrangement::Terrain));
        if (app.land.plan.open) app.Invoke(Action::Select);
        if (tools.point)
        {
            app.land.center = *tools.point;
            app.land.plan.x = float(tools.point->X());
            app.land.plan.z = float(tools.point->Y());
        }
        if (!tools.plan.empty())
        {
            const auto index = std::ranges::find(WorldTools::Tools,tools.plan,&WorldTools::Tool::command);
            if (index > WorldTools::Tools + UIntSize(WorldTools::Button::Ground))
                throw std::runtime_error("Choose road, river, lake, habitat, why, shape, rules or ground");
            app.Invoke(Action::WorldTool, UInt64(index - WorldTools::Tools));
        }
    }
    if (inspect) Report(app);
    else if (options.commands.stdio) CommandHost(app, options.commands).Serve();
    else Run(app, options);
    if (!tools.extensions.empty() && app.commands.windowed) app.ui.Detach(app);
    app.extensions.Shutdown();
    if (NGIN::Graphics::DiagnosticLog::ExportOnExit())
        if (!log.Export()) std::cerr << "Issue report export failed\n";
    return 0;
}
catch (const std::exception& e)
{
    NGIN::Graphics::DiagnosticLog::Current().Record("application", NGIN::Log::LogLevel::Error, e.what());
    if (NGIN::Graphics::DiagnosticLog::ExportOnExit())
        (void)NGIN::Graphics::DiagnosticLog::Current().Export();
    std::cerr << "NGIN.Editor: " << e.what() << '\n';
    return 1;
}
