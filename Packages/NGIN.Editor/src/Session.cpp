#include <NGIN/Editor/Session.hpp>

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>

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
        const auto& objects = next.m_document.objects;
        next.m_indices.Reserve(objects.Size());
        next.m_nodes.Reserve(objects.Size());
        for (UIntSize i = 0; i < objects.Size(); ++i)
        {
            next.m_indices.Insert(objects[i].id, i);
            next.m_nodes.EmplaceBack();
        }
        for (UIntSize i = 0; i < objects.Size(); ++i)
        {
            if (!objects[i].parent) continue;
            auto& parent = next.m_nodes[next.m_indices.Get(objects[i].parent)];
            next.m_nodes[i].nextSibling = std::exchange(parent.firstChild, objects[i].id);
        }
        for (const auto& object : objects)
        {
            if (object.parent) continue;
            if (auto result = next.Propagate(object.id); !result) return result;
        }
        *this = std::move(next);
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
        m_path = std::move(*absolute);
        m_savedBytes = std::move(*text);
        m_savepoint = m_cursor;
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

    auto Session::Dirty() const -> bool
    {
        return m_cursor != m_savepoint || (Editing() && Find(m_selected)->local != m_before);
    }

    auto Session::BeginEdit() -> Result
    {
        if (Editing()) return Error("An edit is already active");
        if (!m_selected) return Error("Select an object before editing");
        m_before = Find(m_selected)->local;
        m_editing = true;
        return {};
    }

    auto Session::Preview(const Math::AffineMatrix3D& local) -> Result
    {
        if (!Editing()) return Error("Begin an edit before previewing");
        return Apply(m_selected, local);
    }

    auto Session::Commit() -> Result
    {
        if (!Editing()) return Error("No edit to commit");
        const auto& after = Find(m_selected)->local;
        if (after != m_before)
        {
            // A discarded redo branch may contain the only saved revision.
            if (m_savepoint > m_cursor) m_savepoint = std::numeric_limits<UIntSize>::max();
            while (m_history.Size() > m_cursor) m_history.PopBack();
            m_history.PushBack({m_selected, m_before, after});
            ++m_cursor;
        }
        m_editing = false;
        return {};
    }

    auto Session::Cancel() -> Result
    {
        if (!Editing()) return Error("No edit to cancel");
        if (auto restored = Apply(m_selected, m_before); !restored) return restored;
        m_editing = false;
        return {};
    }

    auto Session::SetLocal(const Math::AffineMatrix3D& local) -> Result
    {
        if (auto begin = BeginEdit(); !begin) return begin;
        if (auto preview = Preview(local); !preview)
        {
            m_editing = false; // Apply already restored the previous transform.
            return preview;
        }
        return Commit();
    }

    auto Session::Undo() -> Result
    {
        if (!CanUndo()) return Error("Undo is unavailable");
        const auto& change = m_history[m_cursor - 1];
        if (auto result = Apply(change.id, change.before); !result) return result;
        --m_cursor;
        return {};
    }

    auto Session::Redo() -> Result
    {
        if (!CanRedo()) return Error("Redo is unavailable");
        const auto& change = m_history[m_cursor];
        if (auto result = Apply(change.id, change.after); !result) return result;
        ++m_cursor;
        return {};
    }
}
