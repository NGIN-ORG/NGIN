#include <NGIN/Editor/Session.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace NGIN::Editor
{
    namespace
    {
        using Error = Utilities::Unexpected<Text::String>;
    }

    auto Session::ValidateAssets(const Assets::PackView& proposed) const -> Result
    {
        if (auto result = Scene::Validate(m_document, &proposed); !result) return result;
        for (const auto& change : m_history)
            for (const auto* slots : {&change.inserted, &change.removed})
                for (const auto& slot : *slots)
                    if (const auto id = slot.object.mesh; id.value && !proposed.Mesh(id))
                        return Error(std::format("History still references mesh {}", id.value).c_str());
        return {};
    }

    auto Session::SetLandscape(Scene::Landscape landscape) -> Result
    {
        if (Editing() || Path().IsEmpty()) return Error("Landscape editing requires an open, idle scene");
        if (!landscape.Valid()) return Error("Invalid landscape stroke, wind or camera key");
        const auto& prior = m_document.landscape;
        if (prior.wind == landscape.wind && std::ranges::equal(prior.strokes, landscape.strokes) &&
            std::ranges::equal(prior.camera, landscape.camera)) return {};
        Change change;
        change.landscape = std::make_unique<Scene::Landscape>(std::move(m_document.landscape));
        m_document.landscape = std::move(landscape);
        Record(std::move(change));
        return {};
    }

    auto Session::Replay(Change& change, bool forward) -> Result
    {
        if (change.landscape)
        {
            std::swap(m_document.landscape, *change.landscape);
            return {};
        }
        if (change.poses.Size())
        {
            for (const auto& pose : change.poses)
            {
                if (pose.before != pose.after)
                    if (auto result = Apply(pose.id, forward ? pose.after : pose.before); !result) return result;
                m_document.objects[m_indices.Get(pose.id)].tint = forward ? pose.nextTint : pose.priorTint;
            }
            return {};
        }

        // History holds only affected objects and their original slots. Merge in
        // document order, so undo restores even non-contiguous subtrees exactly.
        const auto& removed = forward ? change.removed : change.inserted;
        const auto& inserted = forward ? change.inserted : change.removed;
        Session next;
        auto& objects = next.m_document.objects;
        objects.Reserve(m_document.objects.Size() - removed.Size() + inserted.Size());
        UIntSize out{}, in{};
        for (UIntSize i = 0; i < m_document.objects.Size(); ++i)
        {
            if (out < removed.Size() && removed[out].index == i)
            {
                ++out;
                continue;
            }
            while (in < inserted.Size() && inserted[in].index == objects.Size())
                objects.PushBack(inserted[in++].object);
            objects.PushBack(m_document.objects[i]);
        }
        while (in < inserted.Size()) objects.PushBack(inserted[in++].object);
        if (auto valid = Scene::Validate(next.m_document); !valid) return valid;
        if (auto indexed = next.Index(); !indexed) return indexed;
        m_document.objects = std::move(objects);
        m_indices = std::move(next.m_indices);
        m_nodes = std::move(next.m_nodes);
        m_selected = forward ? change.selectionAfter : change.selectionBefore;
        ++m_structureRevision;
        return {};
    }

    auto Session::ChangeStructure(Change change) -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit first");
        change.selectionBefore = m_selected;
        if (auto result = Replay(change, true); !result) return result;
        for (const auto& slot : change.inserted)
            if (!m_issued.Contains(slot.object.id)) m_issued.Insert(slot.object.id, true);
        Record(std::move(change));
        return {};
    }

    auto Session::ReplaceObject(Scene::Object object) -> Result
    {
        const auto index = m_indices.Get(object.id);
        Change change;
        change.selectionAfter = object.id;
        change.removed.PushBack({index, m_document.objects[index]});
        change.inserted.PushBack({index, std::move(object)});
        return ChangeStructure(std::move(change));
    }

    auto Session::AllocateId(UInt64& cursor) const -> UInt64
    {
        // Continue through wraparound for documents containing UINT64_MAX.
        // Never reuse an ID from a deletion or a discarded redo branch.
        while (!cursor || m_issued.Contains(cursor)) ++cursor;
        return cursor++;
    }

    auto Session::Insert(std::string_view name, UInt64 parent, Assets::AssetId mesh,
                         const Math::AffineMatrix3D& local) -> Result
    {
        if (m_path.IsEmpty()) return Error("Open a scene before creating an object");
        if (parent && !Find(parent)) return Error("Unknown parent");
        auto cursor = m_nextId;
        Scene::Object object{.id = AllocateId(cursor), .parent = parent, .mesh = mesh, .local = local};
        if (auto result = object.SetName(name); !result) return result;
        Change change;
        change.selectionAfter = object.id;
        change.inserted.PushBack({m_document.objects.Size(), std::move(object)});
        if (auto result = ChangeStructure(std::move(change)); !result) return result;
        m_nextId = cursor;
        return {};
    }

    auto Session::Create(std::string_view name, UInt64 parent) -> Result
    {
        return Insert(name, parent, {}, {});
    }

    auto Session::CreateMesh(const Assets::PackView& pack, Assets::AssetId mesh, std::string_view name,
                             UInt64 parent, const Math::AffineMatrix3D& local) -> Result
    {
        if (!pack.Mesh(mesh)) return Error("Mesh is absent from the cooked pack");
        return Insert(name, parent, mesh, local);
    }

    auto Session::Subtree(UInt64 root) const -> Containers::Vector<UIntSize>
    {
        Containers::Vector<UIntSize> indices;
        indices.PushBack(m_indices.Get(root));
        for (UIntSize i = 0; i < indices.Size(); ++i)
        {
            for (auto child = m_nodes[indices[i]].firstChild; child; child = m_nodes[m_indices.Get(child)].nextSibling)
                indices.PushBack(m_indices.Get(child));
        }
        std::ranges::sort(indices);
        return indices;
    }

    auto Session::Duplicate() -> Result
    {
        if (!m_selected) return Error("Select an object to duplicate");
        const auto indices = Subtree(m_selected);
        Containers::FlatHashMap<UInt64, UInt64> copies;
        copies.Reserve(indices.Size());
        auto cursor = m_nextId;
        for (const auto index : indices)
            copies.Insert(m_document.objects[index].id, AllocateId(cursor));

        Change change;
        change.selectionAfter = copies.Get(m_selected);
        for (const auto index : indices)
        {
            auto object = m_document.objects[index];
            if (object.id == m_selected)
            {
                if (!object.Name().empty())
                    if (auto named = object.SetName(std::format("{} Copy", object.Name())); !named) return named;
            }
            else object.parent = copies.Get(object.parent);
            object.id = copies.Get(object.id);
            change.inserted.PushBack({m_document.objects.Size() + change.inserted.Size(), std::move(object)});
        }
        if (auto result = ChangeStructure(std::move(change)); !result) return result;
        m_nextId = cursor;
        return {};
    }

    auto Session::Delete() -> Result
    {
        if (!m_selected) return Error("Select an object to delete");
        Change change;
        change.selectionAfter = Find(m_selected)->parent;
        for (const auto index : Subtree(m_selected))
            change.removed.PushBack({index, m_document.objects[index]});
        return ChangeStructure(std::move(change));
    }

    auto Session::Reparent(UInt64 parent) -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit first");
        if (!m_selected) return Error("Select an object to reparent");
        if (parent && !Find(parent)) return Error("Unknown parent");
        auto object = *Find(m_selected);
        if (object.parent == parent) return {};
        for (auto id = parent; id; id = Find(id)->parent)
            if (id == m_selected) return Error("Reparenting would create a cycle");
        object.parent = parent;
        object.local = m_nodes[m_indices.Get(m_selected)].world;
        if (parent)
        {
            const auto inverse = Math::TryInverse(m_nodes[m_indices.Get(parent)].world);
            if (!inverse) return Error("Cannot reparent under a singular transform");
            object.local = *inverse * object.local;
        }
        return ReplaceObject(std::move(object));
    }

    auto Session::Rename(std::string_view name) -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit first");
        if (!m_selected) return Error("Select an object to rename");
        auto object = *Find(m_selected);
        if (object.Name() == name) return {};
        if (auto named = object.SetName(name); !named) return named;
        return ReplaceObject(std::move(object));
    }

    auto Session::SetMesh(Assets::AssetId mesh, const Assets::PackView& pack) -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit first");
        if (!m_selected) return Error("Select an object to assign a mesh");
        if (mesh.value && !pack.Mesh(mesh)) return Error("Mesh is absent from the cooked pack");
        auto object = *Find(m_selected);
        if (object.mesh == mesh) return {};
        object.mesh = mesh;
        return ReplaceObject(std::move(object));
    }
}
