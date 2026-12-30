#pragma once

#include <NGIN/Containers/FlatHashMap.hpp>
#include <NGIN/IO/Path.hpp>
#include <NGIN/Scene/Document.hpp>
#include <memory>
#include <span>

namespace NGIN::Editor
{
    class Session
    {
    public:
        using Result = Utilities::Expected<void, Text::String>;

        [[nodiscard]] auto Document() const noexcept -> const Scene::Document& { return m_document; }
        [[nodiscard]] auto Path() const noexcept -> const IO::Path& { return m_path; }
        [[nodiscard]] auto Selected() const noexcept -> UInt64 { return m_selected; }
        [[nodiscard]] auto Revision() const noexcept -> UInt64 { return m_revision; }
        [[nodiscard]] auto StructureRevision() const noexcept -> UInt64 { return m_structureRevision; }
        [[nodiscard]] auto Find(UInt64 id) const -> const Scene::Object*;
        [[nodiscard]] auto WorldTransform(UInt64 id) const -> Utilities::Expected<Math::AffineMatrix3D, Text::String>;
        [[nodiscard]] auto Landscaping() const noexcept -> bool { return m_edit.landscape != nullptr; }
        [[nodiscard]] auto Editing() const noexcept -> bool { return Landscaping() || m_edit.poses.Size() != 0; }
        [[nodiscard]] auto Dirty() const -> bool;
        [[nodiscard]] auto CanUndo() const noexcept -> bool { return !Editing() && m_cursor != 0; }
        [[nodiscard]] auto CanRedo() const noexcept -> bool { return !Editing() && m_cursor < m_history.Size(); }

        // Optional per-open-document constraint from a trusted native preview.
        [[nodiscard]] auto RequireOriginMesh(UInt64 mesh) -> Result;
        [[nodiscard]] auto AtFixedOrigin(UInt64 id) const -> bool { return id && id == m_originId; }
        [[nodiscard]] auto Select(UInt64 id) -> Result;
        [[nodiscard]] auto Create(std::string_view name = "Object", UInt64 parent = 0) -> Result;
        [[nodiscard]] auto CreateMesh(const Assets::PackView& pack, Assets::AssetId mesh, std::string_view name = "Mesh",
                                      UInt64 parent = 0, const Math::AffineMatrix3D& local = {}) -> Result;
        struct Tile
        {
            Int32 x{}, y{};
            auto operator==(const Tile&) const -> bool = default;
        };
        [[nodiscard]] auto PaintTiles(const Assets::PackView& pack, Assets::AssetId mesh,
                                      std::span<const Tile> cells, bool erase = false) -> Result;
        [[nodiscard]] auto Duplicate() -> Result { return CopySubtree(false, *this, m_selected, {}, nullptr); }
        [[nodiscard]] auto InstantiatePrefab() -> Result { return CopySubtree(true, *this, m_selected, {}, nullptr); }
        [[nodiscard]] auto InstantiateExternal(const Session& source, UInt64 id, std::string_view project,
                                               const Assets::PackView& pack) -> Result;
        [[nodiscard]] auto PrefabRoot(UInt64 id) const -> UInt64;
        [[nodiscard]] auto PrefabSource(UInt64 id) const -> UInt64;
        [[nodiscard]] auto PrefabProject(UInt64 id) const -> Text::String;
        [[nodiscard]] auto RefreshPrefab(bool revert = false) -> Result { return RefreshLink(*this, {}, nullptr, revert); }
        [[nodiscard]] auto RefreshExternal(const Session& source, std::string_view project,
                                           const Assets::PackView& pack, bool revert = false) -> Result;
        [[nodiscard]] auto UnlinkPrefab() -> Result;
        [[nodiscard]] auto Delete() -> Result;
        [[nodiscard]] auto Reparent(UInt64 parent) -> Result;
        [[nodiscard]] auto Rename(std::string_view name) -> Result;
        [[nodiscard]] auto SetMesh(Assets::AssetId mesh, const Assets::PackView& pack) -> Result;
        [[nodiscard]] auto SetLandscape(Scene::Landscape landscape) -> Result;
        [[nodiscard]] auto PreviewLandscape(Scene::Landscape landscape) -> Result;
        [[nodiscard]] auto SetRendering(const std::optional<Scene::RenderProfile>& settings) -> Result;
        [[nodiscard]] auto SetPostProcessing(Scene::PostProcessing settings) -> Result;
        [[nodiscard]] auto SetLights(Containers::Vector<Scene::Light> lights) -> Result;
        [[nodiscard]] auto ValidateAssets(const Assets::PackView& proposed) const -> Result;

