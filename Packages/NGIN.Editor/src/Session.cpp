#include <NGIN/Editor/Session.hpp>

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <NGIN/Serialization/JSON/JsonWriter.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <utility>

namespace NGIN::Editor
{
    namespace
    {
        using Error = Utilities::Unexpected<Text::String>;

        auto Failure(const IO::Path& path, const IO::IOError& error) -> Error
        {
            return Error(std::format("{}: {} (system error {})", path.View(), error.message.View(),
                                     error.systemCode).c_str());
        }

        auto ReadScene(IO::LocalFileSystem& files, const IO::Path& path, const Text::String* expected = nullptr)
            -> Utilities::Expected<Text::String, Text::String>
        {
            const auto info = files.GetInfo(path);
            if (!info) return Failure(path, info.error());
            if (!info->exists || info->type != IO::EntryType::File)
                return Error(std::format("Expected a regular file at {}", path.View()).c_str());
            if (expected && !info->permissions.writable) return Error("The current scene is read-only");
            if (expected && info->size != expected->Size()) return Error("Scene changed on disk");
            auto text = IO::ReadAllText(files, path);
            if (!text) return Failure(path, text.error());
            if (expected && text->View() != expected->View()) return Error("Scene changed on disk");
            return std::move(*text);
        }

        // Flush a sibling first, then compare the latest disk contents immediately
        // before publication. A new destination must still be absent at rename time.
        auto Publish(IO::LocalFileSystem& files, const IO::Path& path, std::string_view bytes,
                     const Text::String* expected) -> Session::Result
        {
            auto temp = files.CreateTempFile(path.Parent(), "ngin");
            if (!temp) return Failure(path, temp.error());
            struct Cleanup
            {
                IO::LocalFileSystem& files;
                const IO::Path& path;
                bool published{};
                ~Cleanup()
                {
                    if (!published) (void)files.RemoveFile(path);
                }
            } cleanup{files, *temp};

            if (auto write = IO::WriteAllText(files, *temp, bytes); !write) return Failure(path, write.error());
            if (expected)
            {
                if (auto read = ReadScene(files, path, expected); !read) return Error(std::move(read.error()));
            }
            auto result = expected ? files.ReplaceFile(*temp, path) : files.RenameNoReplace(*temp, path);
            if (!result)
            {
                if (result.error().code == IO::IOErrorCode::AlreadyExists)
                    return Error("Save As requires a new file name");
                return Failure(path, result.error());
            }
            cleanup.published = true;
            return {};
        }

        namespace JSON = Serialization::JSON;
        struct Draft
        {
            Text::String original, edited;
        };

        auto DecodeDraft(std::string_view bytes, const IO::Path& source, const Assets::PackView& pack)
            -> Utilities::Expected<Draft, Text::String>
        {
            auto json = JSON::Parse(bytes);
            if (!json || !json->Root().IsObject()) return Error("Invalid recovery file");
            const auto fields = *json->Root().TryObject();
            const auto file = fields.Find("source"), saved = fields.Find("original"), edit = fields.Find("edited");
            if (fields.Size() != 3 || !file || !saved || !edit || file->TryString() != source.Filename() ||
                !saved->TryString() || !edit->TryString()) return Error("Unrecognized recovery file");
            const auto document = Scene::Parse(*edit->TryString());
            if (!document) return Error(document.error());
            if (auto result = Scene::Validate(*document, &pack); !result) return Error(result.error());
            return Draft{Text::String(*saved->TryString()), Text::String(*edit->TryString())};
        }
    }

    auto Session::Open(const IO::Path& path, const Assets::PackView& pack, bool discardChanges) -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit before opening a scene");
        if (Dirty() && !discardChanges) return Error("Save or discard changes before opening a scene");
        if (path.IsEmpty() || path.View().contains('\0')) return Error("Invalid scene path");
        IO::LocalFileSystem files;
        auto absolute = files.Absolute(path);
        if (!absolute) return Failure(path, absolute.error());
        auto text = ReadScene(files, *absolute);
        if (!text) return Error(std::move(text.error()));
        auto document = Scene::Parse(text->View());
        if (!document) return Error(std::move(document.error()));
        if (auto valid = Scene::Validate(*document, &pack); !valid) return Error(std::move(valid.error()));

