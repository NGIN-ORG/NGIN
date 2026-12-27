#pragma once

#include <NGIN/Containers/FlatHashMap.hpp>
#include <NGIN/IO/Path.hpp>
#include <NGIN/Scene/Document.hpp>

namespace NGIN::Editor
{
    class Session
    {
    public:
        using Result = Utilities::Expected<void, Text::String>;

        [[nodiscard]] auto Document() const noexcept -> const Scene::Document& { return m_document; }
        [[nodiscard]] auto Path() const noexcept -> const IO::Path& { return m_path; }
        [[nodiscard]] auto Selected() const noexcept -> UInt64 { return m_selected; }
        [[nodiscard]] auto Find(UInt64 id) const -> const Scene::Object*;
        [[nodiscard]] auto WorldTransform(UInt64 id) const -> Utilities::Expected<Math::AffineMatrix3D, Text::String>;
        [[nodiscard]] auto Editing() const noexcept -> bool { return m_editing; }
        [[nodiscard]] auto Dirty() const -> bool;
        [[nodiscard]] auto CanUndo() const noexcept -> bool { return !m_editing && m_cursor != 0; }
        [[nodiscard]] auto CanRedo() const noexcept -> bool { return !m_editing && m_cursor < m_history.Size(); }

        [[nodiscard]] auto Select(UInt64 id) -> Result;
        [[nodiscard]] auto BeginEdit() -> Result;
        [[nodiscard]] auto Preview(const Math::AffineMatrix3D& local) -> Result;
        [[nodiscard]] auto Commit() -> Result;
        [[nodiscard]] auto Cancel() -> Result;
        [[nodiscard]] auto SetLocal(const Math::AffineMatrix3D& local) -> Result;
        [[nodiscard]] auto Undo() -> Result;
        [[nodiscard]] auto Redo() -> Result;

        [[nodiscard]] auto Open(const IO::Path& path, const Assets::PackView& pack, bool discardChanges = false) -> Result;
        [[nodiscard]] auto Save() -> Result;
        [[nodiscard]] auto SaveAs(const IO::Path& path) -> Result;

    private:
        struct Change
        {
            UInt64 id;
            Math::AffineMatrix3D before, after;
        };

        struct Node
        {
            UInt64 firstChild{}, nextSibling{};
            Math::AffineMatrix3D world;
        };

        auto Propagate(UInt64 id) -> Result;
        auto Apply(UInt64 id, const Math::AffineMatrix3D& local) -> Result;

        Scene::Document m_document;
        IO::Path m_path;
        Text::String m_savedBytes;
        Containers::FlatHashMap<UInt64, UIntSize> m_indices;
        Containers::Vector<Node> m_nodes;
        Containers::Vector<UInt64> m_pending;
        Containers::Vector<Change> m_history;
        UIntSize m_cursor{}, m_savepoint{};
        UInt64 m_selected{};
        bool m_editing{};
        Math::AffineMatrix3D m_before;
    };
}