        [[nodiscard]] auto BeginEdit() -> Result;
        [[nodiscard]] auto Preview(const Math::AffineMatrix3D& local) -> Result;
        [[nodiscard]] auto PreviewTint(Scene::Tint tint) -> Result;
        [[nodiscard]] auto PreviewGroup(std::span<const UInt64> roots, const Math::AffineMatrix3D& worldDelta) -> Result;
        struct TargetPose
        {
            UInt64 id{};
            Math::AffineMatrix3D local;
            Scene::Tint tint;
        };
        // Starts a single transaction with explicit targets, independent of selection.
        [[nodiscard]] auto PreviewPoses(std::span<const TargetPose> poses) -> Result;
        [[nodiscard]] auto Commit() -> Result;
        [[nodiscard]] auto Cancel() -> Result;
        [[nodiscard]] auto SetLocal(const Math::AffineMatrix3D& local) -> Result;
        [[nodiscard]] auto Undo() -> Result;
        [[nodiscard]] auto Redo() -> Result;

        [[nodiscard]] auto Open(const IO::Path& path, const Assets::PackView& pack, bool discardChanges = false) -> Result;
        [[nodiscard]] auto Save() -> Result;
        [[nodiscard]] auto SaveAs(const IO::Path& path) -> Result;

        enum class Recovery { None, Available, Conflict };
        [[nodiscard]] auto RecoveryPath() const -> IO::Path;
        [[nodiscard]] auto ProbeRecovery(const Assets::PackView& pack) -> Utilities::Expected<Recovery, Text::String>;
        [[nodiscard]] auto Checkpoint() -> Result;
        [[nodiscard]] auto RecoverAs(const IO::Path& destination, const Assets::PackView& pack) const -> Result;
        [[nodiscard]] auto DiscardRecovery() -> Result;

    private:
        struct Pose
        {
            UInt64 id;
            Math::AffineMatrix3D before, after;
            Scene::Tint priorTint, nextTint;
            [[nodiscard]] auto Changed() const -> bool { return before != after || priorTint != nextTint; }
        };

        struct Slot
        {
            UIntSize index;
            Scene::Object object;
        };

        struct Change
        {
            Containers::Vector<Pose> poses;
            bool explicitTargets{};
            Containers::Vector<Slot> removed, inserted;
            UInt64 selectionBefore{}, selectionAfter{};
            std::unique_ptr<Scene::Landscape> landscape;
            std::unique_ptr<Scene::AuthoringData> authoring;
            std::unique_ptr<Scene::PostProcessing> postProcessing;
            std::unique_ptr<Containers::Vector<Scene::Light>> lights;
        };

        struct Node
        {
            UInt64 firstChild{}, nextSibling{};
            Math::AffineMatrix3D world;
            bool prefab{};
        };

        auto Propagate(UInt64 id) -> Result;
        auto Apply(UInt64 id, const Math::AffineMatrix3D& local) -> Result;
        auto Index() -> Result;
        auto AllocateId(UInt64& cursor) const -> UInt64;
        auto CopySubtree(bool linked, const Session& from, UInt64 selected, std::string_view project,
                         const Assets::PackView* pack) -> Result;
        auto RefreshLink(const Session& from, std::string_view project, const Assets::PackView* pack, bool revert) -> Result;
        void ReservePrefabIds();
        auto Subtree(UInt64 root) const -> Containers::Vector<UIntSize>;
        auto Insert(std::string_view name, UInt64 parent, Assets::AssetId mesh, const Math::AffineMatrix3D& local) -> Result;
        auto ReplaceObject(Scene::Object object) -> Result;
        auto ChangeStructure(Change change) -> Result;
        auto Replay(Change& change, bool forward) -> Result;
        void Record(Change change);

        Scene::Document m_document;
        IO::Path m_path;
        Text::String m_savedBytes;
        Text::String m_checkpoint;
        UInt64 m_revision{}, m_checkpointRevision{};
        bool m_offered{};
        Containers::FlatHashMap<UInt64, UIntSize> m_indices;
        Containers::FlatHashMap<UInt64, bool> m_issued;
        Containers::Vector<Node> m_nodes;
        Containers::Vector<UInt64> m_pending;
        Containers::Vector<Change> m_history;
        UIntSize m_cursor{}, m_savepoint{};
        UInt64 m_originId{}, m_originMesh{};
        UInt64 m_selected{}, m_structureRevision{}, m_nextId{1};
        Change m_edit;
        Containers::Vector<UInt64> m_group;
    };
}
