#include <NGIN/Editor/Session.hpp>

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/FileView.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>

#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace
{
    using namespace NGIN;
    constexpr std::string_view Source = R"({
        "version":1,"name":"Grove","extras":{"grid":true},"objects":[
            {"id":18446744073709551615,"parent":3,"mesh":102,"name":"Fir",
             "local":[1,0,0,3, 0,1,0,0, 0,0,1,0],"tag":[1,2]},
            {"id":3,"parent":1,"local":[1,0,0,2, 0,1,0,0, 0,0,1,0]},
            {"id":1,"local":[2,0,0,5, 0,1,0,0, 0,0,1,0]},
            {"id":4,"parent":1}
        ]
    })";

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Require(const Editor::Session::Result& result)
    {
        if (!result) throw std::runtime_error(result.error().CStr());
    }

    struct Scratch
    {
        IO::LocalFileSystem files;
        IO::Path directory;

        Scratch()
        {
            auto path = files.CreateTempDirectory({}, "ngin-editor-");
            Check(path.has_value(), "Create test folder");
            directory = *path;
        }

        ~Scratch() { (void)files.RemoveDirectory(directory, {.recursive = true}); }

        auto Write(std::string_view name, std::string_view text) -> IO::Path
        {
            auto path = directory.Join(name);
            Check(IO::WriteAllText(files, path, text).has_value(), "Write fixture");
            return path;
        }

        auto Read(const IO::Path& path) -> std::string
        {
            const auto text = IO::ReadAllText(files, path);
            Check(text.has_value(), "Read saved file");
            return std::string(text->View());
        }
    };

    void Recovery(Scratch& scratch, const Assets::PackView& pack)
    {
        using State = Editor::Session::Recovery;
        const auto source = scratch.Write("recovery.json", Source);
        const auto copy = scratch.directory.Join("recovered.scene.json");
        Editor::Session session;
        Require(session.Open(source, pack));
        Check(session.ProbeRecovery(pack).value() == State::None, "Unexpected initial recovery file");
        Require(session.Select(3));
        Require(session.BeginEdit());
        Check(!session.Checkpoint(), "Uncommitted edits checkpointed");
        Require(session.Cancel());
        Require(session.Rename("First edit"));
        Require(session.Checkpoint());
        const auto file = session.RecoveryPath();
        const auto first = scratch.Read(file);
        Require(session.Rename("Last edit"));
        Require(session.Checkpoint());
        Check(scratch.Read(file) != first && scratch.Read(source) == Source, "Checkpoint modified source or missed edit");
        Editor::Session restart;
        Require(restart.Open(source, pack));
        Check(restart.ProbeRecovery(pack).value() == State::Available && restart.Find(3)->Name().empty() &&
              !restart.Dirty(), "Recovery auto-loaded edits");
        Check(!restart.RecoverAs(source, pack) && !restart.Checkpoint(), "Recovery replaced the original");
        const auto changed = R"({"version":1,"objects":[{"id":42}]})";
        scratch.Write("recovery.json", changed);
        Require(restart.Open(source, pack));
        Check(restart.ProbeRecovery(pack).value() == State::Conflict, "Changed original was undetected");
        auto collision = scratch.Write("collision.scene.json", Source);
        Check(!restart.RecoverAs(collision, pack) && scratch.Read(collision) == Source, "Overwrote recovery destination");
        Require(restart.RecoverAs(copy, pack));
        Require(restart.DiscardRecovery());
        Require(restart.Open(copy, pack));
        Check(restart.Find(3)->Name() == "Last edit" && scratch.Read(source) == changed, "Recovered copy contents");
        Require(restart.Select(3));
        Require(restart.Rename("New name"));
        Require(restart.Checkpoint());
        Require(restart.Undo());
        Require(restart.Checkpoint());
        Check(!scratch.files.GetInfo(restart.RecoveryPath())->exists, "Undo to clean kept a stale checkpoint");
        Require(restart.Redo());
        Require(restart.Checkpoint());
        Require(restart.Save());
        Require(restart.Open(copy, pack));
        Check(restart.ProbeRecovery(pack).value() == State::None, "Already saved edit prompted again");
        Require(restart.DiscardRecovery());
        scratch.Write(file.Filename(), "corrupt");
        Require(restart.Open(source, pack));
        Check(!restart.ProbeRecovery(pack), "Malformed draft accepted");
        Require(restart.Select(42));
        Require(restart.Rename("New work"));
        Check(!restart.Checkpoint() && scratch.Read(file) == "corrupt", "Unknown file overwritten");
        Check(!session.DiscardRecovery() && scratch.Read(file) == "corrupt", "Foreign draft removed");
    }

    void Tiles(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("tiles.json", R"({"version":1,"objects":[{"id":7,"mesh":102}]})");
        Require(session.Open(path, pack));
        using Cell = Editor::Session::Tile;
        const std::array cells{Cell{-1,2}, Cell{0,0}, Cell{-1,2}, Cell{3,-4}};
        Check(!session.PaintTiles(pack, {999}, cells) && !session.Dirty(), "Invalid tile mesh");
        Require(session.PaintTiles(pack, {102}, cells));
        Require(session.PaintTiles(pack, {102}, cells));
        const auto& objects = session.Document().objects;
        Check(objects.Size() == 3 && objects[1].local(0,3) == -1 && objects[2].local(1,3) == -4, "Tile deduplication");
        Require(session.Undo());
        Check(objects.Size() == 1 && !session.Dirty(), "Tile stroke did not undo as one edit");
        Require(session.Redo());
        Require(session.Save());
        Require(session.Open(path, pack));
        Require(session.Select(objects[1].id));
        Require(session.PaintTiles(pack, {}, cells, true));
        Check(objects.Size() == 1 && objects[0].id == 7 && !session.Selected(), "Tile eraser touched a regular object");
        Require(session.Undo());
        Check(objects.Size() == 3 && session.Selected() == objects[1].id && !session.Dirty(), "Restore erased tiles");
    }

    void Landscape(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("terrain.json", Source);
        Require(session.Open(path, pack));
        Require(session.Select(3));
        const auto world = *session.WorldTransform(UINT64_MAX);
        Scene::Landscape land;
        for (int i = -10; i <= 10; ++i)
            land.strokes.PushBack({i * 3.f, 1, 2, .5f, 1.8f, i == 0});
        land.wind = .25f;
        land.strokes[0].biome = Scene::Biome::Birch;
        land.camera.PushBack({0, 0, 2, 0, 3.f});
        land.camera.PushBack({120, 10, 4, 8, -3.f});
        Require(session.SetLandscape(land));
        land.trees.PushBack({1, 2, 5, Scene::Tree::Maple, 1.2f});
        Require(session.SetLandscape(land));
        Require(session.SetLandscape(land));
        Require(session.Undo());
        Check(session.Document().landscape.trees.Size() == 0 &&
              session.Document().landscape.Sample(-30, 1).biome == Scene::Biome::Birch,
              "Tree edit must undo independently of strokes");
        Require(session.SetLandscape(land));
        Require(session.Undo());
        Require(session.Undo());
        Check(!session.Dirty() && !session.CanUndo() && !session.Document().landscape.strokes.Size(),
              "Cross-cell stroke did not undo as one step");
        Require(session.Redo());
        Require(session.Redo());
        Require(session.Rename("Landmark"));
        Require(session.Save());
        Require(session.Open(path, pack));
        const auto& saved = session.Document().landscape;
        Check(saved.trees.Size() == 1 && saved.trees[0] == land.trees[0], "Saved manual tree");
        Check(saved.wind == .25f && saved.Sample(0, 1).exclude && saved.Sample(-30, 1).raise == .5f &&
              saved.Sample(30, 1).cover == 1.8f && saved.Sample(50, 1).cover == 1, "Saved scatter");
        Check(*session.WorldTransform(UINT64_MAX) == world && session.Find(3)->Name() == "Landmark", "Manual edit");
        Check(saved.CameraAt(-1).tick == 0 && saved.CameraAt(60).x == 5 && saved.CameraAt(60).yaw > 3.1f &&
              saved.CameraAt(121).tick == 120, "Camera interpolation");
        auto proposal = saved;
        proposal.world.id = 42;
        proposal.world.protections.PushBack({1,2,5,1.5f});
        Require(session.PreviewLandscape(proposal));
        Check(session.Landscaping() && session.Dirty() && !session.Preview({}) && !session.Save() &&
              !session.SetLandscape(land) && !session.CanUndo(), "Landscape draft lacked isolation");
        Require(session.Cancel());
        Check(!session.Dirty() && !saved.world.id, "Cancelled landscape not restored");
        Require(session.SetLandscape(proposal));
        Require(session.SetLandscape(proposal));
        Require(session.Undo());
        Check(!session.Dirty() && !saved.world.id && session.CanRedo(), "No-op landscape recorded a second entry");
        Require(session.PreviewLandscape(land));
        Require(session.Commit());
        Check(!session.Dirty() && session.CanRedo(), "No-op preview discarded redo");
        land.camera[1].tick = 0;
        Check(!session.SetLandscape(land) && !session.Dirty(), "Ambiguous camera keys");
        land.camera.Clear();
        land.strokes[0].radius = 0;
        Check(!session.SetLandscape(land) && !session.Dirty(), "Invalid radius");
        Check(!Scene::Parse(R"({"version":1,"objects":[],"landscape":{"wind":3}})") &&
              !Scene::Parse(R"({"version":1,"objects":[],"landscape":{"camera":[{}]}})"), "Malformed landscape");
    }

    void OriginConstraint(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto scene = scratch.Write("terrain.json", R"({"version":1,"objects":[{"id":1,"mesh":102},{"id":2}]})");
        Require(session.Open(scene, pack));
        Check(!session.RequireOriginMesh(103), "Missing terrain reference accepted");
        Require(session.RequireOriginMesh(102));
        Require(session.Select(1));
        Math::AffineMatrix3D translation{};
        translation(0, 3) = 2;
        Check(!session.SetLocal(translation) && !session.Delete() && !session.Duplicate() && !session.Reparent(2),
              "Origin constraint bypassed");
        Require(session.Select(2));
        Require(session.BeginEdit());
        const UInt64 both[]{2, 1};
        Check(!session.PreviewGroup(both, translation), "Group moved fixed terrain");
        Require(session.Cancel());
        Check(!session.Dirty() && !session.CanUndo() && *session.WorldTransform(1) == Math::AffineMatrix3D{} &&
              *session.WorldTransform(2) == Math::AffineMatrix3D{}, "Rejected edit leaked");
        Require(session.SetLocal(translation));
        Require(session.Undo());
        Require(session.Open(scene, pack));
        Require(session.Select(1));
        Require(session.SetLocal(translation));
    }

    void Transactions(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        Check(session.Path().IsEmpty() && !session.Save() && !session.BeginEdit(), "Empty session");
        const auto scene = scratch.Write("source.json", Source);
        Require(session.Open(scene, pack));
        Check(!session.Dirty() && !session.Selected() && session.Path().IsAbsolute(), "Initial state");
        Check(!session.Find(0) && !session.WorldTransform(0) && !session.Select(98), "Invalid ID");
        Check(session.Document().Name() == "Grove" && session.Find(UINT64_MAX)->Name() == "Fir", "Names");
        Require(session.Select(1));
        Check(!session.Select(98) && session.Selected() == 1, "Selection lost on error");
        Check(session.WorldTransform(UINT64_MAX)->Translation().X() == 15, "Initial world pose");
        const auto initial = session.Find(1)->local;
        auto moved = initial;
        Require(session.BeginEdit());
        Check(!session.Dirty() && session.Editing() && !session.BeginEdit(), "Nested edit");
        for (int i = 1; i <= 50; ++i)
        {
            moved(0, 3) = 5 + i;
            Require(session.Preview(moved));
            Check(session.WorldTransform(UINT64_MAX)->Translation().X() == 15 + i, "Stale child preview");
        }
        Check(session.Dirty() && !session.Select(0) && !session.CanUndo() && !session.CanRedo() &&
              !session.SetLocal(initial) && !session.Undo() && !session.Redo() && !session.Save() &&
              !session.Open(scene, pack, true), "Edit allowed a conflicting command");
        auto invalid = moved;
        invalid(0, 0) = std::numeric_limits<F64>::max();
        Check(!session.Preview(invalid) && session.Find(1)->local == moved &&
              session.WorldTransform(UINT64_MAX)->Translation().X() == 65 &&
              session.WorldTransform(4)->Translation().X() == 55, "Overflow left stale poses");
        Require(session.Commit());
        Check(!session.Editing() && session.CanUndo() && !session.CanRedo(), "Commit");
        Require(session.Select(UINT64_MAX));
        Require(session.Undo());
        Check(session.Selected() == UINT64_MAX && !session.Dirty() && !session.CanUndo() &&
              session.Find(1)->local == initial, "Drag was not a single undo");
        Require(session.Select(1));
        Require(session.BeginEdit());
        Require(session.Preview(moved));
        Require(session.Cancel());
        Check(!session.Dirty() && session.Find(1)->local == initial && session.CanRedo(), "Cancel discarded redo");
        Require(session.SetLocal(initial));
        Check(session.CanRedo() && !session.Dirty(), "No-op command discarded redo");
        Require(session.Redo());
        Check(session.Find(1)->local == moved && session.Dirty(), "Redo");
        invalid(0, 0) = std::numeric_limits<F64>::quiet_NaN();
        Check(!session.SetLocal(invalid) && !session.Editing() && session.Find(1)->local == moved,
              "Non-finite local accepted");
        Check(!session.Cancel() && !session.Commit() && !session.Preview(initial), "Missing transaction");
        Require(session.Select(0));
        Check(!session.SetLocal(initial) && scratch.Read(scene) == Source, "Edits modified source on disk");
    }

    void Savepoints(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("save.json", Source);
        Require(session.Open(path, pack));
        Require(session.Select(UINT64_MAX));
        auto local = session.Find(UINT64_MAX)->local;
        local(1, 2) = 0.125;
        local(0, 3) = 1e10 + 0.125;
        Require(session.SetLocal(local));
        Require(session.Save());
        const auto saved = scratch.Read(path);
        Check(!session.Dirty() && session.CanUndo() && saved.contains(R"("tag":[1,2])") &&
              saved.contains(R"("extras":{"grid":true})"), "Save lost history or metadata");
        Require(session.Undo());
        Check(session.Dirty(), "Undo past savepoint");
        Require(session.Redo());
        Check(!session.Dirty(), "Redo to savepoint");
        Require(session.Undo());
        Require(session.Select(3));
        Require(session.SetLocal(Math::AffineMatrix3D{}));
        Check(session.Dirty() && !session.CanRedo() && !session.Redo(), "New branch reused old savepoint");
        Check(!session.Open(path, pack) && session.Dirty(), "Reopened over unsaved work");
        const auto copy = scratch.directory.Join("copy.json");
        Require(session.SaveAs(copy));
        Check(!session.Dirty() && session.Path().View() == copy.View() && scratch.Read(path) == saved,
              "Save As overwrote original");
        Require(session.Undo());
        Check(session.Dirty(), "Save As cleared history");
        Require(session.Open(path, pack, true));
        Check(!session.Dirty() && !session.CanUndo() && !session.CanRedo() && session.Selected() == 0 &&
              session.Find(UINT64_MAX)->local == local && session.Find(UINT64_MAX)->mesh.value == 102,
              "Reopen did not restore saved scene");
    }

    void Failures(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("active.json", Source);
        Require(session.Open(path, pack));
        Require(session.Select(1));
        Require(session.SetLocal(Math::AffineMatrix3D{}));
        const auto existing = scratch.Write("another.json", "do not replace");
        Check(!session.Open(existing, pack, true), "Accepted malformed scene");
        const auto missingAsset = scratch.Write("bad.json", R"({"version":1,"objects":[{"id":1,"mesh":101}]})");
        Check(!session.Open(missingAsset, pack, true), "Missing pack asset accepted");
        Check(!session.SaveAs(existing) && scratch.Read(existing) == "do not replace", "Clobbered another file");
        Check(!session.SaveAs(scratch.directory.Join("absent/file.json")) && scratch.Read(path) == Source,
              "Failed save changed source");
        std::string external(Source);
        external.replace(external.find("Grove"), 5, "Glade");
        scratch.Write("active.json", external);
        Check(!session.Save() && !session.SaveAs(path) && scratch.Read(path) == external,
              "Overwrote same-size external edit");
        Check(scratch.files.RemoveFile(path).has_value() && !session.Save(), "Recreated removed file");
        Check(session.Path().View() == path.View() && session.Dirty() && session.Selected() == 1 &&
              session.CanUndo() && session.Find(1)->local == Math::AffineMatrix3D{}, "Failure damaged session");
        Require(session.SaveAs(scratch.directory.Join("recovered.json")));
        Require(session.Undo());
        Require(session.Save());
        Check(!session.Dirty(), "Recovery failed");
    }

    void Structure(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("structure.json", Source);
        Check(!session.Create(), "Created object before open");
        Require(session.Open(path, pack));
        const auto initial = session.StructureRevision();
        Check(!session.Create("Child", 77) && !session.CreateMesh(pack, {202}) &&
              !session.Duplicate() && !session.Delete() && !session.Dirty(), "Invalid structural command");
        Require(session.Select(3));
        Require(session.Create("New", 1));
        const auto added = session.Selected();
        Check(added && added != 1 && session.Find(added)->parent == 1 && session.Find(added)->Name() == "New",
              "Create with maximum ID already present");
        Require(session.Undo());
        Check(!session.Dirty() && !session.Find(added) && session.Selected() == 3, "Undo create");
        Math::AffineMatrix3D local;
        local(1, 3) = 8;
        Require(session.CreateMesh(pack, {102}, "Sapling", 3, local));
        const auto placed = session.Selected();
        Check(placed != added && !session.CanRedo() && session.Find(placed)->local == local &&
              session.Find(placed)->mesh.value == 102 && session.Find(placed)->parent == 3,
              "Placement failed or reused discarded ID");
        Require(session.Rename("Pine \"cone\""));
        Check(!session.Rename("\xff") && session.Find(placed)->Name() == "Pine \"cone\"", "Invalid rename");
        Check(!session.SetMesh({202}, pack) && !session.SetMesh({999}, pack), "Assigned invalid asset");
        Require(session.SetMesh({}, pack));
        Check(!session.Find(placed)->mesh.value, "Remove mesh");
        Require(session.Undo());
        Check(session.Find(placed)->mesh.value == 102, "Undo mesh removal");
        Require(session.Redo());
        Require(session.SetMesh({102}, pack));
        Require(session.Duplicate());
        const auto sibling = session.Selected();
        Check(sibling != placed && session.Find(sibling)->Name() == "Pine \"cone\" Copy" &&
              session.Find(sibling)->parent == 3, "Duplicate leaf");
        Require(session.Delete());
        Check(!session.Find(sibling) && session.Selected() == 3, "Delete selection");
        Require(session.Duplicate());
        const auto copy = session.Selected();
        const auto& objects = session.Document().objects;
        Check(copy != 3 && copy != sibling && objects.Size() == 8 && objects[5].parent == copy &&
              objects[6].id == copy && objects[7].parent == copy && objects[5].Name() == "Fir",
              "Subtree references not remapped");
        const auto serial = Scene::Serialize(session.Document());
        Require(session.Select(3));
        Require(session.Delete());
        Check(!session.Find(UINT64_MAX) && !session.Find(placed) && session.Find(4) &&
              session.Find(copy) && session.Selected() == 1, "Deleted unrelated object or lost parent selection");
        Require(session.Undo());
        Check(session.Selected() == 3 && Scene::Serialize(session.Document())->View() == serial->View(),
              "Undo lost document order or metadata");
        Require(session.Redo());
        Require(session.Undo());
        Check(session.StructureRevision() > initial && !session.Find(added), "Hierarchy revision or object reuse");
        Require(session.Save());
        Require(session.Open(path, pack));
        Check(session.Find(placed)->Name() == "Pine \"cone\"" && session.Find(placed)->mesh.value == 102 &&
              session.Find(copy) && session.Document().Name() == "Grove", "Structural save/reopen");
        Require(session.Select(1));
        Require(session.Delete());
        Check(!session.Selected() && !session.Document().objects.Size(), "Delete all");
        Require(session.Undo());
        Check(session.Selected() == 1 && !session.Dirty() && session.Find(placed), "Undo delete all");
    }

    void ReparentAndGroup(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        Require(session.Open(scratch.Write("group.json", Source), pack));
        Require(session.Select(3));
        Check(!session.Reparent(3) && !session.Reparent(UINT64_MAX) && !session.Reparent(91) &&
              !session.CanUndo(), "Cycle, missing parent or spurious undo");
        const auto world = *session.WorldTransform(UINT64_MAX);
        Require(session.Reparent(0));
        Check(!session.Find(3)->parent && *session.WorldTransform(UINT64_MAX) == world, "Detach lost pose");
        Require(session.Reparent(4));
        Check(session.Find(3)->parent == 4 && *session.WorldTransform(UINT64_MAX) == world, "Reparent lost pose");
        Require(session.Undo());
        Require(session.Undo());
        Require(session.Select(4));
        Math::AffineMatrix3D singular;
        singular(0, 0) = 0;
        Require(session.SetLocal(singular));
        Require(session.Select(3));
        Check(!session.Reparent(4) && session.Find(3)->parent == 1, "Accepted singular parent");
        Require(session.Undo());
        const auto revision = session.StructureRevision();
        const std::array<UInt64, 3> ids{UINT64_MAX, 3, 4};
        const std::array<UInt64, 2> duplicate{3, 3}, invalid{3, 12};
        Math::AffineMatrix3D delta;
        delta(0, 3) = 2;
        Require(session.BeginEdit());
        Check(!session.PreviewGroup(duplicate, delta) && !session.PreviewGroup(invalid, delta) &&
              !session.Create() && !session.Delete() && !session.Reparent(0), "Invalid command during drag");
        Require(session.PreviewGroup(ids, delta));
        delta(0, 3) = 6;
        Require(session.PreviewGroup(ids, delta));
        Check(!session.Preview({}) && !session.PreviewGroup(invalid, delta), "Changed drag membership");
        Check(session.WorldTransform(UINT64_MAX)->Translation().X() == 21 &&
              session.WorldTransform(4)->Translation().X() == 11 &&
              session.Find(UINT64_MAX)->local(0, 3) == 3, "Nested selection moved twice or accumulated delta");
        Require(session.Commit());
        Check(session.StructureRevision() == revision && session.Dirty(), "Transform invalidated hierarchy");
        Require(session.Undo());
        Check(!session.Dirty() && !session.CanUndo() && *session.WorldTransform(UINT64_MAX) == world &&
              session.WorldTransform(4)->Translation().X() == 5, "Group was not one command");
        Require(session.Redo());
        Require(session.BeginEdit());
        Require(session.PreviewGroup(ids, delta));
        Require(session.Cancel());
        Check(session.WorldTransform(4)->Translation().X() == 11, "Cancel group");
    }

    void ExternalAndNested(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session forest, scene;
        const auto source = scratch.Write("source-prefab.json", R"({"version":1,"objects":[
            {"id":1,"name":"Branch","mesh":102},{"id":2,"name":"Grove"}]})");
        const auto target = scratch.Write("target-prefab.json", R"({"version":1,"objects":[]})");
        Require(forest.Open(source, pack));
        Require(scene.Open(target, pack));
        Require(forest.Select(1));
        Require(forest.InstantiatePrefab());
        const auto nested = forest.Selected();
        Require(forest.Reparent(2));
        Require(forest.Select(2));
        Require(forest.InstantiatePrefab());
        const auto outer = forest.Selected(), inner = forest.Document().objects[4].id;
        Check(forest.PrefabSource(inner) == 1 && forest.PrefabRoot(inner) == inner &&
              forest.PrefabSource(outer) == 2 && forest.Find(inner)->parent == outer,
              "Local nested instance lost its source or remapped parent");
        Require(forest.Select(nested));
        Require(forest.Rename("Branch override"));
        Require(forest.Select(outer));
        Require(forest.RefreshPrefab());
        Check(forest.Find(inner)->Name() == "Branch override", "Outer refresh missed nested overrides");
        Require(forest.Select(inner));
        Require(forest.RefreshPrefab(true));
        Check(forest.Find(inner)->Name() == "Branch", "Nested revert followed the outer source");
        Check(!scene.InstantiateExternal(forest, 2, "Trees", pack) && !scene.Dirty(), "Linked an unsaved source");
        Require(forest.Save());
        Require(scene.InstantiateExternal(forest, 2, "Trees", pack));
        const auto root = scene.Selected(), child = scene.Document().objects[1].id;
        Check(scene.PrefabProject(child).View() == "Trees" && scene.PrefabSource(child) == 1 &&
              scene.PrefabSource(root) == 2 && scene.Find(child)->parent == root,
              "External nested prefab did not retain project or independent ID namespace");
        Require(scene.Save());
        Require(scene.Open(target, pack));
        Require(scene.Select(root));
        Check(!scene.RefreshPrefab() && !scene.RefreshExternal(forest, "Other", pack) && !scene.Dirty(),
              "Resolved external link against an unrelated project");
        Require(forest.Select(2));
        Require(forest.Rename("New growth"));
        Require(forest.Save());
        Require(scene.RefreshExternal(forest, "Trees", pack));
        Check(scene.Find(root)->Name() == "New growth", "External refresh did not read the source");
        Require(scene.Undo());
        Check(scene.Find(root)->Name() == "Grove" && !scene.Dirty(), "External refresh undo");
        Require(scene.Select(child));
        Require(scene.RefreshExternal(forest, "Trees", pack, true));
        Check(scene.Find(child)->Name() == "Branch", "External nested revert");
        Require(scene.UnlinkPrefab());
        Check(scene.PrefabRoot(child) == root, "Unlinking nested member removed outer link");
    }

    void Prefabs(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("linked.json", Source);
        Require(session.Open(path, pack));
        Require(session.Select(3));
        Require(session.InstantiatePrefab());
        const auto copy = session.Selected();
        Check(copy && copy != 3 && session.PrefabRoot(copy) == copy && session.Document().objects.Size() == 6,
              "Linked root or member count");
        const auto child = session.Document().objects[4].id;
        Check(session.PrefabRoot(child) == copy && session.PrefabSource(child) == 3 && session.Find(child)->parent == copy &&
              session.Find(child)->Annotation("tag") == "[1,2]", "Unordered prefab membership");
        Check(!session.InstantiatePrefab(), "An instance cannot be its own template");
        Require(session.Undo());
        Check(!session.Dirty() && !session.PrefabRoot(copy) && !session.Find(child), "Instance creation undo");
        Require(session.Redo());
        auto placement = session.Find(copy)->local;
        placement(0, 3) += 12;
        Require(session.SetLocal(placement));
        Require(session.Select(child));
        Require(session.Rename("My fir"));
        const Scene::Tint tint{{.4f,1,.6f,1}};
        Require(session.BeginEdit());
        Require(session.PreviewTint(tint));
        Require(session.Commit());
        Require(session.Select(UINT64_MAX));
        Require(session.Rename("Pine"));
        auto source = session.Find(UINT64_MAX)->local;
        source(1,3) = 18;
        Require(session.SetLocal(source));
        Require(session.SetMesh({}, pack));
        Require(session.Save());
        Require(session.Open(path, pack));
        Require(session.Select(child));
        Require(session.RefreshPrefab());
        Check(session.Find(child)->local == source && !session.Find(child)->mesh.value &&
              session.Find(child)->Name() == "My fir" && session.Find(child)->tint == tint &&
              session.Find(copy)->local == placement && session.Selected() == child,
              "Refresh lost an override or missed an inherited field");
        Require(session.RefreshPrefab());
        Require(session.Undo());
        Check(!session.Dirty() && session.Find(child)->mesh.value == 102 && session.Find(child)->local != source,
              "One refresh step lost its baseline");
        Require(session.Redo());
        Require(session.RefreshPrefab(true));
        Check(session.Find(child)->Name() == "Pine" && session.Find(child)->tint == Scene::Tint{} &&
              session.Find(copy)->local == placement, "Revert did not preserve root placement");
        Require(session.Save());
        Require(session.Open(path, pack));
        Require(session.Select(copy));
        Require(session.Duplicate());
        Check(!session.PrefabRoot(session.Selected()), "Independent duplicate retained template IDs");
        Require(session.Undo());
        Require(session.Select(child));
        Require(session.Reparent(0));
        Require(session.Select(copy));
        Check(!session.RefreshPrefab() && !session.Find(child)->parent, "Refresh changed unrelated hierarchy");
        Require(session.Undo());
        Require(session.Select(3));
        Require(session.Delete());
        Require(session.Save());
        Require(session.Open(path, pack));
        Require(session.Select(copy));
        Check(!session.PrefabSource(child) && !session.RefreshPrefab() && !session.Dirty() && session.Find(child)->Name() == "Pine",
              "Missing source overwrote flattened objects");
        Require(session.UnlinkPrefab());
        Check(!session.PrefabRoot(child) && session.Find(child)->Name() == "Pine", "Unlink lost current properties");
        Require(session.Undo());
        Check(session.PrefabRoot(child) == copy, "Unlink undo");
        Require(session.Create());
        Check(session.Selected() != 3 && session.Selected() != UINT64_MAX, "Orphan rebound to newly issued ID");

        const auto bad = scratch.Write("bad-link.json",
            R"({"version":1,"objects":[{"id":11,"ngin.editor.prefab":{"instances":[11],"base":{"version":1,"objects":[{"id":11}]}}}]})");
        Require(session.Open(bad, pack, true));
        Require(session.Select(11));
        Check(!session.RefreshPrefab() && !session.Dirty(), "Self-referential link updated");
        Require(session.UnlinkPrefab());
        Check(!session.PrefabRoot(11), "Cannot recover a malformed link");
    }

    void ExplicitPoses(Scratch& scratch, const Assets::PackView& pack)
    {
        using Pose = Editor::Session::TargetPose;
        Editor::Session session;
        const auto path = scratch.Write("poses.json", Source);
        Require(session.Open(path, pack));
        const auto revision = session.Revision();
        const auto hierarchy = session.StructureRevision();
        const auto original = session.WorldTransform(UINT64_MAX).value();
        auto parent = session.Find(1)->local;
        auto child = session.Find(3)->local;
        parent(0,0) = 1e308;
        child(0,0) = child(0,3) = .01;
        const Scene::Tint color{{1,.25f,.75f,1}};
        const std::array targets{Pose{1, parent, color}, Pose{3, child, {}}};
        Check(!session.PreviewPoses({}) && !session.PreviewPoses(std::array{targets[0], targets[0]}) &&
              !session.PreviewPoses(std::array{targets[0], Pose{3, child, {{1,1,1,2}}}}), "Invalid target list accepted");
        Check(!session.PreviewPoses(std::array{targets[0], Pose{4}}) && !session.Editing() &&
              session.WorldTransform(UINT64_MAX).value() == original && session.Find(1)->tint == Scene::Tint{} &&
              !session.CanUndo() && !session.Dirty(), "Invalid descendant left partial edits");
        Require(session.PreviewPoses(targets));
        Check(session.Editing() && !session.Selected() && session.Dirty() && !session.CanUndo() &&
              session.WorldTransform(UINT64_MAX)->Translation().X() > 3e306 && session.Find(1)->tint == color &&
              !session.PreviewTint({}) && !session.Preview({}) && !session.PreviewPoses(targets),
              "Unexpected preview state");
        Require(session.Cancel());
        Check(!session.Dirty() && session.Revision() == revision && session.WorldTransform(UINT64_MAX).value() == original,
              "Cancel changed committed state");
        Require(session.Select(4));
        Require(session.PreviewPoses(targets));
        Require(session.Commit());
        Check(session.Selected() == 4 && session.Revision() == revision + 1 && session.StructureRevision() == hierarchy,
              "Explicit poses changed selection or tracked revisions incorrectly");
        Require(session.Undo());
        Check(session.Revision() == revision + 2 && !session.CanUndo() && !session.Dirty() &&
              session.WorldTransform(UINT64_MAX).value() == original, "One undo must restore the whole batch");
        Require(session.Redo());
        Require(session.PreviewPoses(targets));
        Require(session.Commit());
        Check(session.Revision() == revision + 3 && session.Find(1)->tint == color, "Identical pose recorded after redo");
        Require(session.Open(path, pack, true));
        Check(session.Revision() == revision + 4, "Open reused an old revision");
    }

    void Tint(Scratch& scratch, const Assets::PackView& pack)
    {
        Editor::Session session;
        const auto path = scratch.Write("material.json", Source);
        Require(session.Open(path, pack));
        Require(session.Select(UINT64_MAX));
        const Scene::Tint amber{{1,.5f,.2f,.7f}};
        Require(session.BeginEdit());
        Require(session.PreviewTint(amber));
        Check(session.Dirty() && !session.PreviewTint({{1,1,-1,1}}), "Invalid tint accepted");
        Require(session.Cancel());
        Check(!session.Dirty() && session.Find(UINT64_MAX)->tint == Scene::Tint{}, "Tint cancellation");
        Require(session.BeginEdit());
        Require(session.PreviewTint(amber));
        Require(session.Commit());
        Require(session.Save());
        Require(session.Undo());
        Check(session.Find(UINT64_MAX)->tint == Scene::Tint{} && session.Dirty(), "Undo material");
        Require(session.Redo());
        Require(session.Open(path, pack));
        Check(session.Find(UINT64_MAX)->tint == amber, "Material lost at save");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 2, "Expected cooked pack");
    IO::FileView file;
    Check(file.Open(IO::Path(argv[1])).has_value(), "Cannot map cooked pack");
    auto pack = Assets::PackView::Open(file.Data());
    Check(pack.has_value(), "Invalid cooked pack");
    Scratch scratch;
    OriginConstraint(scratch, *pack);
    Transactions(scratch, *pack);
    Savepoints(scratch, *pack);
    Failures(scratch, *pack);
    Structure(scratch, *pack);
    ReparentAndGroup(scratch, *pack);
    ExplicitPoses(scratch, *pack);
    Tint(scratch, *pack);
    Prefabs(scratch, *pack);
    ExternalAndNested(scratch, *pack);
    Landscape(scratch, *pack);
    Tiles(scratch, *pack);
    Recovery(scratch, *pack);
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
