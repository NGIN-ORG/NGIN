#include "Workspace.hpp"

#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        namespace JSON = Serialization::JSON;
        namespace fs = std::filesystem;

        auto Object(JSON::ValueView value) -> JSON::ObjectView
        {
            const auto object = value.TryObject();
            if (!object) throw std::runtime_error("Expected a snapshot object");
            return *object;
        }

        auto Field(JSON::ObjectView object, std::string_view key) -> JSON::ValueView
        {
            const auto value = object.Find(key);
            if (!value) throw std::runtime_error(std::format("Snapshot is missing '{}'", key));
            return *value;
        }

        auto Array(JSON::ObjectView object, std::string_view key) -> JSON::ArrayView
        {
            const auto array = Field(object, key).TryArray();
            if (!array) throw std::runtime_error(std::format("Expected an array at '{}'", key));
            return *array;
        }

        auto String(JSON::ObjectView object, std::string_view key) -> std::string_view
        {
            const auto text = Field(object, key).TryString();
            if (!text || text->empty() || text->contains('\0'))
                throw std::runtime_error(std::format("Expected a non-empty string at '{}'", key));
            return *text;
        }

        auto Path(std::string_view text) -> fs::path
        {
            // NGIN.IO recognizes both separators on every platform. Apply
            // the same rule before checking relative path boundaries.
            auto utf8 = Text::UTF8FromBytes(text);
            for (auto& c : utf8)
                if (c == u8'\\') c = u8'/';
            return fs::path(utf8.View()).lexically_normal();
        }

        auto Snapshot(std::string_view json, std::string_view kind, UInt64 version) -> JSON::Document
        {
            auto document = JSON::Parse(json);
            if (!document)
                throw std::runtime_error(std::format("Snapshot JSON at byte {}: {}", document.error().location.offset,
                                                     document.error().message.CStr()));
            const auto root = Object(document->Root());
            const auto number = Field(root, "version");
            if (String(root, "kind") != kind || number.IsDouble() || number.TryUInt64() != version)
                throw std::runtime_error(std::format("Expected {} version {}", kind, version));
            if (String(root, "state") != "ready") throw std::runtime_error("Snapshot is not ready");
            return std::move(*document);
        }

        auto Contains(JSON::ArrayView array, std::string_view value) -> bool
        {
            for (const auto item : array)
            {
                const auto text = item.TryString();
                if (!text || text->empty()) throw std::runtime_error("Expected a non-empty snapshot list entry");
                if (*text == value) return true;
            }
            return false;
        }

        void SetOnce(fs::path& destination, fs::path path, std::string_view role)
        {
            if (!destination.empty()) throw std::runtime_error(std::format("Ambiguous {}", role));
            destination = std::move(path);
        }

        auto Matches(const Product& product, JSON::ObjectView identity) -> bool
        {
            // Workspace v2 IDs include the project system. Product v1 IDs do
            // not. Join using the CLI's canonical manifest and authored name.
            return String(identity, "artifactKind") == "Executable" && String(identity, "name") == product.name.View() &&
                   Path(String(identity, "manifest")) == product.manifest &&
                   Path(String(identity, "boundary")) == product.manifest.parent_path();
        }
    }

    static auto Discover(std::string_view json, const fs::path& preview) -> Products
    {
        const auto snapshot = Snapshot(json, "NGIN.EditorWorkspaceSnapshot", 2);
        Products products;
        for (const auto entry : Array(Object(snapshot.Root()), "workspaces"))
        {
            const auto workspace = Object(entry);
            // Only direct renderer dependencies identify a player. A tool
            // consuming both pipelines cannot choose one unambiguously.
            JSON::ArrayView twoD, threeD;
            for (const auto package : Array(workspace, "packages"))
            {
                const auto fields = Object(package);
                const auto name = String(fields, "name");
                if (name != "NGIN.Renderer.2D" && name != "NGIN.Renderer.3D") continue;
                auto& consumers = name == "NGIN.Renderer.2D" ? twoD : threeD;
                if (consumers.IsValid()) throw std::runtime_error(std::format("Ambiguous renderer package {}", name));
                consumers = Array(fields, "consumingProjectIds");
            }
            for (const auto project : Array(workspace, "projects"))
            {
                const auto fields = Object(project);
                if (String(fields, "projectSystem") != "Ngin" || String(fields, "artifactKind") != "Executable")
                    continue;
                const auto id = String(fields, "id");
                const bool flat = Contains(twoD, id), spatial = Contains(threeD, id);
                if (flat == spatial && (flat || preview.empty() || Path(String(fields, "manifest")) != preview)) continue;
                const auto capabilities = Array(fields, "capabilities");
                if (!Contains(capabilities, "Inspect") || !Contains(capabilities, "Stage")) continue;
                const auto manifest = Path(String(fields, "manifest"));
                if (!manifest.is_absolute() || manifest.parent_path() != Path(String(fields, "boundary")))
                    throw std::runtime_error("Invalid project boundary in workspace snapshot");
                for (const auto& other : products)
                    if (other.id.View() == id || other.manifest == manifest)
                        throw std::runtime_error("Duplicate scene project in workspace snapshot");
                products.PushBack({id, String(fields, "name"), manifest, flat ? Pipeline::TwoD : Pipeline::ThreeD});
            }
        }
        return products;
    }

    auto ReadWorkspace(std::string_view json) -> Products
    {
        return Discover(json, {});
    }

    static auto ResolveCookedScene(const Product& product, JSON::ObjectView root, const fs::path& output,
                                   const fs::path& selected) -> SceneFiles;

    auto ResolvePreview(std::string_view workspaceJson, std::string_view snapshotJson, const fs::path& scene,
                        const fs::path& pack, const fs::path& output, Pipeline expected) -> SceneFiles
    {
        const auto snapshot = Snapshot(snapshotJson, "NGIN.EditorProductSnapshot", 1);
        const auto root = Object(snapshot.Root());
        const auto identity = Object(Field(root, "product"));
        const auto projects = Discover(workspaceJson, Path(String(identity, "manifest")));
        const auto& project = ResolveProduct(projects, snapshotJson);
        if (project.pipeline != expected || !output.is_absolute() ||
            Field(Object(Field(root, "capabilities")), "fileRoles").TryBool() != true)
            throw std::runtime_error("Expected a matching preview pipeline, staged file roles and an absolute output");
        const auto boundary = project.manifest.parent_path();
        const auto selected = fs::absolute(scene).lexically_normal();
        fs::path authored;
        for (const auto item : Array(root, "fileRoles"))
        {
            const auto fields = Object(item);
            if (String(fields, "role") != "StageInput") continue;
            const auto text = String(fields, "path");
            if (!text.ends_with(".scene.json")) continue;
            const auto owner = Object(Field(fields, "provenance"));
            const auto path = Path(text);
            if (path.empty() || path.has_root_path() || *path.begin() == ".." ||
                Field(fields, "generated").TryBool() != false || String(fields, "kind") != "ProjectFile" ||
                String(owner, "kind") != "ProjectStage" || String(owner, "owner") != project.name.View())
                throw std::runtime_error("Invalid staged preview scene");
            if (boundary / path == selected) SetOnce(authored, boundary / path, "preview scene");
        }
        if (authored.empty())
            throw std::runtime_error("Preview scene does not match the project's Stage input");
        // A custom preview may also use the ordinary CookAssets action.
        // Recover its exact input list for artist reimport, retaining the
        // existing provider-owned path for previews without a staged pack.
        for (const auto item : Array(root, "fileRoles"))
        {
            const auto fields = Object(item);
            if (String(fields, "role") != "ActionOutput" || !String(fields, "path").ends_with(".ngap")) continue;
            const auto generated = (output / "actions" / Path(String(fields, "path"))).lexically_normal();
            if (generated != fs::absolute(pack).lexically_normal()) continue;
            auto resolved = ResolveCookedScene(project, root, output, authored);
            if (resolved.scene != authored || resolved.pack != fs::absolute(pack).lexically_normal())
                throw std::runtime_error("Preview inputs differ from the project's staged scene and pack");
            return resolved;
        }
        SceneFiles files{authored, pack};
        files.configuration = String(Object(Field(root, "context")), "configuration");
        files.manifest = project.manifest;
        files.output = output.lexically_normal();
        return files;
    }

    auto ResolveProduct(const Products& products, std::string_view snapshotJson) -> const Product&
    {
        const auto snapshot = Snapshot(snapshotJson, "NGIN.EditorProductSnapshot", 1);
        const auto identity = Object(Field(Object(snapshot.Root()), "product"));
        for (const auto& product : products)
            if (Matches(product, identity)) return product;
        throw std::runtime_error("No selectable workspace project matches the product snapshot");
    }

    auto ResolveScene(const Product& product, std::string_view snapshotJson, const std::filesystem::path& output)
        -> SceneFiles
    {
        const auto snapshot = Snapshot(snapshotJson, "NGIN.EditorProductSnapshot", 1);
        return ResolveCookedScene(product, Object(snapshot.Root()), output, {});
    }

    static auto ResolveCookedScene(const Product& product, JSON::ObjectView root, const fs::path& output,
                                   const fs::path& selected) -> SceneFiles
    {
        const auto identity = Object(Field(root, "product"));
        const auto boundary = product.manifest.parent_path();
        if (!Matches(product, identity))
            throw std::runtime_error("Product snapshot does not match the selected project");
        if (Field(Object(Field(root, "capabilities")), "fileRoles").TryBool() != true)
            throw std::runtime_error("Product snapshot lacks file roles");
        SceneFiles files;
        files.configuration = String(Object(Field(root, "context")), "configuration");
        fs::path action;
        JSON::ObjectView actionOwner;
        for (const auto item : Array(root, "fileRoles"))
        {
            const auto fields = Object(item);
            const auto role = String(fields, "role");
            if (role != "StageInput" && role != "ActionOutput") continue;
            const auto text = String(fields, "path");
            const bool pack = text.ends_with(".ngap");
            if (!pack && (role != "StageInput" || !text.ends_with(".scene.json"))) continue;
            const auto path = Path(text);
            const auto owner = Object(Field(fields, "provenance"));
            if (path.empty() || path.has_root_path() || String(owner, "owner") != product.name.View())
                throw std::runtime_error("Expected a project-relative file owned by the selected product");
            const bool generated = role == "ActionOutput";
            if (Field(fields, "generated").TryBool() != generated ||
                String(owner, "kind") != (generated ? "ActionSelection" : "ProjectStage") ||
                String(fields, "kind") != (generated ? "File" : "ProjectFile"))
                throw std::runtime_error("Unexpected scene or pack role provenance");
            if ((generated || !pack) && *path.begin() == "..")
                throw std::runtime_error("Scene or action path escapes its boundary");
            if (generated)
            {
                SetOnce(action, path, "cooked pack output");
                actionOwner = owner;
            }
            else if (pack) SetOnce(files.pack, (boundary / path).lexically_normal(), "staged pack");
            // Only an explicit preview resolves one of several staged scenes
            // sharing a cook. Ordinary workspace discovery requires a unique scene.
            else if (selected.empty() || boundary / path == selected)
                SetOnce(files.scene, (boundary / path).lexically_normal(), "authored scene");
        }
        if (files.scene.empty() || files.pack.empty() || action.empty())
            throw std::runtime_error("Expected one staged .scene.json, one staged .ngap and its action output");
        // StageInput is relative to the project, ActionOutput to the CLI
        // actions directory. Never substitute a similarly named stale pack.
        auto directory = files.pack;
        for (auto relative = action; !relative.empty(); relative = relative.parent_path())
            directory = directory.parent_path();
        if (directory.filename() != "actions" || directory / action != files.pack ||
            (!output.empty() && (fs::absolute(output) / "actions").lexically_normal() != directory))
            throw std::runtime_error("Build output and cooked pack do not match the project's Stage input");
        files.manifest = product.manifest;
        files.output = directory.parent_path();

        // A product can also compile shaders or run another generator. Only
        // use files selected by the exact declaration that produced the pack.
        // A snapshot lacking that association can still reload a cooked pack.
        if (!actionOwner.Find("document") || !actionOwner.Find("line") || !actionOwner.Find("column"))
            return files;
        const auto declaration = String(actionOwner, "document");
        const auto line = Field(actionOwner, "line").TryUInt64().value_or(0);
        const auto column = Field(actionOwner, "column").TryUInt64().value_or(0);
        if (!line || !column) return files;
        files.boundary = boundary;
        for (const auto item : Array(root, "fileRoles"))
        {
            const auto fields = Object(item);
            if (String(fields, "role") != "ActionInput") continue;
            const auto text = String(fields, "path");
            if (!text.ends_with(".asset.json")) continue;
            const auto owner = Object(Field(fields, "provenance"));
            if (String(owner, "document") != declaration || Field(owner, "line").TryUInt64() != line ||
                Field(owner, "column").TryUInt64() != column) continue;
            const auto path = Path(text);
            if (Field(fields, "generated").TryBool() != false || String(fields, "kind") != "File" ||
                String(owner, "kind") != "ActionSelection" || String(owner, "owner") != product.name.View() ||
                path.empty() || path.has_root_path() || *path.begin() == "..")
                throw std::runtime_error("Invalid asset source for the selected project");
            files.assetInputs.PushBack(path);
        }
        return files;
    }
}
