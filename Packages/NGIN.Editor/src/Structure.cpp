#include <NGIN/Editor/Session.hpp>

#include <algorithm>
#include <cmath>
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
        if (auto result = PreviewLandscape(std::move(landscape)); !result) return result;
        return Commit();
    }

    auto Session::PreviewLandscape(Scene::Landscape landscape) -> Result
    {
        if (Editing() || Path().IsEmpty()) return Error("Landscape editing requires an open, idle scene");
        if (const auto reason = landscape.world.Diagnostic(); !reason.empty()) return Error(Text::String(reason));
        if (!landscape.Valid()) return Error("Invalid landscape stroke, tree, wind or camera key");
        for (const auto& pin : landscape.world.protections)
            if (pin.fixed && !Find(pin.id)) return Error("Missing protected object");
        m_edit.landscape = std::make_unique<Scene::Landscape>(std::move(m_document.landscape));
        m_edit.explicitTargets = true;
        m_document.landscape = std::move(landscape);
        return {};
    }

    auto Session::SetRendering(const std::optional<Scene::RenderProfile>& settings) -> Result
    {
        if (Editing() || Path().IsEmpty()) return Error("Rendering requires an open, idle scene");
        if (m_document.Rendering() == settings) return {};
        Change change;
        change.authoring = std::make_unique<Scene::AuthoringData>(m_document.authoring);
        if (auto result = m_document.SetRendering(settings); !result) return result;
        Record(std::move(change));
        return {};
    }

    auto Session::SetPostProcessing(Scene::PostProcessing settings) -> Result
    {
        if (Editing() || Path().IsEmpty()) return Error("Post processing requires an open, idle scene");
        if (!settings.Valid()) return Error("Invalid post-processing settings");
        if (m_document.postProcessing == settings) return {};
        Change change;
        change.postProcessing = std::make_unique<Scene::PostProcessing>(m_document.postProcessing);
        m_document.postProcessing = settings;
        Record(std::move(change));
        return {};
    }

    auto Session::SetLights(Containers::Vector<Scene::Light> lights) -> Result
    {
        if (Editing() || Path().IsEmpty()) return Error("Lighting requires an open, idle scene");
        if (!Scene::ValidLights({lights.data(), lights.Size()})) return Error("Invalid or duplicate light");
        if (std::ranges::equal(m_document.lights, lights)) return {};
        Change change;
        change.lights = std::make_unique<Containers::Vector<Scene::Light>>(std::move(m_document.lights));
        m_document.lights = std::move(lights);
        Record(std::move(change));
        return {};
    }

    auto Session::Replay(Change& change, bool forward) -> Result
    {
        if (change.lights)
        {
            std::swap(m_document.lights, *change.lights);
            return {};
        }
        if (change.authoring)
        {
            std::swap(m_document.authoring, *change.authoring);
            return {};
        }
        if (change.postProcessing)
        {
            std::swap(m_document.postProcessing, *change.postProcessing);
            return {};
        }
        if (change.landscape)
        {
            std::swap(m_document.landscape, *change.landscape);
            return {};
        }
        if (change.poses.Size())
        {
            // Explicit targets may include both a parent and a child. Install
            // their local values together before checking any world matrix.
            if (change.explicitTargets && change.poses.Size() > 1)
            {
                for (const auto& pose : change.poses)
                {
                    auto& object = m_document.objects[m_indices.Get(pose.id)];
                    object.local = forward ? pose.after : pose.before;
                    object.tint = forward ? pose.nextTint : pose.priorTint;
                }
                for (const auto& object : m_document.objects)
                    if (!object.parent)
                        if (auto result = Propagate(object.id); !result) return result;
                return {};
            }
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
        if (m_originMesh)
        {
            next.m_originId = m_originId;
            if (auto pinned = next.RequireOriginMesh(m_originMesh); !pinned) return pinned;
        }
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

    auto Session::PaintTiles(const Assets::PackView& pack, Assets::AssetId mesh,
                             std::span<const Tile> cells, bool erase) -> Result
    {
        if (Editing() || Path().IsEmpty()) return Error("Tile painting requires an open, idle scene");
        if (!erase && !pack.Mesh(mesh)) return Error("Choose a cooked mesh to paint");
        if (cells.size() > 4096) return Error("Tile stroke limit reached");
        constexpr std::string_view mark = "ngin.editor.tile";
        const auto key = [](Int32 x, Int32 y) { return UInt64(UInt32(x)) << 32 | UInt32(y); };
        Containers::FlatHashMap<UInt64, bool> pending;
        for (const auto& cell : cells)
        {
            if (std::abs(F64(cell.x)) > 1e6 || std::abs(F64(cell.y)) > 1e6) return Error("Tile outside the grid");
            pending.Insert(key(cell.x, cell.y), true);
        }
        Change change;
        change.selectionAfter = m_selected;
        const auto& objects = m_document.objects;
        for (UIntSize i = 0; i < objects.Size(); ++i)
        {
            const auto& item = objects[i];
            const auto p = item.local.Translation();
            if (item.parent || !item.mesh.value || p.Z() != 0 || p.X() != std::round(p.X()) ||
                p.Y() != std::round(p.Y()) || std::abs(p.X()) > 1e6 || std::abs(p.Y()) > 1e6) continue;
            auto* vacant = pending.GetPtr(key(Int32(p.X()), Int32(p.Y())));
            if (!vacant || !*vacant) continue;
            *vacant = false;
            // A brush must never replace a hand-placed sprite or delete a subtree.
            if (m_nodes[i].firstChild || m_nodes[i].prefab || item.Annotation(mark) != "true") continue;
            if (!erase && item.mesh == mesh) continue;
            change.removed.PushBack({i, item});
            if (erase)
            {
                if (m_selected == item.id) change.selectionAfter = 0;
                continue;
            }
            auto next = item;
            next.mesh = mesh;
            change.inserted.PushBack({i, std::move(next)});
        }
        auto cursor = m_nextId;
        if (!erase)
            for (const auto& cell : cells)
            {
                auto* vacant = pending.GetPtr(key(cell.x, cell.y));
                if (!*vacant) continue;
                *vacant = false;
                Scene::Object object{.id = AllocateId(cursor), .mesh = mesh};
                object.local.SetTranslation(Math::Vector3D{F64(cell.x), F64(cell.y), 0});
                if (auto result = object.SetName("Tile"); !result) return result;
                if (auto result = object.SetAnnotation(mark, "true"); !result) return result;
                change.inserted.PushBack({objects.Size() + change.inserted.Size() - change.removed.Size(), std::move(object)});
            }
        if (!change.removed.Size() && !change.inserted.Size()) return {};
        if (auto result = ChangeStructure(std::move(change)); !result) return result;
        m_nextId = cursor;
        return {};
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