        // Stage the entire session so a bad file can never displace unsaved edits.
        Session next;
        next.m_document = std::move(*document);
        next.m_path = std::move(*absolute);
        next.m_savedBytes = std::move(*text);
        next.m_revision = m_revision + 1;
        next.m_structureRevision = m_structureRevision + 1;
        if (auto result = next.Index(); !result) return result;
        next.m_issued.Reserve(next.m_document.objects.Size());
        UInt64 largest{};
        for (const auto& object : next.m_document.objects)
        {
            next.m_issued.Insert(object.id, true);
            largest = std::max(largest, object.id);
        }
        next.m_nextId = largest + 1;
        next.ReservePrefabIds();
        *this = std::move(next);
        return {};
    }

    auto Session::Index() -> Result
    {
        const auto& objects = m_document.objects;
        m_indices.Reserve(objects.Size());
        m_nodes.Reserve(objects.Size());
        for (UIntSize i = 0; i < objects.Size(); ++i)
        {
            m_indices.Insert(objects[i].id, i);
            m_nodes.EmplaceBack();
            m_nodes[i].prefab = !objects[i].Annotation("ngin.editor.prefab").empty();
        }
        for (UIntSize i = 0; i < objects.Size(); ++i)
        {
            if (!objects[i].parent) continue;
            auto& parent = m_nodes[m_indices.Get(objects[i].parent)];
            m_nodes[i].nextSibling = std::exchange(parent.firstChild, objects[i].id);
        }
        for (const auto& object : objects)
        {
            if (object.parent) continue;
            if (auto result = Propagate(object.id); !result) return result;
        }
        return {};
    }

    auto Session::Save() -> Result
    {
        return SaveAs(m_path);
    }

    auto Session::SaveAs(const IO::Path& path) -> Result
    {
        if (m_path.IsEmpty()) return Error("Open a scene before saving");
        if (Editing()) return Error("Commit or cancel the current edit before saving");
        if (path.IsEmpty() || path.View().contains('\0')) return Error("Invalid scene path");
        IO::LocalFileSystem files;
        auto absolute = files.Absolute(path);
        if (!absolute) return Failure(path, absolute.error());
        auto text = Scene::Serialize(m_document);
        if (!text) return Error(std::move(text.error()));
        const auto* expected = absolute->View() == m_path.View() ? &m_savedBytes : nullptr;
        if (auto saved = Publish(files, *absolute, text->View(), expected); !saved) return saved;
        if (!expected)
        {
            // A new document must never claim ownership of a different sidecar.
            m_checkpoint = {};
            m_offered = false;
        }
        m_path = std::move(*absolute);
        m_savedBytes = std::move(*text);
        m_savepoint = m_cursor;
        return {};
    }

    auto Session::RecoveryPath() const -> IO::Path
    {
        return m_path.Parent().Join(std::format(".{}.ngin-recovery", m_path.Filename()));
    }

    auto Session::ProbeRecovery(const Assets::PackView& pack) -> Utilities::Expected<Recovery, Text::String>
    {
        if (m_path.IsEmpty() || Editing() || Dirty()) return Error("Inspect recovery after opening a saved scene");
        IO::LocalFileSystem files;
        const auto path = RecoveryPath();
        const auto info = files.GetInfo(path);
        if (!info) return Failure(path, info.error());
        if (!info->exists) return Recovery::None;
        auto bytes = ReadScene(files, path);
        if (!bytes) return Error(bytes.error());
        const auto draft = DecodeDraft(bytes->View(), m_path, pack);
        if (!draft) return Error(draft.error());
        m_checkpoint = std::move(*bytes);
        // A crash between publishing the scene and retiring its checkpoint
        // leaves an identical draft. It needs no recovery prompt.
        m_offered = draft->edited.View() != m_savedBytes.View();
        if (!m_offered) return Recovery::None;
        return draft->original.View() == m_savedBytes.View() ? Recovery::Available : Recovery::Conflict;
    }

    auto Session::Checkpoint() -> Result
    {
        if (m_path.IsEmpty() || Editing()) return Error("Checkpoint only committed scene edits");
        if (m_offered) return Error("A previous recovery is still pending");
        if (!Dirty()) return DiscardRecovery();
        if (m_checkpoint.Size() && m_checkpointRevision == m_revision) return {};
        const auto edited = Scene::Serialize(m_document);
        if (!edited) return Error(edited.error());
        const auto name = JSON::Writer::EscapeString(m_path.Filename());
        const auto original = JSON::Writer::EscapeString(m_savedBytes.View());
        const auto replacement = JSON::Writer::EscapeString(edited->View());
        if (!name || !original || !replacement) return Error("Cannot encode recovery file");
        Text::String bytes("{\"source\":");
        bytes += *name;
        bytes += ",\"original\":";
        bytes += *original;
        bytes += ",\"edited\":";
        bytes += *replacement;
        bytes += '}';
        IO::LocalFileSystem files;
        const auto* expected = m_checkpoint.Size() ? &m_checkpoint : nullptr;
        if (auto result = Publish(files, RecoveryPath(), bytes.View(), expected); !result) return result;
        m_checkpoint = std::move(bytes);
        m_checkpointRevision = m_revision;
        return {};
    }

    auto Session::RecoverAs(const IO::Path& destination, const Assets::PackView& pack) const -> Result
    {
        if (!m_offered || Editing() || Dirty()) return Error("No pending recovery for this saved scene");
        if (destination.IsEmpty() || destination.View().contains('\0')) return Error("Invalid recovery destination");
        IO::LocalFileSystem files;
        auto absolute = files.Absolute(destination);
        if (!absolute) return Failure(destination, absolute.error());
        if (absolute->View() == m_path.View()) return Error("Recovery requires a new file");
        const auto bytes = ReadScene(files, RecoveryPath());
        if (!bytes || bytes->View() != m_checkpoint.View()) return Error("Recovery file changed. Reload the scene.");
        const auto draft = DecodeDraft(bytes->View(), m_path, pack);
        if (!draft) return Error(draft.error());
        return Publish(files, *absolute, draft->edited.View(), nullptr);
    }

    auto Session::DiscardRecovery() -> Result
    {
        if (!m_checkpoint.Size()) return {};
        IO::LocalFileSystem files;
        const auto path = RecoveryPath();
        const auto info = files.GetInfo(path);
        if (!info) return Failure(path, info.error());
        if (info->exists)
        {
            const auto current = ReadScene(files, path);
            if (!current || current->View() != m_checkpoint.View()) return Error("Recovery file changed. Kept it intact.");
            if (auto removed = files.RemoveFile(path); !removed) return Failure(path, removed.error());
        }
        m_checkpoint = {};
        m_offered = false;
        return {};
    }

    auto Session::Find(UInt64 id) const -> const Scene::Object*
    {
        const auto* index = m_indices.GetPtr(id);
        return index ? &m_document.objects[*index] : nullptr;
    }

    auto Session::WorldTransform(UInt64 id) const -> Utilities::Expected<Math::AffineMatrix3D, Text::String>
    {
        const auto* index = m_indices.GetPtr(id);
        if (!index) return Error("Unknown scene object");
        return m_nodes[*index].world;
    }

    auto Session::RequireOriginMesh(UInt64 mesh) -> Result
    {
        if (!mesh || Editing()) return Error("Expected an origin mesh in an idle scene");
        UInt64 id{};
        for (const auto& object : m_document.objects)
        {
            if (object.mesh.value != mesh) continue;
            if (id || object.parent || object.local != Math::AffineMatrix3D{})
                return Error("The project requires one unparented terrain reference at the world origin");
            id = object.id;
        }
        if (!id || (m_originId && m_originId != id)) return Error("Missing required terrain reference");
        m_originMesh = mesh;
        m_originId = id;
        return {};
    }

    auto Session::Propagate(UInt64 id) -> Result
    {
        // Parent before children, visiting only the edited subtree without recursion.
        m_pending.Clear();
        m_pending.PushBack(id);
        while (m_pending.Size())
        {
            const auto index = m_indices.Get(m_pending[m_pending.Size() - 1]);
            m_pending.PopBack();
            const auto& object = m_document.objects[index];
            if (AtFixedOrigin(object.id) && object.local != Math::AffineMatrix3D{})
                return Error("The terrain reference must remain at the world origin");
            auto& node = m_nodes[index];
            node.world = object.parent ? m_nodes[m_indices.Get(object.parent)].world * object.local : object.local;
            for (UIntSize i = 0; i < 12; ++i)
                if (!std::isfinite(node.world.Data()[i]))
                    return Error(std::format("Non-finite transform at object {}", object.id).c_str());
            for (auto child = node.firstChild; child; child = m_nodes[m_indices.Get(child)].nextSibling)
                m_pending.PushBack(child);
        }
        return {};
    }

    auto Session::Apply(UInt64 id, const Math::AffineMatrix3D& local) -> Result
    {
        auto& current = m_document.objects[m_indices.Get(id)].local;
        const auto previous = std::exchange(current, local);
        if (auto result = Propagate(id); !result)
        {
            current = previous;
            (void)Propagate(id);
            return result;
        }
        return {};
    }

    auto Session::Select(UInt64 id) -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit before selecting");
        if (id && !Find(id)) return Error("Unknown scene object");
        m_selected = id;
        return {};
    }

    static auto ChangedLandscape(const Scene::Landscape& prior, const Scene::Landscape& next) -> bool
    {
        return !(prior.wind == next.wind && std::ranges::equal(prior.strokes, next.strokes) &&
                 std::ranges::equal(prior.camera, next.camera) && std::ranges::equal(prior.trees, next.trees) &&
                 prior.world == next.world);
    }

    auto Session::Dirty() const -> bool
    {
        return m_cursor != m_savepoint || (Landscaping() && ChangedLandscape(*m_edit.landscape, m_document.landscape)) ||
            std::ranges::any_of(m_edit.poses, [](const Pose& pose) {
            return pose.Changed();
        });
    }

    auto Session::BeginEdit() -> Result
    {
        if (Editing()) return Error("An edit is already active");
        if (!m_selected) return Error("Select an object before editing");
        const auto& object = *Find(m_selected);
        m_edit.poses.PushBack({m_selected, object.local, object.local, object.tint, object.tint});
        return {};
    }

    auto Session::Preview(const Math::AffineMatrix3D& local) -> Result
    {
        if (!Editing()) return Error("Begin an edit before previewing");
        if (m_edit.explicitTargets) return Error("Commit or cancel the pending poses");
        if (m_group.Size()) return Error("A group edit requires a world delta");
        if (auto result = Apply(m_selected, local); !result) return result;
        m_edit.poses[0].after = local;
        return {};
    }

    auto Session::PreviewTint(Scene::Tint tint) -> Result
    {
        if (!Editing()) return Error("Begin an edit before previewing");
        if (m_edit.explicitTargets) return Error("Commit or cancel the pending poses");
        if (m_group.Size()) return Error("A group edit requires a world delta");
        if (!tint.Valid()) return Error("Color channels must be in [0, 1]");
        m_document.objects[m_indices.Get(m_selected)].tint = tint;
        m_edit.poses[0].nextTint = tint;
        return {};
    }

    auto Session::PreviewGroup(std::span<const UInt64> roots, const Math::AffineMatrix3D& worldDelta) -> Result
    {
        if (!Editing()) return Error("Begin an edit before previewing");
        if (m_edit.explicitTargets) return Error("Commit or cancel the pending poses");
        if (roots.empty()) return Error("Select at least one group member");
        Containers::Vector<UInt64> members;
        for (const auto id : roots) members.PushBack(id);
        std::ranges::sort(members);
        if (m_group.Size() && !std::ranges::equal(members, m_group))
            return Error("Group members cannot change during a drag");

        Containers::Vector<Pose> poses;
        if (!m_group.Size())
        {
            if (m_edit.poses[0].Changed()) return Error("A local preview is already active");
            if (std::ranges::adjacent_find(members) != members.end()) return Error("Duplicate group member");
            for (const auto id : members)
            {
                const auto* object = Find(id);
                if (!object) return Error("Unknown group member");
                auto parent = object->parent;
                while (parent && !std::ranges::binary_search(members, parent)) parent = Find(parent)->parent;
                // A selected ancestor already carries the entire subtree.
                if (!parent) poses.PushBack({id, object->local, object->local, object->tint, object->tint});
            }
        }
        else poses = m_edit.poses;

        // Each candidate is relative to the original pose, never the previous preview.
        for (auto& pose : poses)
        {
            const auto parent = Find(pose.id)->parent;
            if (worldDelta == Math::AffineMatrix3D{}) pose.after = pose.before;
            else if (!parent) pose.after = worldDelta * pose.before;
            else
            {
                const auto& world = m_nodes[m_indices.Get(parent)].world;
                const auto inverse = Math::TryInverse(world);
                if (!inverse) return Error("Cannot transform a group under a singular parent");
                pose.after = *inverse * (worldDelta * (world * pose.before));
            }
        }
        for (UIntSize i = 0; i < poses.Size(); ++i)
        {
            if (auto result = Apply(poses[i].id, poses[i].after); !result)
            {
                for (UIntSize j = 0; j < i; ++j)
                    (void)Apply(poses[j].id, m_group.Size() ? m_edit.poses[j].after : poses[j].before);
                return result;
            }
        }
        m_group = std::move(members);
        m_edit.poses = std::move(poses);
        return {};
    }

    auto Session::PreviewPoses(std::span<const TargetPose> poses) -> Result
    {
        if (Editing()) return Error("An edit is already active");
        if (poses.empty()) return Error("Expected at least one target pose");
        Change change;
        change.explicitTargets = true;
        Containers::FlatHashMap<UInt64, bool> seen;
        for (const auto& target : poses)
        {
            const auto* object = Find(target.id);
            if (!object) return Error("Unknown scene object");
            if (seen.Contains(target.id)) return Error("Duplicate pose target");
            if (!target.tint.Valid()) return Error("Color channels must be in [0, 1]");
            seen.Insert(target.id, true);
            change.poses.PushBack({target.id, object->local, target.local, object->tint, target.tint});
        }
        if (auto result = Replay(change, true); !result)
        {
            (void)Replay(change, false);
            return result;
        }
        m_edit = std::move(change);
        return {};
    }

    void Session::Record(Change change)
    {
        // A discarded redo branch may contain the only saved revision.
        if (m_savepoint > m_cursor) m_savepoint = std::numeric_limits<UIntSize>::max();
        while (m_history.Size() > m_cursor) m_history.PopBack();
        m_history.PushBack(std::move(change));
        ++m_cursor;
        ++m_revision;
    }

    auto Session::Commit() -> Result
    {
        if (!Editing()) return Error("No edit to commit");
        if ((Landscaping() && ChangedLandscape(*m_edit.landscape, m_document.landscape)) ||
            std::ranges::any_of(m_edit.poses, [](const Pose& pose) { return pose.Changed(); }))
            Record(std::move(m_edit));
        m_edit = {};
        m_group.Clear();
        return {};
    }

    auto Session::Cancel() -> Result
    {
        if (!Editing()) return Error("No edit to cancel");
        if (auto restored = Replay(m_edit, false); !restored) return restored;
        m_edit = {};
        m_group.Clear();
        return {};
    }

    auto Session::SetLocal(const Math::AffineMatrix3D& local) -> Result
    {
        if (auto begin = BeginEdit(); !begin) return begin;
        if (auto preview = Preview(local); !preview)
        {
            m_edit = {}; // Apply already restored the previous transform.
            return preview;
        }
        return Commit();
    }

    auto Session::Undo() -> Result
    {
        if (!CanUndo()) return Error("Undo is unavailable");
        if (auto result = Replay(m_history[m_cursor - 1], false); !result) return result;
        --m_cursor;
        ++m_revision;
        return {};
    }

    auto Session::Redo() -> Result
    {
        if (!CanRedo()) return Error("Redo is unavailable");
        if (auto result = Replay(m_history[m_cursor], true); !result) return result;
        ++m_cursor;
        ++m_revision;
        return {};
    }
}
