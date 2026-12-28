#include <NGIN/Editor/Session.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <NGIN/Serialization/JSON/JsonWriter.hpp>

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace NGIN::Editor
{
    namespace
    {
        using Error = Utilities::Unexpected<Text::String>;
        constexpr std::string_view LinkKey = "ngin.editor.prefab";

        // The runtime consumes ordinary scene instances. The editor keeps the
        // previous property values on the copy root for a three-way refresh.
        struct Link
        {
            Scene::Document base;
            Containers::Vector<UInt64> instances;
            Text::String project;

            auto Store(Scene::Object& root) const -> Session::Result
            {
                auto document = Scene::Serialize(base);
                if (!document) return Error(document.error());
                Text::String json("{\"base\":");
                json += *document;
                json += ",\"instances\":[";
                for (UIntSize i = 0; i < instances.Size(); ++i)
                {
                    if (i) json += ',';
                    char digits[24];
                    const auto end = std::to_chars(digits, digits + sizeof(digits), instances[i]).ptr;
                    json.Append(digits, end - digits);
                }
                json += ']';
                if (!project.View().empty())
                {
                    const auto name = Serialization::JSON::Writer::EscapeString(project.View());
                    if (!name) return Error(name.error().message);
                    json += ",\"project\":";
                    json += *name;
                }
                json += '}';
                return root.SetAnnotation(LinkKey, json.View());
            }

            auto Read(const Scene::Object& root) -> bool
            {
                const auto bytes = root.Annotation(LinkKey);
                const auto json = Serialization::JSON::Parse(bytes);
                if (!json) return false;
                const auto fields = json->Root().TryObject();
                if (!fields) return false;
                if (const auto key = fields->Find("project"))
                {
                    const auto name = key->TryString();
                    if (fields->Size() != 3 || !name || name->empty() || name->contains('\0')) return false;
                    project = Text::String(*name);
                }
                else if (fields->Size() != 2) return false;
                const auto ids = fields->Find("instances"), original = fields->Find("base");
                if (!ids || !ids->IsArray() || !original || !original->IsObject()) return false;
                const auto array = *ids->TryArray();
                if (array.Empty()) return false;
                const auto span = original->Span();
                auto parsed = Scene::Parse(bytes.substr(span.begin, span.Length()));
                if (!parsed || parsed->objects.Size() != array.Size()) return false;
                base = std::move(*parsed);
                Containers::FlatHashMap<UInt64, bool> used;
                // IDs in different documents occupy independent namespaces.
                if (project.View().empty()) for (const auto& source : base.objects) used.Insert(source.id, true);
                UIntSize roots{};
                for (auto item : array)
                {
                    const auto id = item.TryUInt64().value_or(0);
                    if (!id || used.Contains(id)) return false;
                    used.Insert(id, true);
                    if (!base.objects[instances.Size()].parent)
                    {
                        if (id != root.id) return false;
                        ++roots;
                    }
                    instances.PushBack(id);
                }
                return roots == 1;
            }
        };

        // Only the fields the editor can inherit need a baseline. Preserve
        // opaque annotations once on the ordinary copied object.
        auto Baseline(const Scene::Object& object, bool root) -> Scene::Object
        {
            Scene::Object state{.id = object.id, .parent = root ? 0 : object.parent, .mesh = object.mesh,
                                .local = object.local, .tint = object.tint};
            if (!object.Name().empty()) (void)state.SetName(object.Name());
            return state;
        }

        auto ExternalSource(const Session& target, const Session& source, std::string_view project) -> Session::Result
        {
            if (target.Path().IsEmpty() || source.Path().IsEmpty() || project.empty() || project.contains('\0'))
                return Error("Choose a named source project and an open destination scene");
            if (source.Path().View() == target.Path().View()) return Error("Use a linked copy within the same scene");
            if (source.Editing() || source.Dirty()) return Error("Save the source scene before linking");
            return {};
        }
    }

    auto Session::PrefabRoot(UInt64 id) const -> UInt64
    {
        while (id)
        {
            const auto* index = m_indices.GetPtr(id);
            if (!index) return 0;
            if (m_nodes[*index].prefab) return id;
            id = m_document.objects[*index].parent;
        }
        return 0;
    }

    auto Session::PrefabSource(UInt64 id) const -> UInt64
    {
        const auto root = PrefabRoot(id);
        Link link;
        if (!root || !link.Read(*Find(root))) return 0;
        for (const auto& source : link.base.objects)
            if (!source.parent && (!link.project.View().empty() || Find(source.id))) return source.id;
        return 0;
    }

    auto Session::PrefabProject(UInt64 id) const -> Text::String
    {
        const auto root = PrefabRoot(id);
        Link link;
        if (!root || !link.Read(*Find(root))) return {};
        return std::move(link.project);
    }

    void Session::ReservePrefabIds()
    {
        for (UIntSize i = 0; i < m_nodes.Size(); ++i)
        {
            if (!m_nodes[i].prefab) continue;
            Link link;
            if (!link.Read(m_document.objects[i])) continue;
            // Keep a deleted source from accidentally binding to a new object
            // after a save and reopen.
            if (link.project.View().empty()) for (const auto& obj : link.base.objects) m_issued[obj.id] = true;
            for (const auto id : link.instances) m_issued[id] = true;
        }
    }

    auto Session::InstantiateExternal(const Session& source, UInt64 id, std::string_view project,
                                      const Assets::PackView& pack) -> Result
    {
        if (auto result = ExternalSource(*this, source, project); !result) return result;
        return CopySubtree(true, source, id, project, &pack);
    }

    auto Session::CopySubtree(bool linked, const Session& from, UInt64 selected, std::string_view project,
                              const Assets::PackView* pack) -> Result
    {
        if (Editing() || !from.Find(selected)) return Error("Select an object to duplicate");
        if (linked && from.PrefabRoot(selected)) return Error("Select the original prefab source");
        const auto indices = from.Subtree(selected);
        Containers::FlatHashMap<UInt64, UInt64> copies;
        copies.Reserve(indices.Size());
        auto cursor = m_nextId;
        for (const auto index : indices)
            copies.Insert(from.m_document.objects[index].id, AllocateId(cursor));

        Change change;
        change.selectionAfter = copies.Get(selected);
        Link link;
        link.project = Text::String(project);
        UIntSize rootOffset{};
        for (const auto index : indices)
        {
            auto object = from.m_document.objects[index];
            const bool root = object.id == selected;
            if (pack && object.mesh.value && !pack->Mesh(object.mesh))
                return Error("The destination pack is missing a source mesh");
            if (from.m_nodes[index].prefab)
            {
                if (!linked)
                {
                    if (auto removed = object.SetAnnotation(LinkKey, {}); !removed) return removed;
                }
                else
                {
                    Link nested;
                    if (!nested.Read(object)) return Error("Repair or unlink the nested prefab before copying");
                    for (auto& id : nested.instances)
                    {
                        if (!copies.Contains(id) || from.PrefabRoot(id) == 0)
                            return Error("The nested prefab has missing or reparented members");
                        id = copies.Get(id);
                    }
                    if (nested.project.View().empty()) nested.project = link.project;
                    if (auto stored = nested.Store(object); !stored) return stored;
                }
            }
            if (linked)
            {
                if (root) rootOffset = change.inserted.Size();
                link.base.objects.PushBack(Baseline(object, root));
                link.instances.PushBack(copies.Get(object.id));
            }
            if (root)
            {
                if (!project.empty())
                {
                    object.parent = 0;
                    object.local = from.m_nodes[index].world;
                }
                if (!linked && !object.Name().empty())
                    if (auto named = object.SetName(std::format("{} Copy", object.Name())); !named) return named;
            }
            else object.parent = copies.Get(object.parent);
            object.id = copies.Get(object.id);
            change.inserted.PushBack({m_document.objects.Size() + change.inserted.Size(), std::move(object)});
        }
        if (linked)
            if (auto stored = link.Store(change.inserted[rootOffset].object); !stored) return stored;
        if (auto result = ChangeStructure(std::move(change)); !result) return result;
        m_nextId = cursor;
        return {};
    }

    auto Session::UnlinkPrefab() -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit first");
        const auto root = PrefabRoot(m_selected);
        if (!root) return Error("Select a prefab instance");
        auto object = *Find(root);
        if (auto removed = object.SetAnnotation(LinkKey, {}); !removed) return removed;
        return ReplaceObject(std::move(object));
    }

    auto Session::RefreshExternal(const Session& source, std::string_view project, const Assets::PackView& pack,
                                  bool revert) -> Result
    {
        if (auto result = ExternalSource(*this, source, project); !result) return result;
        return RefreshLink(source, project, &pack, revert);
    }

    auto Session::RefreshLink(const Session& from, std::string_view project, const Assets::PackView* pack,
                              bool revert) -> Result
    {
        if (Editing()) return Error("Commit or cancel the current edit first");
        const auto root = PrefabRoot(m_selected);
        if (!root) return Error("Select a prefab instance");
        Link link;
        if (!link.Read(*Find(root))) return Error("Invalid prefab link. Unlink to keep the current objects.");
        if (project != link.project.View()) return Error("Refresh requires the original source project");
        Containers::FlatHashMap<UInt64, UInt64> copies;
        for (UIntSize i = 0; i < link.instances.Size(); ++i)
            copies.Insert(link.base.objects[i].id, link.instances[i]);

        Change change;
        change.selectionAfter = m_selected;
        UIntSize rootOffset{};
        bool updated{};
        for (UIntSize i = 0; i < link.instances.Size(); ++i)
        {
            auto& base = link.base.objects[i];
            const auto* source = from.Find(base.id);
            const auto* instance = Find(link.instances[i]);
            if (!source || !instance || (!base.parent && from.PrefabRoot(source->id)))
                return Error("Prefab source or member is missing. Restore the hierarchy or unlink.");
            if (pack && source->mesh.value && !pack->Mesh(source->mesh))
                return Error("The destination pack is missing a source mesh");
            if (!base.parent)
            {
                rootOffset = i;
                if (from.Subtree(source->id).Size() != link.instances.Size())
                    return Error("The prefab source hierarchy changed. Restore it or create a new link.");
            }
            else if (source->parent != base.parent || instance->parent != copies.Get(base.parent))
                return Error("A prefab member was reparented. Restore its parent or unlink.");

            const auto index = m_indices.Get(instance->id);
            auto after = *instance;
            // The root placement is always local. Each other property can
            // diverge independently from the last inherited value.
            if (base.parent && (revert || after.local == base.local)) after.local = source->local;
            if (revert || after.mesh == base.mesh) after.mesh = source->mesh;
            if (revert || after.tint == base.tint) after.tint = source->tint;
            if ((revert || after.Name() == base.Name()) && after.Name() != source->Name())
                if (auto named = after.SetName(source->Name()); !named) return named;

            updated |= after.local != instance->local || after.mesh != instance->mesh ||
                       after.tint != instance->tint || after.Name() != instance->Name() ||
                       (base.parent && base.local != source->local) || base.mesh != source->mesh ||
                       base.tint != source->tint || base.Name() != source->Name();
            base = Baseline(*source, !base.parent);
            change.removed.PushBack({index, *instance});
            change.inserted.PushBack({index, std::move(after)});
        }
        if (!updated) return {};
        if (auto stored = link.Store(change.inserted[rootOffset].object); !stored) return stored;
        std::ranges::sort(change.removed, {}, &Slot::index);
        std::ranges::sort(change.inserted, {}, &Slot::index);
        return ChangeStructure(std::move(change));
    }
}
