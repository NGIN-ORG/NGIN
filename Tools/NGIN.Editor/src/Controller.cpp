#include "Controller.hpp"

#include <NGIN/Assets/Cook.hpp>
#include <NGIN/Editor/Inspector.hpp>
#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <NGIN/Math/Decomposition.hpp>
#include <numbers>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using Key = Platform::Key;
        using Math::Vector2D;
        using Math::Vector3D;

        auto Path(const std::filesystem::path& path) -> IO::Path
        {
            const auto utf8 = path.generic_u8string();
            return IO::Path(std::string_view(reinterpret_cast<const char*>(utf8.data()), utf8.size()));
        }

        auto Load(Containers::Vector<Byte>& storage, const std::filesystem::path& path) -> Assets::PackView
        {
            IO::LocalFileSystem files;
            auto bytes = IO::ReadAllBytes(files, Path(path));
            if (!bytes) throw std::runtime_error(path.filename().string() + ": " + bytes.error().message.CStr());
            storage = std::move(*bytes);
            auto pack = Assets::PackView::Open({storage.data(), storage.Size()});
            if (!pack) throw std::runtime_error(std::string(pack.error()));
            return *pack;
        }

        auto MeshIds(const Assets::PackView& pack) -> Containers::Vector<UInt64>
        {
            Containers::Vector<UInt64> ids;
            for (UIntSize i = 0; i < pack.Count(); ++i)
            {
                const auto id = *pack.IdAt(i);
                if (pack.Mesh(id)) ids.PushBack(id.value);
            }
            return ids;
        }

        auto Hierarchy(const Scene::Document& document) -> Containers::Vector<Row>
        {
            using Children = Containers::Vector<const Scene::Object*>;
            Containers::FlatHashMap<UInt64, Children> children;
            for (const auto& object : document.objects) children[object.parent].PushBack(&object);
            struct Level { UInt64 parent; UIntSize index; };
            Containers::Vector<Level> stack;
            stack.PushBack({0, 0});
            Containers::Vector<Row> rows(document.objects.Size());
            while (stack.Size())
            {
                auto& level = stack[stack.Size() - 1];
                const auto* list = children.GetPtr(level.parent);
                if (!list || level.index == list->Size())
                {
                    stack.PopBack();
                    continue;
                }
                const auto& object = *(*list)[level.index++];
                auto name = std::string(object.Name());
                if (name.empty()) name = std::format("{} {}", object.mesh.value ? "Mesh" : "Group", object.id);
                rows.PushBack({object.id, stack.Size() - 1, std::move(name), children.Contains(object.id)});
                stack.PushBack({object.id, 0});
            }
            return rows;
        }
    }

    OpenScene::OpenScene(const Source& source) : pack(Load(storage, source.files.pack))
    {
        recipes.Open(source.files.scene, Raw());
        pack = recipes.View(Raw());
        if (auto r = session.Open(Path(source.files.scene), pack); !r) throw std::runtime_error(r.error().CStr());
        meshes = MeshIds(pack);
        Rebuild();
        Refresh();
        if (edit.objects.Size()) (void)session.Select(edit.objects[0].id);
    }

    auto OpenScene::MeshName(UInt64 id) const -> std::string
    {
        const auto* path = imported.GetPtr(id);
        if (!path) return std::format("Mesh {}", id);
        const auto stem = std::string_view(*path).substr(0, path->size() - std::string_view(".asset.json").size());
        return std::format("{}   /   {}", stem.substr(stem.rfind('/') + 1), id);
    }

    auto OpenScene::ReloadAssets(const Source& source, bool reimport) -> UIntSize
    {
        namespace fs = std::filesystem;
        const auto& files = source.files;
        Containers::Vector<Byte> incoming;
        decltype(imported) names;
        UIntSize reused{};
        if (reimport)
        {
            if (!files.assetInputs.Size() || files.boundary.empty())
                throw std::runtime_error("No asset sources in this project snapshot");
            IO::LocalFileSystem local;
            Containers::Vector<IO::Path> inputs;
            const auto root = fs::canonical(files.boundary);
            for (const auto& relative : files.assetInputs)
            {
                const auto resolved = fs::canonical(root / relative);
                const auto path = resolved.lexically_relative(root);
                if (path.empty() || *path.begin() == ".." || !fs::is_regular_file(resolved))
                    throw std::runtime_error("Asset source outside the project or not a file");
                inputs.PushBack(Path(resolved));
            }
            auto result = Assets::Cook(local, {inputs.data(), inputs.Size()}, {storage.data(), storage.Size()});
            if (!result) throw std::runtime_error(result.error().CStr());
            incoming = std::move(result->bytes);
            reused = result->reused;
            for (UIntSize i = 0; i < inputs.Size(); ++i)
                names[result->sourceIds[i].value] = Path(files.assetInputs[i]).View();
        }
        const auto candidate = reimport ? *Assets::PackView::Open({incoming.data(), incoming.Size()}) :
                                          Load(incoming, files.pack);
        if (auto valid = session.ValidateAssets(candidate); !valid) throw std::runtime_error(valid.error().CStr());
        auto ids = MeshIds(candidate);
        recipes.Reimport({incoming.data(), incoming.Size()});
        storage = std::move(incoming);
        pack = recipes.View(Raw());
        meshes = std::move(ids);
        imported = std::move(names);
        Filter();
        return reused;
    }

    void OpenScene::Filter()
    {
        const auto match = [](std::string_view text, std::string_view query) {
            const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
            return !std::ranges::search(text, query, {}, fold, fold).empty();
        };
        // Search the full hierarchy, including hidden descendants. Clearing
        // the search restores the same disclosure state as before.
        visibleRows.Clear();
        UIntSize hiddenDepth = rows.Size();
        for (UIntSize i = 0; i < rows.Size(); ++i)
        {
            const auto& row = rows[i];
            if (treeFilter.empty())
            {
                if (row.depth > hiddenDepth) continue;
                hiddenDepth = row.branch && folded.Contains(row.id) ? row.depth : rows.Size();
            }
            else if (!match(row.name, treeFilter) && !match(std::to_string(row.id), treeFilter)) continue;
            visibleRows.PushBack(i);
        }
        visibleMeshes.Clear();
        for (const auto mesh : meshes)
            if (assetFilter.empty() || match(MeshName(mesh), assetFilter))
                visibleMeshes.PushBack(mesh);
    }

    void OpenScene::Rebuild()
    {
        rows = Hierarchy(session.Document());
        Filter();
        structure = session.StructureRevision();
        prefabRoot = prefabSource = 0;
        prefabProject.clear();
        edit.objects.Clear();
        meshUses.Clear();
        // Transform commands never change membership or draw order.
        for (const auto& object : session.Document().objects)
            if (object.mesh.value)
            {
                edit.objects.PushBack({object.id, object.mesh, {}, {}});
                ++meshUses[object.mesh.value];
            }
        std::ranges::sort(edit.objects, {}, &World::Instance::id);
    }

    void OpenScene::Refresh()
    {
        const auto root = session.PrefabRoot(session.Selected());
        if (root != prefabRoot)
        {
            prefabRoot = root;
            prefabSource = root ? session.PrefabSource(root) : 0;
            prefabProject = root ? session.PrefabProject(root).View() : std::string_view{};
        }
        for (auto& instance : edit.objects)
        {
            instance.previous = instance.current = session.WorldTransform(instance.id).value();
            instance.tint = session.Find(instance.id)->tint;
        }
    }

    Controller::Controller(Containers::Vector<Source> projects) : sources(std::move(projects))
    {
        if (!sources.Size()) throw std::runtime_error("No scene products supplied");
        Resize(1408, 832);
        Open(0);
    }

    void Controller::EnableLandscape(bool enabled)
    {
        if (enabled && HasLandscapeWorkspace) return;
        // Startup policy. Do this before installing third-party contributions.
        landscapeTools = false;
        commands.Retire("@landscape");
        land = {};
        Reflow();
    }

    auto Controller::Title() const -> std::string
    {
        const auto name = Document().Document().Name();
        return name.empty() ? sources[active].files.scene.filename().string() : std::string(name);
    }

    auto Controller::Snapshot() const -> const World::Snapshot&
    {
        return m_play ? m_frame : m_scene->edit;
    }

    auto Controller::Pick(Math::Vector2D point) -> UInt64
    {
        previewHit = {};
        if (!viewport.Contains(point)) return 0;
        if (previewLit && previewPick && previewContext)
        {
            const auto eye = camera.Origin();
            const auto ray = Math::TryNormalize(camera.Direction(viewport, point));
            PreviewHit hit;
            if (ray && previewPick(previewContext, {{eye.X(), eye.Y(), eye.Z()}, {ray->X(), ray->Y(), ray->Z()}}, hit))
            {
                if (hit.tree && Streaming())
                {
                    const auto p = Math::Vector3D{hit.position[0], hit.position[1], hit.position[2]};
                    if (const auto nearer = camera.Pick(viewport, point, Snapshot(), m_scene->pack, Math::Distance(p, eye)))
                        return nearer;
                }
                if (!hit.object || Document().Find(hit.object)) previewHit = hit;
                return previewHit.object;
            }
        }
        return camera.Pick(viewport, point, Snapshot(), m_scene->pack);
    }

    auto Controller::PlayPose(UInt64 id) const -> Utilities::Optional<Math::AffineMatrix3D>
    {
        if (!m_play) return {};
        if (!previewPlay) return m_play->LocalTransform(id);
        const auto find = [&](UInt64 object) {
            return std::ranges::find(m_frame.objects, object, &World::Instance::id);
        };
        const auto item = find(id);
        if (item == m_frame.objects.end()) return m_play->LocalTransform(id);
        const auto* source = Document().Find(id);
        if (!source || !source->parent) return item->current;

        // Providers publish world poses. Keep Pose writes a local transform.
        auto parent = Document().WorldTransform(source->parent);
        if (!parent) return {};
        const auto simulated = find(source->parent);
        if (simulated != m_frame.objects.end()) *parent = simulated->current;
        const auto inverse = Math::TryInverse(*parent);
        if (!inverse) return {};
        return *inverse * item->current;
    }

    auto Controller::Properties() const -> Fields
    {
        if (m_play)
            if (const auto local = PlayPose(Document().Selected())) return Inspect(*local, matrix);
        const auto* object = Document().Find(Document().Selected());
        return object ? Inspect(object->local, matrix) : Fields{};
    }

    auto Controller::Pivot() const -> Vector3D
    {
        if (auto pose = Document().WorldTransform(Document().Selected())) return pose->Translation();
        return {};
    }

    void Controller::EnableRecovery()
    {
        m_recovery = true;
        const auto status = m_scene->session.ProbeRecovery(m_scene->pack);
        m_recoveryBlocked = !status || *status != Session::Recovery::None;
        if (!status) message = std::string("Recovery unavailable. ") + status.error().CStr();
        else if (m_recoveryBlocked)
        {
            m_recoveryConflict = *status == Session::Recovery::Conflict;
            m_pending = Action::OpenCopy;
            message.clear();
            Reflow();
        }
    }

    void Controller::RecoveryChoice(Action action)
    {
        auto& doc = m_scene->session;
        if (action == Action::Cancel)
        {
            m_pending = {};
            message = "Draft kept. Save your changes manually or reload to review the draft";
        }
        else if (action == Action::ForgetDraft)
        {
            if (auto removed = doc.DiscardRecovery(); !removed) { m_commandFailed = true; message = removed.error().CStr(); return; }
            m_recoveryBlocked = false;
            m_pending = {};
            message.clear();
        }
        else if (action == Action::OpenCopy)
        {
            namespace fs = std::filesystem;
            try
            {
                Source copy = sources[active];
                // A recovery file is a new document. It cannot inherit build
                // authority or the explicitly selected native preview plugin.
                copy.files.manifest.clear();
                copy.files.output.clear();
                const auto source = copy.files.scene;
                auto stem = source.stem();
                if (stem.extension() == ".scene") stem = stem.stem();
                for (UInt32 i = 1; i <= 1000; ++i)
                {
                    auto file = stem;
                    file += std::format(".recovered-{}.scene.json", i);
                    copy.files.scene = source.parent_path() / file;
                    if (fs::exists(copy.files.scene)) continue;
                    if (auto result = doc.RecoverAs(Path(copy.files.scene), m_scene->pack); !result)
                    {
                        m_commandFailed = true;
                        message = result.error().CStr();
                        return;
                    }
                    copy.name = std::format("{} (recovered {})", copy.name, i);
                    sources.PushBack(std::move(copy));
                    try { Open(sources.Size() - 1, true); }
                    catch (...) { sources.PopBack(); throw; }
                    Reflow();
                    return;
                }
                message = "Cannot find a free recovery file name";
            }
            catch (const std::exception& e) { message = e.what(); }
            m_commandFailed = true;
        }
        Reflow();
    }

    void Controller::Open(UIntSize index, bool recovered)
    {
        auto next = std::make_unique<OpenScene>(sources[index]);
        message = recovered ? "Recovered a separate copy. Save applies only to the copy" : "";
        if (m_recovery && m_scene && (recovered || (!m_recoveryBlocked && Document().Dirty())))
            if (auto result = m_scene->session.DiscardRecovery(); !result) message = result.error().CStr();
        m_pending = {};
        m_scene = std::move(next);
        ++m_documentSerial;
        m_lastCommit = {};
        ++m_generation;
        active = index;
        m_pointer = Pointer::Idle;
        m_click = m_hover = {};
        context = {};
        tip = {};
        speedHint = 0;
        land = {};
        land.plan.open = landscapeTools && Document().Document().landscape.world.id != 0;
        tileBrush = erasing = false;
        capture = {};
        detailsOffset = detailsLimit = 0;
        metrics = {};
        overlay = {};
        frozen = false;
        previewLit = previewAvailable = flying = false;
        supportsWeather = false;
        supportsPostProcessing = freezeExposure = false;
        supportsLights = supportsSurfaceGI = false;
        postDebug = 0;
        previewWeather = {};
        supportsStreamLighting = supportsSunViews = false;
        landscapeSupported = true;
        previewLighting = {};
        previewRendering = {};
        supportsRendering = false;
        streamExtent = {};
        lastLandscapePresentMs = -1;
        lastEditAccepted = {};
        pinnedView = false;
        previewPick = nullptr;
        previewPlay = nullptr;
        previewStop = nullptr;
        projectPlayRequired = false;
        previewContext = nullptr;
        previewView = {};
        previewHit = {};
        previewStats = {};
        groundHeight = nullptr;
        matrix = false;
        scroll = assetScroll = 0;
        m_search = Panel::Count;
        inspectorOffset = 0;
        post = {};
        lighting = {};
        tintOwner = 0;
        asset = 0;
        m_chooseAsset = false;
        studio = {};
        selection.Clear();
        if (Document().Selected()) selection.PushBack(Document().Selected());
        camera = {.orthographic = sources[index].pipeline == Pipeline::TwoD, .yaw = .18, .pitch = .38};
        if constexpr (HasLandscapeWorkspace)
            if (land.plan.open) PlanCommand(WorldTools::Button::Road);
        camera.Frame(m_sceneViewport, Snapshot(), m_scene->pack);
        if (m_recovery) EnableRecovery();
        Reflow();
    }

    auto Controller::Hit(Vector2D point) const -> Control
    {
        for (auto i = controls.Size(); i > 0; --i)
            if (controls[i - 1].box.Contains(point)) return controls[i - 1];
        return {};
    }

    auto Controller::Apply(Session::Result result) -> bool
    {
        if (!result)
        {
            m_commandFailed = true;
            message = result.error().CStr();
            return false;
        }
        lastEditAccepted = std::chrono::steady_clock::now();
        if (m_scene->structure != Document().StructureRevision())
        {
            const auto prior = std::move(m_scene->edit.objects);
            m_scene->Rebuild();
            selection.Clear();
            if (Document().Selected()) selection.PushBack(Document().Selected());
            if (!std::ranges::equal(prior, m_scene->edit.objects, {}, &World::Instance::mesh, &World::Instance::mesh))
                ++m_generation;
        }
        m_scene->Refresh();
        message.clear();
        if (m_recovery && !m_recoveryBlocked && !Document().Editing())
            if (auto result = m_scene->session.Checkpoint(); !result)
                message = std::string("Recovery not updated. ") + result.error().CStr();
        return true;
    }

    void Controller::Focus()
    {
        const auto* item = Document().Find(Document().Selected());
        camera.Frame(m_sceneViewport, Snapshot(), m_scene->pack, item && item->mesh.value ? item->id : 0);
    }

    void Controller::ProjectLink(Action action)
    {
        auto& doc = m_scene->session;
        if (action == Action::CopySource)
        {
            if (!doc.Selected() || m_scene->prefabRoot) { message = "Select the original prefab source"; return; }
            if (doc.Dirty()) { message = "Save this scene before copying a source"; return; }
            m_sourceProject = sources[active].name;
            m_sourceObject = doc.Selected();
            message = "Source copied. Switch project and use Edit > Paste link";
            return;
        }
        const bool insert = action == Action::PasteLink;
        const auto& name = insert ? m_sourceProject : m_scene->prefabProject;
        const auto root = insert ? m_sourceObject : m_scene->prefabSource;
        if (name.empty() || !root) { message = "Choose a prefab source in another project"; return; }
        // Project names in scene annotations are opaque lookup keys. Only
        // trusted workspace entries can supply a file to open.
        const auto it = std::ranges::find(sources, name, &Source::name);
        if (it == sources.end() || std::ranges::count(sources, name, &Source::name) != 1)
        {
            message = "Missing or ambiguous source project: " + name;
            return;
        }
        const auto index = UIntSize(it - sources.begin());
        if (index == active) { message = "Within this project, use Linked copy"; return; }
        try
        {
            if (action == Action::SourceObject)
            {
                Open(index);
                if (Document().Find(root)) { Select(root, false); message.clear(); }
                else message = "The original object is missing";
                return;
            }
            Containers::Vector<Byte> storage;
            const auto pack = Load(storage, it->files.pack);
            Session source;
            if (auto result = source.Open(Path(it->files.scene), pack); !result)
            {
                message = result.error().CStr();
                return;
            }
            if (insert)
            {
                if (Apply(doc.InstantiateExternal(source, root, name, m_scene->pack))) message = "Linked to " + name;
            }
            else Apply(doc.RefreshExternal(source, name, m_scene->pack, action == Action::RevertLink));
        }
        catch (const std::exception& e) { message = e.what(); }
    }

    void Controller::Invoke(Action action, UInt64 id)
    {
        commands.Invoke(*this, action, id);
    }

    void Controller::Execute(Action action, UInt64 id)
    {
        if (land.plan.draft && (action == Action::Close || action == Action::Save || action == Action::Project ||
            action == Action::Reload || action == Action::Play || action == Action::Undo || action == Action::Redo))
        {
            message = "Landscape proposal    /    Enter to keep    Esc to cancel";
            m_commandFailed = true;
            return;
        }
        if (action == Action::Palette) { palette.Open(*this); return; }
        if (Recovering()) { RecoveryChoice(action); return; }
        auto& doc = m_scene->session;
        if (Prompt())
        {
            if (action == Action::Cancel) { m_pending = {}; Reflow(); return; }
            if (action != Action::Discard && action != Action::SaveFirst) return;
            if (action == Action::SaveFirst)
            {
                if (extensions.Dirty())
                {
                    try { extensions.Save(); }
                    catch (const std::exception& e) { m_commandFailed = true; message = e.what(); return; }
                }
                if (m_scene->recipes.Dirty())
                {
                    try { m_scene->recipes.Save(); }
                    catch (const std::exception& e) { m_commandFailed = true; message = e.what(); return; }
                }
                if (doc.Dirty() && !Apply(doc.Save())) return;
            }
            else if (extensions.Dirty())
            {
                try { extensions.Discard(); }
                catch (const std::exception& e) { m_commandFailed = true; message = e.what(); return; }
            }
            action = m_pending;
            id = m_target;
            m_pending = {};
        }
        else
        {
            if (action == Action::Close && Playing()) Invoke(Action::Play);
            if (action == Action::Close && doc.Editing() && !Finish()) return;
            if (action == Action::Project && id == active) return;
            const bool leave = action == Action::SourceObject && !m_scene->prefabProject.empty() && !Playing();
            if ((action == Action::Close || action == Action::Project || action == Action::Reload || leave) && Unsaved())
            {
                m_pending = action;
                m_target = id;
                message.clear();
                Reflow();
                return;
            }
        }

        if (action == Action::Play || action == Action::Undo || action == Action::Redo || action == Action::Frame)
            land.running = false;
        if ((action >= Action::Tab && action <= Action::ResetLayout) || action == Action::DockBack ||
            action == Action::EditMenu)
        {
            EditCommand(action, id);
        }
        else if (action == Action::ReloadShaders)
        {
            if (shaderReloadAvailable) reloadShaders = true;
            else message = "Launch with --shader-path to enable live 3D lighting";
        }
        else if (action == Action::Preview)
        {
            if (!previewAvailable || camera.orthographic || Playing()) return;
            previewLit = !previewLit;
            capture = {};
            detailsOffset = 0;
            previewView = {};
            previewHit = {};
            previewPick = nullptr;
            previewPlay = nullptr;
            previewStop = nullptr;
            previewContext = nullptr;
            overlay = {};
            frozen = false;
            metrics = {};
        }
        else if (action == Action::Overlay)
        {
            capture = {};
            detailsOffset = 0;
            if (previewLit && id <= UInt64(supportsSunViews ? PreviewView::SunCascades : PreviewView::Levels))
                previewView = PreviewView(id);
            else if (!previewLit && id <= UInt64(Overlay::Bounds)) overlay = Overlay(id);
            frozen = false;
            metrics = {};
        }
        else if (action == Action::CaptureGraph && !previewLit)
        {
            desktop.Show(Panel::Details);
            if (capture.passes.Size() || capture.requested) capture = {};
            else if (!Snapshot().objects.Size()) message = "Add a mesh to inspect a frame";
            else capture.requested = true;
            detailsOffset = 0;
        }
        else if (action == Action::PassStep && capture.passes.Size())
        {
            if (id && capture.selected + 1 < capture.passes.Size()) ++capture.selected;
            else if (!id && capture.selected) --capture.selected;
            detailsOffset = 0;
        }
        else if (action == Action::Freeze && InspectMesh())
        {
            frozen = !frozen;
            frozenCamera = camera;
            frozenViewport = m_sceneViewport;
        }
        else if (action == Action::ReloadAssets || action == Action::Reimport)
        {
            try
            {
                const bool reimport = action == Action::Reimport;
                const auto reused = m_scene->ReloadAssets(sources[active], reimport);
                if (asset && !m_scene->pack.Mesh({asset})) asset = 0;
                if (studio.mesh && !m_scene->pack.Mesh({studio.mesh})) studio = {};
                else studio.Refresh(*this);
                ++m_generation;
                message = reimport ? std::format("In memory only   /   {} updated, {} reused     Ctrl R restores the disk pack",
                                                m_scene->pack.Count() - reused, reused) :
                                     "Reloaded " + sources[active].files.pack.filename().string();
            }
            catch (const std::exception& e) { m_commandFailed = true; message = std::string("Kept current assets. ") + e.what(); }
        }
        else if (action == Action::ProjectJob)
            jobs.Invoke(id, sources[active].files, Unsaved(), message);
        else if (action == Action::Play)
        {
            if (m_play)
            {
                if (previewPlay && previewStop) previewStop(previewContext);
                m_play.reset();
                m_frame = {};
                camera = m_editCamera;
                grid = m_editGrid;
                selection = std::move(m_editSelection);
                Apply(doc.Select(selection.Size() ? selection[selection.Size() - 1] : 0));
            }
            else
            {
                if (doc.Editing()) return;
                m_editCamera = camera;
                m_editGrid = grid;
                m_editSelection = selection;
                m_playTarget = doc.Selected();
                if (!m_playTarget && m_scene->edit.objects.Size()) m_playTarget = m_scene->edit.objects[0].id;
                m_play = std::make_unique<World::World>(doc.Document());
                m_frame = m_play->Extract();
            }
            message.clear();
            paused = m_step = false;
            if (m_play && previewPlay) ProjectFrame({},true);
        }
        else if (action == Action::Grid) grid = !grid;
        else if (action == Action::Frame) Focus();
        else if (Playing())
        {
            if (action == Action::Pause) paused = !paused;
            if (action == Action::Step) paused = m_step = true;
            if (action == Action::Select && doc.Find(id))
            {
                if (m_playTarget) (void)m_play->SetVelocity(m_playTarget, {});
                m_playTarget = id;
                Select(id, false);
            }
            if (action == Action::Fold) EditCommand(action, id);
            if (action == Action::KeepPose && paused && doc.Selected())
            {
                const auto local = PlayPose(doc.Selected());
                if (!local || !Apply(doc.SetLocal(*local))) return;
                m_editSelection = selection;
                Invoke(Action::Play);
            }
        }
        else
        {
            switch (action)
            {
            case Action::Close:
                if (m_recovery && !m_recoveryBlocked && doc.Dirty()) (void)doc.DiscardRecovery();
                quit = true;
                break;
            case Action::Reload:
            case Action::Project:
                try { Open(action == Action::Project ? id : active); }
                catch (const std::exception& e) { m_commandFailed = true; message = e.what(); }
                break;
            case Action::Save: Apply(doc.Save()); break;
            case Action::Undo: if (doc.CanUndo()) Apply(doc.Undo()); break;
            case Action::Redo: if (doc.CanRedo()) Apply(doc.Redo()); break;
            case Action::Select: Select(id, false); break;
            case Action::Matrix: matrix = !matrix; break;
            case Action::Tint:
                tintOwner = tintOwner ? 0 : doc.Selected();
                if (tintOwner)
                {
                    tintPicker = {};
                    Reflow();
                    inspectorOffset = std::max(inspectorOffset, inspectorLimit - (m_scene->prefabRoot ? 81.f : 0.f));
                }
                break;
            case Action::Reset: Apply(doc.SetLocal({})); break;
            case Action::Field: StartDrag(Axis::None, int(id)); break;
            case Action::WorldTool:
                if constexpr (HasLandscapeWorkspace)
                    if (landscapeTools) PlanCommand(WorldTools::Button(id));
                break;
            case Action::TerrainMode: case Action::MapOrigin: case Action::MapCamera: case Action::Strength:
            case Action::Brush: case Action::Radius: case Action::Wind:
                if constexpr (HasLandscapeWorkspace)
                    if (landscapeTools) LandscapeCommand(action, id);
                break;
            case Action::Angle: case Action::AddKey: case Action::RemoveKey: case Action::Route:
                CameraCommand(action, id);
                break;
            default: EditCommand(action, id); break;
            }
        }
        Reflow();
    }

    void Controller::Abort()
    {
        if (Document().Editing()) Apply(m_scene->session.Cancel());
        if (m_tintDrag.action != Action::None) tintPicker = m_beforeTint;
        m_tintDrag = {};
        m_axis = Axis::None;
        m_field = -1;
        m_typed.clear();
        m_held = m_scrub = false;
        Reflow();
    }

    void Controller::StartDrag(Axis axis, int field)
    {
        auto& doc = m_scene->session;
        if (!doc.Selected() || !Apply(doc.BeginEdit())) return;
        m_axis = axis;
        m_field = field;
        m_pivot = Pivot();
        m_from = mouse;
        m_rotation = 0;
        m_last = mouse;
        m_local = doc.Find(doc.Selected())->local;
        m_tint = doc.Find(doc.Selected())->tint;
        m_fields = Properties();
        m_scrub = false;
        m_held = true;
        m_typed.clear();
    }

    void Controller::Drag()
    {
        auto& doc = m_scene->session;
        if (m_tintDrag.action != Action::None)
        {
            const auto& box = m_tintDrag.box;
            const auto u = float(std::clamp((mouse.X() - box.x) / box.width, 0., 1.));
            const auto v = float(std::clamp((mouse.Y() - box.y) / box.height, 0., 1.));
            auto tint = m_tint;
            if (m_tintDrag.action == Action::Opacity)
                tint.channels[3] = u;
            else
            {
                if (m_tintDrag.action == Action::Hue) tintPicker.hue = v;
                else
                {
                    tintPicker.saturation = u;
                    tintPicker.value = 1 - v;
                }
                tint = tintPicker.Sample(m_tint.channels[3]);
            }
            Apply(doc.PreviewTint(tint));
        }
        else if (m_axis != Axis::None)
        {
            Math::AffineMatrix3D change;
            const auto index = UIntSize(m_axis) - 1;
            const auto quantize = [&](double value, double unit) { return snap ? std::round(value / unit) * unit : value; };
            if (tool == Tool::Move)
            {
                auto delta = camera.Drag(viewport, m_pivot, m_axis, m_from, mouse);
                if (!delta) { message = "This axis is aligned with the view"; return; }
                (*delta)[index] = quantize((*delta)[index], .25);
                change.SetTranslation(*delta);
            }
            else
            {
                if (tool == Tool::Rotate)
                {
                    Vector3D unit{};
                    unit[index] = 1.;
                    const auto center = camera.Project(viewport, m_pivot);
                    if (!center) return;
                    const auto a = m_last - *center, b = mouse - *center;
                    if (Math::Length(b) < 4.) return;
                    const auto sense = camera.Origin()[index] < m_pivot[index] ? -1. : 1.;
                    m_rotation += sense * std::atan2(a.Y() * b.X() - a.X() * b.Y(), Math::Dot(a, b));
                    m_last = mouse;
                    const auto angle = quantize(m_rotation, std::numbers::pi / 12.);
                    const auto q = Math::QuaternionFromAxisAngle(unit, angle);
                    change = Math::ToAffineMatrix3(Math::Transform3D{Vector3D{}, q, Vector3D{1,1,1}});
                }
                else
                {
                    const auto axis = camera.Handles(viewport, m_pivot)[index];
                    if (axis.axis == Axis::None) return;
                    const auto distance = Math::Dot(mouse - m_from, Math::Normalize(axis.end - axis.start));
                    change(index, index) = std::max(.01, 1 + quantize(distance * .01, .1));
                }
                change.SetTranslation(m_pivot - Math::TransformPoint(change, m_pivot));
            }
            Apply(doc.PreviewGroup({selection.data(), selection.Size()}, change));
        }
        else
        {
            const double dx = mouse.X() - m_from.X();
            if (std::abs(dx) < 3 && !m_scrub) return;
            m_scrub = true;
            if (m_field >= 12)
            {
                auto tint = m_tint;
                auto& channel = tint.channels[m_field - 12];
                channel = float(std::clamp(channel + dx * .01, 0., 1.));
                Apply(doc.PreviewTint(tint));
                return;
            }
            const auto speed = TransformProperties(m_fields.matrix)[m_field].step;
            auto next = Replace(m_local, m_fields, m_field, m_fields.values[m_field] + dx * speed);
            if (next) Apply(doc.Preview(*next));
            else message = next.error().CStr();
        }
    }

    auto Controller::Finish() -> bool
    {
        auto& doc = m_scene->session;
        if (!m_typed.empty())
        {
            double number{};
            const auto end = m_typed.data() + m_typed.size();
            const auto r = std::from_chars(m_typed.data(), end, number);
            if (r.ec != std::errc{} || r.ptr != end || !std::isfinite(number))
            {
                message = "Enter a finite number or press Escape";
                return false;
            }
            if (m_field >= 12)
            {
                if (number < 0 || number > 1) { message = "Enter a value between 0 and 1"; return false; }
                auto tint = m_tint;
                tint.channels[m_field - 12] = float(number);
                if (!Apply(doc.PreviewTint(tint))) return false;
            }
            else
            {
                auto next = Replace(m_local, m_fields, m_field, number);
                if (!next) { message = next.error().CStr(); return false; }
                if (!Apply(doc.Preview(*next))) return false;
            }
        }
        const auto* object = doc.Find(doc.Selected());
        const bool changed = m_field >= 0 && m_field < 12 && object && object->local != m_local;
        auto committed = doc.Commit();
        if (changed && committed) m_lastCommit = std::chrono::steady_clock::now();
        if (!Apply(std::move(committed))) return false;
        m_tintDrag = {};
        m_axis = Axis::None;
        m_field = -1;
        m_held = m_scrub = false;
        m_typed.clear();
        Reflow();
        return true;
    }

    void Controller::Keyboard(const Platform::InputFrame& input)
    {
        if (input.PressesOverflowed()) { Abort(); message = "Too many keys, edit canceled"; return; }
        for (auto key : input.Presses())
        {
            if (key == Key::Enter || key == Key::Tab)
            {
                const auto next = m_field + 1;
                if (Finish() && key == Key::Tab)
                {
                    StartDrag(Axis::None, next > 12 ? 12 + next % 4 : next % (Properties().matrix ? 12 : 9));
                    m_held = false;
                }
                return;
            }
            if (key == Key::Backspace && !m_typed.empty()) m_typed.pop_back();
            if (key == Key::Delete) m_typed.clear();
            if (m_typed.size() >= 28) continue;
            if (key >= Key::Digit0 && key <= Key::Digit9) m_typed += char('0' + int(key) - int(Key::Digit0));
            if (key == Key::Period || key == Key::Comma) m_typed += '.';
            if (key == Key::Minus) m_typed += '-';
            if (key == Key::E) m_typed += 'e';
        }
    }

    void Controller::ProjectFrame(const Platform::InputFrame& input, bool begin, float elapsed)
    {
        PreviewStep call{m_frame, Scene().pack, sources[active].files.scene, input, begin};
        call.document = &Document().Document();
        call.elapsed = elapsed;
        call.paused = paused;
        call.assets = &Scene().recipes;
        call.collision = [](const void* assets, std::uint64_t mesh) noexcept {
            return static_cast<const AssetRecipes*>(assets)->Collision(mesh);
        };
        if (const auto* error=previewPlay(previewContext,call))
        {
            std::string why=error;
            Execute(Action::Play,0);
            m_commandFailed=true;
            message="Stopped project play. "+why;
            return;
        }
        camera.yaw=std::atan2(-call.forward[0],-call.forward[2]);
        camera.pitch=-std::asin(std::clamp(call.forward[1],-1.f,1.f));
        if (call.fov > 0 && call.fov < 3.14f) camera.fov = call.fov;
        camera.distance=6;
        camera.focus={};
        camera.focus=Vector3D{call.eye[0],call.eye[1],call.eye[2]}-camera.Origin();
        if (call.status) message=call.status;
    }

    void Controller::PlayFrame(const Platform::InputFrame& input, F64 dt)
    {
        const auto direction = [&](Key plus, Key minus) {
            return input.focused ? double(input.Down(plus)) - double(input.Down(minus)) : 0.;
        };
        const auto velocity = Vector3D{direction(Key::Right, Key::Left), direction(Key::Up, Key::Down),
                                       direction(Key::S, Key::W)};
        if (!previewPlay && m_playTarget && !m_play->SetVelocity(m_playTarget, velocity))
            throw std::runtime_error("Play object disappeared");
        m_play->SetPaused(paused);
        const auto previous = m_play->Tick();
        const bool simulateInput = !paused || m_step;
        if (m_step) m_play->Step();
        else m_play->Advance(std::min(dt, .1));
        m_step = false;
        m_frame = m_play->Extract();
        if (previewPlay)
            ProjectFrame(simulateInput && input.focused ? input : Platform::InputFrame{}, false,
                         float((m_play->Tick() - previous) * World::World::FixedSeconds));
    }

    void Controller::Update(const Platform::InputFrame& input, F64 dt)
    {
        jobs.Poll(message);
        const auto pressed = [&](Key k) { return input.Pressed(k); };
        const auto down = [&](Key k) { return input.Down(k); };
        commands.Expire(*this);
        const bool changedWindow = inputHost != host;
        if (changedWindow && Document().Editing() && !commands.Previewing() && commands.LocalCancel().empty()) Abort();
        mouse = Vector2D{input.mouseX / scale, input.mouseY / scale};
        Hover(input, dt);
        inputHost = host;
        flying = false;
        speedHint = std::max(0., speedHint - dt);
        if (changedWindow || !input.focused || input.quit || input.captureLost)
        {
            ui.Cancel(*this);
            m_pointer = Pointer::Idle;
            speedHint = 0;
            context = {};
            m_click = {};
        }
        if (input.wheel || (!input.Presses().empty() && !pressed(Key::MouseLeft))) m_click = {};
        if (commands.paired && down(Key::Control) && down(Key::Shift) && pressed(Key::F12))
        {
            commands.Run(*this, "editor.disconnect");
            return;
        }
        if (input.quit && !commands.ModalPreview(*this)) commands.Disconnect(*this,{});
        if (commands.ModalPreview(*this))
        {
            if (input.quit || pressed(Key::Escape)) commands.Disconnect(*this, {});
            else if (input.focused && pressed(Key::Enter)) commands.AcceptPreview(*this);
            if (!input.quit) return;
        }
        if (!commands.LocalCancel().empty())
        {
            // Local previews belong to the active extension. Never send their
            // draft through the scene inspector's numeric keyboard editor.
            if (input.quit || pressed(Key::Escape) || pressed(Key::Enter))
            {
                ui.Cancel(*this);
                const std::string action(input.quit || pressed(Key::Escape) ? commands.LocalCancel() : commands.LocalCommit());
                if (!commands.RunNative(*this,action) || !input.quit) return;
            }
            else
            {
                ui.Input(*this,input);
                return;
            }
        }
        if (ContextInput(input)) return;
        if (!PointerCaptured() && palette.Update(*this, input)) return;
        if ((m_naming || m_search != Panel::Count) && NameInput(input)) return;
        if (land.plan.draft && !Dragging() && !Prompt() && (pressed(Key::Enter) || pressed(Key::Escape)))
        {
            Invoke(Action::WorldTool, UInt64(pressed(Key::Enter) ? WorldTools::Button::Apply : WorldTools::Button::Cancel));
            return;
        }
        if (input.quit && Recovering()) Invoke(Action::Cancel);
        if (input.quit && !Prompt())
        {
            if constexpr (HasLandscapeWorkspace)
                if (m_drag.action == Action::Surface || m_drag.action == Action::Timeline) PaintLandscape(false, true);
            if (m_drag.action == Action::TileBrush) PaintTiles(false, true);
            if (m_drag.action == Action::PostControl) PostSlide(false, true);
            if (m_drag.action == Action::LightControl) LightSlide(false, true);
            if (host) { desktop.ReturnWindow(host); UseWindow(0); }
            else Invoke(Action::Close);
            return;
        }
        if ((!input.focused || input.captureLost) && Document().Editing()) { Abort(); return; }
        if (Prompt())
        {
            if (pressed(Key::Escape)) Invoke(Action::Cancel);
            else if (pressed(Key::MouseLeft)) Invoke(Hit(mouse).action);
            return;
        }
        if (Document().Editing())
        {
            if (pressed(Key::Escape)) { Abort(); return; }
            if (m_held)
            {
                Drag();
                if (!down(Key::MouseLeft))
                {
                    m_held = false;
                    if (m_axis != Axis::None || m_scrub) Finish();
                }
                return;
            }
            const bool shortcut = down(Key::Control) && (pressed(Key::S) || pressed(Key::Z) || pressed(Key::Y));
            if (!pressed(Key::MouseLeft) && !pressed(Key::F5) && !shortcut)
            {
                Keyboard(input);
                return;
            }
            if (!Finish()) return;
        }
        if (ui.Input(*this,input)) return;
        if (Navigate(input, dt)) return;
        if (pressed(Key::F8)) { Invoke(Action::Preview); return; }
        if (down(Key::Control) && down(Key::Shift) && pressed(Key::F5)) { Invoke(Action::ReloadShaders); return; }
        if (Interact(input)) return;
        if (land.running)
        {
            const auto& keys = Document().Document().landscape.camera;
            if (!keys.Size() || pressed(Key::Escape) || down(Key::MouseRight) || down(Key::MouseMiddle) || input.wheel)
                land.running = false;
            else
            {
                const auto end = keys[keys.Size() - 1].tick;
                Seek(std::min<double>(end, land.tick + 60 * dt));
                if (land.tick >= end) land.running = false;
            }
        }
        if (pressed(Key::F5) || (Playing() && pressed(Key::Escape))) Invoke(Action::Play);
        else if (Playing() && (pressed(Key::F7) || (!previewPlay && pressed(Key::Space)))) Invoke(Action::Pause);
        else if (Playing() && pressed(Key::F6)) Invoke(Action::Step);
        else if (down(Key::Control))
        {
            const auto editingAsset = studio.page != AssetPage::Object && Showing(Panel::Inspector);
            if (pressed(Key::S)) Invoke(editingAsset ? Action::SaveAssets : Action::Save);
            if (pressed(Key::Y) || (down(Key::Shift) && pressed(Key::Z))) Invoke(editingAsset ? Action::RedoAsset : Action::Redo);
            else if (pressed(Key::Z)) Invoke(editingAsset ? Action::UndoAsset : Action::Undo);
        }
        else if (pressed(Key::F) && !(Playing() && previewPlay)) Invoke(Action::Frame);
        else if (pressed(Key::G) && !(Playing() && previewPlay)) Invoke(Action::Grid);
        else if (pressed(Key::Escape)) Invoke(Action::Select);
        if (Playing()) PlayFrame(input, dt);
        if (pressed(Key::MouseLeft))
        {
            auto control = Hit(mouse);
            if (control.action != Action::None)
            {
                if (control.enabled) Invoke(control.action, control.id);
                if (m_held && !down(Key::MouseLeft)) m_held = false;
                return;
            }
            if (viewport.Contains(mouse) && Playing())
            {
                if (const auto hit = Pick(mouse)) Invoke(Action::Select, hit);
                return;
            }
            if (viewport.Contains(mouse) && !Playing() && InspectMesh())
            {
                World::Snapshot subset;
                const auto mesh = InspectMesh();
                for (const auto& item : Snapshot().objects)
                    if (item.mesh.value == mesh) subset.objects.PushBack(item);
                if (auto hit = camera.Pick(viewport, mouse, subset, m_scene->pack)) Select(hit, false);
                return;
            }
            if (viewport.Contains(mouse) && !Playing())
            {
                const auto axis = !Document().Selected() ? Axis::None : tool == Tool::Rotate ?
                    camera.HitRing(viewport, Pivot(), mouse) : camera.HitAxis(viewport, Pivot(), mouse);
                if (axis != Axis::None && down(Key::MouseLeft)) StartDrag(axis, -1);
                else Select(Pick(mouse), down(Key::Control));
            }
        }
        if (viewport.Contains(mouse) && !(Playing() && previewPlay))
        {
            if (input.wheel) camera.ZoomAt(viewport, mouse, input.wheel);
            const auto delta = Vector2D{input.deltaX / scale, input.deltaY / scale};
            if (down(Key::MouseMiddle) || (Playing() && camera.orthographic && down(Key::MouseRight))) camera.Pan(viewport, delta);
            else if (Playing() && down(Key::MouseRight)) camera.Orbit(delta);
        }
    }
}
