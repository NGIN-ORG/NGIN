#include <NGIN/Graphics/DiagnosticLog.hpp>
#include <NGIN/Scene/LightFields.hpp>
#include <NGIN/Scene/PostProcessingFields.hpp>
#include "Commands.hpp"
#include "SceneInput.hpp"
#include "WorldCommands.hpp"
#include "Controller.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using namespace SceneInput;

        auto Matrix(const Math::AffineMatrix3D& matrix) -> std::string
        {
            std::string entries;
            for (UIntSize i = 0; i < 12; ++i) Append(entries, std::format("{}", matrix(i / 4, i % 4)));
            return "[" + entries + "]";
        }

        auto Properties(const Math::AffineMatrix3D& local, const Scene::Tint& tint) -> std::string
        {
            const auto& c = tint.channels;
            return std::format(R"("local":{},"tint":[{},{},{},{}])", Matrix(local), c[0], c[1], c[2], c[3]);
        }

        auto Identity(const Scene::Object& object) -> std::string
        {
            return std::format(R"("id":"{}","name":{},"mesh":"{}","parent":"{}")",
                               object.id, Quote(object.Name()), object.mesh.value, object.parent);
        }



        // Restrict uses to the selected cooked asset. Texture uses include
        // objects bound through a mesh's base color, normal or ORM texture.
        auto List(const Controller& app, const Arguments& args, bool uses) -> std::string
        {
            const auto& scene = app.Scene();
            const auto filterMesh = args.Find("mesh").has_value(), filterParent = args.Find("parent").has_value();
            const auto mesh = filterMesh ? Id(args, "mesh") : 0;
            const auto parent = filterParent ? Id(args, "parent") : 0;
            const auto asset = uses ? Assets::AssetId{Id(args)} : Assets::AssetId{};
            const bool texture = uses && scene.pack.Texture(asset).has_value();
            if (uses && !texture && !scene.pack.Mesh(asset)) throw Error("Unknown cooked asset");
            const Page page(args);
            UIntSize count{};
            std::string entries;
            for (const auto& row : scene.rows)
            {
                const auto& object = Object(scene.session, row.id);
                if (filterMesh && object.mesh.value != mesh) continue;
                if (filterParent && object.parent != parent) continue;
                if (texture)
                {
                    const auto m = scene.pack.Mesh(object.mesh);
                    if (!m || (m->texture != asset && m->material.normal != asset && m->material.orm != asset)) continue;
                }
                else if (uses && object.mesh != asset) continue;
                if (page.Contains(count++))
                    Append(entries, std::format(R"({{{},"depth":{},"children":{}}})", Identity(object), row.depth, row.branch));
                if (entries.size() > 128 * 1024) throw Error("Page too large. Request fewer objects");
            }
            return std::format(R"({{"objects":[{}],"total":{}}})", entries, count);
        }

        auto InspectObject(const Controller& app, const Arguments& args) -> std::string
        {
            const auto& doc = app.Document();
            const auto& object = Object(doc, Id(args));
            const auto parent = object.parent ? *doc.WorldTransform(object.parent) : Math::AffineMatrix3D{};
            const auto fields = Inspect(object.local);
            std::string values;
            for (UIntSize i = 0; i < (fields.matrix ? 12 : 9); ++i) Append(values, std::format("{}", fields.values[i]));
            const auto link = doc.PrefabRoot(object.id);
            return std::format(R"({{{},{},"world":{},"parentWorld":{},"matrix":{},"fields":[{}],)"
                               R"("prefab":{{"root":"{}","source":"{}","project":{}}},"tile":{}}})",
                               Identity(object), Properties(object.local, object.tint), Matrix(*doc.WorldTransform(object.id)),
                               Matrix(parent), fields.matrix, values, link, doc.PrefabSource(link),
                               Quote(doc.PrefabProject(link).View()), object.Annotation("ngin.editor.tile") == "true");
        }

        auto ListAssets(const Controller& app, const Arguments& args) -> std::string
        {
            const Page page(args);
            const auto& scene = app.Scene();
            std::string entries;
            for (UIntSize i = page.offset; i < scene.pack.Count() && page.Contains(i); ++i)
            {
                const auto id = *scene.pack.IdAt(i);
                if (const auto mesh = scene.pack.Mesh(id))
                {
                    const auto* count = scene.meshUses.GetPtr(id.value);
                    Append(entries, std::format(R"({{"id":"{}","type":"mesh","name":{},"revision":"{}","uses":{},)"
                                                R"("vertices":{},"triangles":{},"texture":"{}","normal":"{}","orm":"{}"}})",
                        id.value, Quote(scene.MeshName(id.value)), mesh->revision, count ? *count : 0, mesh->vertexCount,
                        mesh->indexCount / 3, mesh->texture.value, mesh->material.normal.value, mesh->material.orm.value));
                }
                else if (const auto texture = scene.pack.Texture(id))
                    Append(entries, std::format(R"({{"id":"{}","type":"texture","revision":"{}","width":{},"height":{}}})",
                        id.value, texture->revision, texture->width, texture->height));
            }
            return std::format(R"({{"assets":[{}],"total":{}}})", entries, scene.pack.Count());
        }

        void Translate(Math::AffineMatrix3D& local, const Arguments& args)
        {
            const auto space = args.Find("space") ? String(args, "space") : "parent";
            if (space != "local" && space != "parent") throw Error("Choose local or parent translation");
            const auto delta = Items(args, "translate", 3);
            if (delta.Size() != 3) throw Error("Translation requires three offsets in metres");
            for (UIntSize axis = 0; axis < 3; ++axis)
            {
                const auto distance = Number(delta[axis]);
                if (distance == 0) continue;
                if (space == "parent") local(axis, 3) += distance;
                else
                {
                    const auto length = std::hypot(local(0, axis), local(1, axis), local(2, axis));
                    if (!length || !std::isfinite(length)) throw Error("Cannot translate along a degenerate local axis");
                    for (UIntSize row = 0; row < 3; ++row)
                        local(row, 3) += distance * (local(row, axis) / length);
                }
            }
        }

        void EditPose(Pose& target, const Arguments& args)
        {
            const bool matrix = args.Find("local").has_value(), delta = args.Find("translate").has_value();
            const bool field = args.Find("field").has_value();
            if (int(matrix) + int(delta) + int(field) > 1) throw Error("Use one transform per edit");
            if (!matrix && !delta && !field && !args.Find("tint")) throw Error("Empty edit");
            if (!delta && args.Find("space")) throw Error("Space requires a translation");
            if (!field && (args.Find("matrix") || args.Find("value"))) throw Error("Expected a field index");
            if (matrix)
            {
                const auto local = Items(args, "local", 12);
                if (local.Size() != 12) throw Error("Local requires 12 row-major numbers");
                for (UIntSize i = 0; i < 12; ++i) target.local(i / 4, i % 4) = Number(local[i]);
            }
            else if (delta) Translate(target.local, args);
            else if (field)
            {
                const auto fields = Inspect(target.local, Flag(args, "matrix"));
                const auto next = Replace(target.local, fields, Integer(args, "field", 11), Number(Required(args, "value")));
                if (!next) throw Error(next.error().CStr());
                target.local = *next;
            }
            for (UIntSize i = 0; i < 12; ++i)
                if (!std::isfinite(target.local.Data()[i])) throw Error("Transform exceeds the numeric range");
            if (args.Find("tint"))
            {
                const auto tint = Items(args, "tint", 4);
                if (tint.Size() != 4) throw Error("Tint requires four RGBA channels");
                for (UIntSize i = 0; i < 4; ++i)
                {
                    const auto channel = Number(tint[i]);
                    if (channel < 0 || channel > 1) throw Error("Tint channels must be in [0, 1]");
                    target.tint.channels[i] = F32(channel);
                }
            }
        }

        auto CollectPoses(const Session& doc, const Arguments& args) -> std::vector<Pose>
        {
            std::vector<Pose> poses;
            for (const auto item : Items(args, "edits", 64))
            {
                const auto row = Item(item, {"id","local","translate","space","field","value","matrix","tint"});
                const auto id = Id(row);
                const auto match = std::ranges::find(poses, id, &Pose::id);
                if (match != poses.end()) EditPose(*match, row);
                else
                {
                    const auto& object = Object(doc, id);
                    poses.push_back({id, object.local, object.tint});
                    EditPose(poses.back(), row);
                }
            }
            return poses;
        }

        auto Diff(const Session& doc, const std::vector<Pose>& poses) -> std::string
        {
            std::string changes;
            for (const auto& pose : poses)
            {
                const auto& before = Object(doc, pose.id);
                if (before.local == pose.local && before.tint == pose.tint) continue;
                Append(changes, std::format(R"({{"id":"{}","before":{{{}}},"after":{{{}}}}})", pose.id,
                    Properties(before.local, before.tint), Properties(pose.local, pose.tint)));
            }
            return R"({"changes":[)" + changes + "]}";
        }



        auto Landscape(const Controller& app, const Arguments& args) -> std::string
        {
            const auto& land = app.Document().Document().landscape;
            const Page page(args);
            std::string trees, strokes;
            for (UIntSize i = page.offset; i < land.trees.Size() && page.Contains(i); ++i)
            {
                const auto& t = land.trees[i];
                Append(trees, std::format(R"({{"id":"{}","x":{},"z":{},"species":"{}","scale":{}}})",
                    t.id, t.x, t.z, Species[UIntSize(t.species)], t.scale));
            }
            for (UIntSize i = page.offset; i < land.strokes.Size() && page.Contains(i); ++i)
            {
                const auto& s = land.strokes[i];
                Append(strokes, std::format(R"({{"x":{},"z":{},"radius":{},"raise":{},"cover":{},"exclude":{},"biome":"{}"}})",
                    s.x, s.z, s.radius, s.raise, s.cover, s.exclude, Biomes[UIntSize(s.biome)]));
            }
            const auto bounds = land.world.id ? R"("treeMinXZ":[-1536,-2560],"treeMaxExclusiveXZ":[1536,2560])" :
                                               R"("treeMin":-512,"treeMaxExclusive":512)";
            return std::format(R"({{"wind":{},"trees":[{}],"treeCount":{},"strokes":[{}],"strokeCount":{},)"
                R"("capabilities":{{"paintAndTrees":{},"streamHalfExtent":[{},{}],{},"treesPer16m":8}}}})",
                land.wind, trees, land.trees.Size(), strokes, land.strokes.Size(),
                app.landscapeSupported && !app.camera.orthographic, app.streamExtent[0], app.streamExtent[1], bounds);
        }

        auto CameraKeys(const Controller& app, const Arguments& args) -> std::string
        {
            const auto& keys = app.Document().Document().landscape.camera;
            const Page page(args);
            std::string entries;
            for (UIntSize i = page.offset; i < keys.Size() && page.Contains(i); ++i)
            {
                const auto& k = keys[i];
                Append(entries, std::format(R"({{"tick":{},"x":{},"y":{},"z":{},"yaw":{},"pitch":{},"fov":{}}})",
                    k.tick, k.x, k.y, k.z, k.yaw, k.pitch, k.fov));
            }
            return std::format(R"({{"keys":[{}],"total":{},"tick":{},"running":{}}})",
                entries, keys.Size(), app.land.tick, app.land.running);
        }

        void Paint(Scene::Landscape& land, const Arguments& args)
        {
            for (const auto item : Items(args, "strokes", 4096))
            {
                const auto row = Item(item, {"x","z","radius","raise","cover","exclude","biome"});
                Scene::Stroke stroke;
                stroke.x = Scalar(row, "x", -1e6, 1e6);
                stroke.z = Scalar(row, "z", -1e6, 1e6);
                stroke.radius = Scalar(row, "radius", .05, 4096);
                if (row.Find("raise")) stroke.raise = Scalar(row, "raise", -8, 8);
                if (row.Find("cover")) stroke.cover = Scalar(row, "cover", 0, 2);
                if (row.Find("biome")) stroke.biome = Scene::Biome(Choice(Biomes, String(row, "biome")));
                stroke.exclude = Flag(row, "exclude");
                land.strokes.PushBack(stroke);
            }
        }

        void Tree(Scene::Landscape& land, const Arguments& args, bool remove)
        {
            const auto id = Id(args);
            auto& trees = land.trees;
            const auto at = std::ranges::find(trees, id, &Scene::TreePlacement::id);
            if (remove)
            {
                if (at == trees.end()) throw Error("Unknown planted tree");
                trees.Erase(UIntSize(at - trees.begin()));
                return;
            }
            Scene::TreePlacement next{id};
            if (at != trees.end()) next = *at;
            next.x = Scalar(args, "x", land.world.id ? -1536 : -512, land.world.id ? 1536 : 512);
            next.z = Scalar(args, "z", land.world.id ? -2560 : -512, land.world.id ? 2560 : 512);
            for (auto& pin : land.world.protections)
                if (!pin.fixed && pin.id == id) { pin.x = next.x; pin.z = next.z; }
            if (args.Find("species")) next.species = Scene::Tree(Choice(Species, String(args, "species")));
            if (args.Find("scale")) next.scale = Scalar(args, "scale", .25, 2.5);
            if (at == trees.end()) trees.PushBack(next);
            else *at = next;
        }

        void Key(Scene::Landscape& land, const Arguments& args, bool remove)
        {
            const auto tick = Integer(args, "tick", 5184000);
            auto& keys = land.camera;
            const auto at = std::ranges::lower_bound(keys, tick, {}, &Scene::CameraKey::tick);
            const auto exists = at != keys.end() && at->tick == tick;
            if (remove)
            {
                if (!exists) throw Error("No camera key at that tick");
                keys.Erase(UIntSize(at - keys.begin()));
                return;
            }
            Scene::CameraKey next{tick, Scalar(args, "x", -1e6, 1e6), Scalar(args, "y", -1e6, 1e6),
                Scalar(args, "z", -1e6, 1e6), Scalar(args, "yaw", -1e6, 1e6), Scalar(args, "pitch", -1.52, 1.52),
                Scalar(args, "fov", .1, 3)};
            if (exists) *at = next;
            else
            {
                keys.PushBack(next);
                std::ranges::sort(keys, {}, &Scene::CameraKey::tick);
            }
        }

        auto Tiles(const Arguments& args) -> std::vector<Session::Tile>
        {
            const auto coordinate = [](JSON::ValueView value) -> Int32 {
                const auto n = value.TryInt64();
                if (!n || *n < -1000000 || *n > 1000000) throw Error("Tile coordinates must be integers within the grid");
                return Int32(*n);
            };
            std::vector<Session::Tile> cells;
            for (const auto item : Items(args, "cells", 4096))
            {
                const auto pair = item.TryArray();
                if (!pair || pair->Size() != 2) throw Error("Expected [x, y] grid cells");
                cells.push_back({coordinate((*pair)[0]), coordinate((*pair)[1])});
            }
            return cells;
        }

        auto ResolveSourceFile(const std::filesystem::path& path, const std::filesystem::path& root) -> std::filesystem::path
        {
            namespace fs = std::filesystem;
            const auto resolved = fs::canonical(path);
            const auto relative = resolved.lexically_relative(fs::canonical(root.empty() ? fs::absolute(path).parent_path() : root));
            if (relative.empty() || *relative.begin() == ".." || !fs::is_regular_file(resolved))
                throw Error("Source file outside project");
            return resolved;
        }

        auto Prefab(const Controller& app, Session& doc, const Arguments& args, Action action) -> Session::Result
        {
            if (action == Action::Unlink) return doc.UnlinkPrefab();
            const auto insert = action == Action::Instantiate;
            const auto revert = action == Action::RevertLink;
            const auto project = insert ? std::string(args.Find("project") ? String(args, "project") : "") :
                std::string(doc.PrefabProject(doc.Selected()).View());
            if (project.empty()) return insert ? doc.InstantiatePrefab() : doc.RefreshPrefab(revert);

            // The project name is an opaque key. An annotation or request must
            // never supply a path to the loader.
            const auto src = std::ranges::find(app.sources, project, &Source::name);
            if (src == app.sources.end() || std::ranges::count(app.sources, project, &Source::name) != 1 ||
                UIntSize(src - app.sources.begin()) == app.active)
                throw Error("Expected one other workspace project");
            try
            {
                auto checked = *src;
                const auto& files = src->files;
                const auto boundary = files.boundary.empty() ? files.manifest.parent_path() : files.boundary;
                checked.files.scene = ResolveSourceFile(files.scene, boundary);
                checked.files.pack = ResolveSourceFile(files.pack, files.output);
                const OpenScene source(checked);
                const auto& pack = app.Scene().pack;
                return insert ? doc.InstantiateExternal(source.session, Id(args), project, pack) :
                                doc.RefreshExternal(source.session, project, pack, revert);
            }
            catch (const std::exception&) { throw Error("Could not read the prefab source project"); }
        }

        auto Name(const Arguments& args) -> std::string_view
        {
            const auto name = String(args, "name");
            if (name.size() > 1024 || name.contains('\0')) throw Error("Expected a name of at most 1024 UTF-8 bytes");
            return name;
        }

        auto ThreeD(const Controller& app) -> std::string
        {
            return app.camera.orthographic ? "Requires a 3D scene" : "";
        }

        auto DescribePost(const Controller& app) -> std::string
        {
            const auto json = Scene::SerializePostProcessing(app.Document().Document().postProcessing);
            if (!json) throw Error(json.error().CStr());
            return std::string(json->View());
        }

        auto TwoD(const Controller& app) -> std::string
        {
            return app.camera.orthographic ? "" : "Requires a 2D scene";
        }
    }

    class SceneCommands
    {
    public:
        static auto Publish(Controller& app, Session::Result result) -> std::string
        {
            Require(std::move(result));
            app.Apply({});
            app.Reflow();
            return std::format(R"({{"selected":"{}"}})", app.Document().Selected());
        }

        static auto ApplyRendering(Controller& app, bool reset) -> std::string
        {
            std::optional<Scene::RenderProfile> profile;
            if (!reset)
                profile = Scene::RenderProfile{
                    std::string(PreviewIndirectNames[unsigned(app.previewRendering.indirect)]),
                    std::string(PreviewSamplingNames[unsigned(app.previewRendering.aa)]),
                    app.previewRendering.fixedResolution, app.previewRendering.shadowSize,
                    app.previewRendering.shadowBudget,
                    app.previewRendering.indirect == PreviewIndirect::Surface
                        ? app.previewRendering.surface : Scene::SurfaceQuality{}};
            return Publish(app, app.m_scene->session.SetRendering(profile));
        }

        static auto Post(Controller& app, const Arguments& args, bool reset) -> std::string
        {
            auto& doc = app.m_scene->session;
            Scene::PostProcessing settings;
            if (!reset)
            {
                settings = doc.Document().postProcessing;
                if (args.Find("tone"))
                {
                    const auto tone = std::ranges::find(Scene::ToneNames, String(args, "tone"));
                    if (tone == Scene::ToneNames.end()) throw Error("Unknown tone mapper");
                    settings.tone = Scene::ToneMapper(tone - Scene::ToneNames.begin());
                }
                if (args.Find("automatic")) settings.automatic = Flag(args, "automatic");
                if (args.Find("centerWeighted")) settings.centerWeighted = Flag(args, "centerWeighted");
                for (const auto& field : Scene::PostFields)
                    if (args.Find(field.key))
                        settings.*(field.member) = Scalar(args, field.key, field.low, field.high);
                if (settings.minEV > settings.maxEV) throw Error("minEV must not exceed maxEV");
                if (settings.highPercent - settings.lowPercent < 1) throw Error("Metering requires at least one percentile");
            }
            Publish(app, doc.SetPostProcessing(settings));
            return DescribePost(app);
        }

        static auto Lights(Controller& app, const Arguments& args) -> std::string
        {
            const auto& lights = app.Document().Document().lights;
            const Page page(args);
            std::string entries;
            for (UIntSize i = 0; i < lights.Size(); ++i)
                if (page.Contains(i)) Append(entries, Scene::SerializeLight(lights[i]));
            return std::format(R"({{"total":{},"lights":[{}]}})", lights.Size(), entries);
        }

        static auto SetLight(Controller& app, const Arguments& args, bool remove) -> std::string
        {
            auto& doc = app.m_scene->session;
            auto lights = doc.Document().lights;
            const auto id = unsigned(Integer(args, "id", 65535));
            const auto found = std::ranges::find(lights, id, &Scene::Light::id);
            if (remove)
            {
                if (found == lights.end()) throw Error("Unknown light ID");
                lights.Erase(found - lights.begin());
                return Publish(app, doc.SetLights(std::move(lights)));
            }
            auto light = found == lights.end() ? Scene::Light{} : *found;
            if (!Scene::ReadLight(args, light)) throw Error("Invalid light fields, direction, radius or cone angles");
            if (found != lights.end()) *found = light;
            else
            {
                if (lights.Size() == Scene::MaxLights) throw Error("Scene already contains 512 lights");
                lights.PushBack(light);
            }
            Require(doc.SetLights(std::move(lights)));
            app.lighting.selected = id;
            Publish(app, {});
            return Scene::SerializeLight(light);
        }

        static auto Circuit(Controller& app, const Arguments& args) -> std::string
        {
            auto& doc = app.m_scene->session;
            auto lights = doc.Document().lights;
            const auto circuit = Integer(args, "circuit", 65535);
            const auto enabled = Flag(args, "enabled");
            unsigned members{};
            for (auto& light : lights)
                if (light.circuit == circuit)
                {
                    light.enabled = enabled;
                    ++members;
                }
            if (!members) throw Error("Unknown light circuit");
            Publish(app, doc.SetLights(std::move(lights)));
            return std::format(R"({{"circuit":{},"enabled":{},"members":{}}})", circuit, enabled, members);
        }

        static auto ToggleDoor(Controller& app, const Arguments& args) -> std::string
        {
            auto& doc = app.m_scene->session;
            const auto* object = args.Find("id") ? &Object(doc, Id(args)) : SingleDoor(doc.Document());
            if (!object || !DoorLift(*object)) throw Error("Select an object with a positive doorLift annotation");
            Pose pose{object->id, object->local, object->tint};
            const auto lift = DoorLift(*object);
            pose.local(1,3) = pose.local(1,3) < lift * .5f ? lift : 0;
            Require(doc.PreviewPoses({&pose, 1}));
            Publish(app, doc.Commit());
            return std::format(R"({{"id":"{}","height":{}}})", pose.id, pose.local(1,3));
        }

        static auto Select(Controller& app, const Arguments& args) -> std::string
        {
            const auto id = Id(args);
            if (id) (void)Object(app.Document(), id);
            if (app.Document().Editing()) throw Error("Finish the current edit before selecting");
            app.Select(id, Flag(args, "extend"));
            return std::format(R"({{"selected":"{}"}})", app.Document().Selected());
        }

        static auto Edit(Controller& app, const Arguments& args, bool commit) -> std::string
        {
            auto& doc = app.m_scene->session;
            const auto poses = CollectPoses(doc, args);
            const auto diff = Diff(doc, poses);
            Require(doc.PreviewPoses(poses));
            Publish(app, commit ? doc.Commit() : Session::Result{});
            return diff;
        }

        static auto Finish(Controller& app, bool commit) -> std::string
        {
            auto& doc = app.m_scene->session;
            return Publish(app, commit ? doc.Commit() : doc.Cancel());
        }

        static auto Create(Controller& app, const Arguments& args) -> std::string
        {
            auto& doc = app.m_scene->session;
            const auto parent = args.Find("parent") ? Id(args, "parent") : 0;
            const auto name = Name(args);
            Math::AffineMatrix3D local{};
            if (args.Find("x") || args.Find("y") || args.Find("z"))
            {
                if (parent || !args.Find("mesh")) throw Error("Placement needs an unparented mesh");
                const auto x = Scalar(args, "x", -1e6, 1e6), z = Scalar(args, "z", -1e6, 1e6);
                if (app.streamExtent[0] && (std::abs(x) > app.streamExtent[0] || std::abs(z) > app.streamExtent[1]))
                    throw Error("Placement outside the streamed landscape");
                const auto y = args.Find("y") ? Scalar(args, "y", -1e6, 1e6) : app.Ground(x, z);
                local.SetTranslation(Math::Vector3D{x,y,z});
            }
            if (!args.Find("mesh")) return Publish(app, doc.Create(name, parent));
            const auto mesh = Id(args, "mesh");
            auto result = Publish(app, doc.CreateMesh(app.Scene().pack, {mesh}, name, parent, local));
            Graphics::DiagnosticLog::Current().Record("asset", Log::LogLevel::Info, std::format("Placed mesh {}", mesh));
            return result;
        }

        static auto Change(Controller& app, const Arguments& args, Action action) -> std::string
        {
            auto& doc = app.m_scene->session;
            const auto before = doc.Selected(), revision = doc.Revision();
            const auto external = action == Action::Instantiate && args.Find("project") && !String(args, "project").empty();
            if (!external) Require(doc.Select(Id(args)));
            // Selection is a transient input to the existing hierarchy commands.
            // A rejected or no-op command must not change the active inspector.
            try
            {
                switch (action)
                {
                case Action::Duplicate: Require(doc.Duplicate()); break;
                case Action::Delete: Require(doc.Delete()); break;
                case Action::Rename: Require(doc.Rename(Name(args))); break;
                case Action::Parent: Require(doc.Reparent(Id(args, "parent"))); break;
                case Action::Assign: Require(doc.SetMesh({Id(args, "mesh")}, app.Scene().pack)); break;
                default: Require(Prefab(app, doc, args, action)); break;
                }
            }
            catch (...)
            {
                (void)doc.Select(before);
                throw;
            }
            if (doc.Revision() == revision) Require(doc.Select(before));
            return Publish(app, {});
        }

        static auto PaintTiles(Controller& app, const Arguments& args, bool erase) -> std::string
        {
            const auto cells = Tiles(args);
            const Assets::AssetId mesh{erase ? 0 : Id(args, "mesh")};
            return Publish(app, app.m_scene->session.PaintTiles(app.Scene().pack, mesh, cells, erase));
        }

        static auto World(Controller& app, const Arguments& args, bool commit) -> std::string
        {
            auto& doc = app.m_scene->session;
            auto next = doc.Document().landscape;
            auto diff = LandscapeEdits::Stage(app, args, next);
            Require(doc.PreviewLandscape(std::move(next)));
            app.land.running = false;
            Publish(app, commit ? doc.Commit() : Session::Result{});
            return diff;
        }

        static auto Surface(Controller& app, const Arguments& args, auto update) -> std::string
        {
            auto& doc = app.m_scene->session;
            auto next = doc.Document().landscape;
            const auto first = next.strokes.Size();
            update(next, args);
            if (app.streamExtent[0])
                for (auto i = first; i < next.strokes.Size(); ++i)
                    if (std::abs(next.strokes[i].x) > app.streamExtent[0] || std::abs(next.strokes[i].z) > app.streamExtent[1])
                        throw Error("Brush center outside the streamed landscape");
            Require(doc.SetLandscape(std::move(next)));
            app.land.running = false;
            app.land.tick = std::min(app.land.tick, app.TrackLength());
            return Publish(app, {});
        }
    };

    void RegisterSceneCommands(CommandRegistry& registry)
    {
        const auto add = [&](Command command) {
            if (!registry.Add(std::move(command))) throw Error("Duplicate scene command");
        };
        const Parameter id{"id", Kind::Id, "Object ID", true};
        const Parameter mesh{"mesh", Kind::Id, "Cooked mesh ID", true};
        const Parameter name{"name", Kind::String, "Name up to 1024 UTF-8 bytes", true};
        const Parameter offset{"offset", Kind::Integer, "First result, starting at 0"};
        const Parameter limit{"limit", Kind::Integer, "Page size from 1 to 100, default 50"};
        const Parameter edits{"edits", Kind::Array,
            "1 to 64 ordered objects with id (decimal string) and optional tint (linear RGBA in [0,1]). "
            "Choose at most one transform per entry. Use local (12 row-major numbers), "
            "translate ([x,y,z] metres with space parent by default or local for normalized local axes), "
            "or field (zero-based inspector index) with value and optional matrix boolean.", true,
            R"({"type":"object","required":["id"],"additionalProperties":false,"properties":{)"
            R"("id":{"type":"string","pattern":"^(0|[1-9][0-9]{0,19})$"},)"
            R"("local":{"type":"array","minItems":12,"maxItems":12,"items":{"type":"number"}},)"
            R"("translate":{"type":"array","minItems":3,"maxItems":3,"items":{"type":"number"}},)"
            R"("space":{"type":"string","enum":["parent","local"]},)"
            R"("field":{"type":"integer","minimum":0,"maximum":11},"value":{"type":"number"},"matrix":{"type":"boolean"},)"
            R"("tint":{"type":"array","minItems":4,"maxItems":4,"items":{"type":"number","minimum":0,"maximum":1}}}})", 1, 64};

        const Parameter lightId{"id",Kind::Integer,"Light ID in [1,65535]",true};
        const auto vector = [](std::string key, std::string description) {
            return Parameter{std::move(key), Kind::Array, std::move(description), false, R"({"type":"number"})", 3, 3};
        };
        add({.id="scene.lights", .label="Browse lights", .description="Page through point and spot lights in authoring order.",
             .parameters={offset,limit}, .run=SceneCommands::Lights, .disabled=ThreeD});
        add({.id="inspector.selectLight", .label="Select light", .access=Access::Edit, .parameters={lightId},
             .run=[](Controller& app, const Arguments& args) {
                 const auto id = unsigned(Integer(args, "id", 65535));
                 const auto& lights = app.Document().Document().lights;
                 if (std::ranges::find(lights, id, &Scene::Light::id) == lights.end()) throw Error("Unknown light ID");
                 app.lighting.selected = id;
                 app.Reflow();
                 return std::format(R"({{"id":{}}})", id);
             }, .disabled=ThreeD});
        add({.id="scene.setLight", .label="Create or edit light",
             .description="Patch an existing light or add one with defaults. Radius cannot exceed range. Keep inner < outer.",
             .access=Access::Edit, .parameters={lightId,{"circuit", Kind::Integer,"Circuit in [0,65535]"},
                {"enabled",Kind::Boolean,"Switch this light on or off"},{"spot",Kind::Boolean,"Spot if true, point otherwise"},
                {"shadow",Kind::Boolean,"Request a shadow map"},
                vector("position","World XYZ in metres"),vector("color","Linear RGB, each in [0,16]"),
                vector("direction","Nonzero world XYZ axis pointing away from the source"),
                {"intensity",Kind::Number,"Linear intensity in [0,65504]"},{"range",Kind::Number,"Cutoff in [0.001,65504] m"},
                {"radius",Kind::Number,"Source radius in [0,range] m"},{"inner",Kind::Number,"Inner half angle in [0,outer) degrees"},
                {"outer",Kind::Number,"Outer half angle in (inner,90) degrees"}},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::SetLight(app,args,false); }, .disabled=ThreeD});
        add({.id="scene.removeLight", .label="Remove light", .access=Access::Destructive, .parameters={lightId},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::SetLight(app,args,true); }, .disabled=ThreeD});
        add({.id="scene.setCircuit", .label="Switch a circuit", .description="Set every light in a circuit in one undo step.",
             .access=Access::Edit, .parameters={{"circuit",Kind::Integer,"Circuit in [0,65535]",true},
                {"enabled",Kind::Boolean,"New switch state for all members",true}}, .run=SceneCommands::Circuit, .disabled=ThreeD});
        add({.id="scene.toggleDoor", .label="Toggle lift door", .description="Switch local Y between zero and the authored doorLift.",
             .access=Access::Edit, .parameters={{"id",Kind::Id,"Object ID, optional for scenes with one lift door"}},
             .run=SceneCommands::ToggleDoor, .disabled=ThreeD});

        std::vector<Parameter> post{
            {"tone", Kind::String, "classic, interior, agx, aces2 or neutral"},
            {"automatic", Kind::Boolean, "Enable automatic eye adaptation"},
            {"centerWeighted", Kind::Boolean, "Favor the center of the image when metering"}};
        for (const auto& field : Scene::PostFields)
            post.push_back({std::string(field.key), Kind::Number,
                            std::format("{} in [{}, {}]", field.description, field.low, field.high)});
        for (bool reset : {false, true})
            add({.id=reset ? "scene.resetRendering" : "scene.applyRendering",
                 .label=reset ? "Restore project rendering defaults" : "Apply rendering to scene",
                 .description="Change this scene's indirect lighting, shadows and antialiasing in one undo step.",
                 .access=Access::Edit,
                 .run=[=](Controller& app, const Arguments&) { return SceneCommands::ApplyRendering(app, reset); },
                 .disabled=[](const Controller& app) -> std::string {
                     if (!app.previewLit || !app.supportsRendering) return "Select a compatible lit preview";
                     return app.Playing() ? "Stop play first" : "";
                 }});
        add({.id="scene.postProcessing", .label="Inspect scene post processing",
             .description="Read the authored scene settings without transient preview overrides.",
             .run=[](Controller& app, const Arguments&) { return DescribePost(app); }, .disabled=ThreeD});
        add({.id="scene.setPostProcessing", .label="Adjust scene post processing",
             .description="Set one or more fields in a single undo step. Keep minEV <= maxEV and highPercent >= lowPercent + 1.",
             .access=Access::Edit, .parameters=std::move(post),
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::Post(app, args, false); },
             .disabled=ThreeD, .minimumArguments=1});
        add({.id="scene.resetPostProcessing", .label="Reset scene post processing",
             .description="Restore the default scene settings in one undo step.", .access=Access::Edit,
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::Post(app, args, true); }, .disabled=ThreeD});
        add({.id="scene.list", .label="Browse objects", .description="Page through the full hierarchy by mesh or parent.",
             .parameters={{"mesh",Kind::Id,"Filter by mesh ID, 0 for groups"}, {"parent",Kind::Id,"Parent ID, 0 for roots"}, offset, limit},
             .run=[](Controller& app, const Arguments& args) { return List(app, args, false); }});
        add({.id="scene.inspect", .label="Inspect object",
             .description="Read local, world and parent matrices, tint and links. Fields are XYZ metres, then XYZ degrees and scale or nine row-major basis values in matrix mode.",
             .parameters={id}, .run=InspectObject});
        add({.id="assets.list", .label="Browse assets", .description="List cooked textures and meshes, their revision and dependencies.",
             .parameters={offset,limit}, .run=ListAssets});
        add({.id="assets.uses", .label="Find asset uses", .description="Find objects using a cooked mesh or texture.",
             .parameters={{"id",Kind::Id,"Asset ID",true},offset,limit},
             .run=[](Controller& app, const Arguments& args) { return List(app, args, true); }});
        add({.id="scene.select", .label="Select object", .description="Select by object ID or clear with 0.", .access=Access::Edit,
             .parameters={id,{"extend",Kind::Boolean,"Toggle in the current selection"}}, .run=SceneCommands::Select});
        add({.id="scene.edit.preview", .label="Preview transforms and colors",
             .description="Stage one reversible set of explicit object edits and return the before and after values.",
             .access=Access::Edit, .parameters={edits},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::Edit(app, args, false); }});
        add({.id="scene.edit.apply", .label="Apply transforms and colors",
             .description="Validate all edits in order and commit them as one undo step.", .access=Access::Edit, .parameters={edits},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::Edit(app, args, true); }});
        add({.id="scene.edit.commit", .label="Commit preview", .description="Keep the pending edits as one undo step.",
             .access=Access::Edit, .run=[](Controller& app, const Arguments&) { return SceneCommands::Finish(app, true); }});
        add({.id="scene.edit.cancel", .label="Cancel preview", .description="Restore the original poses without changing undo history.",
             .access=Access::Edit, .run=[](Controller& app, const Arguments&) { return SceneCommands::Finish(app, false); }});

        add({.id="scene.create", .label="Create object", .description="Add an object and select it.", .access=Access::Edit,
             .parameters={name,{"parent",Kind::Id,"Parent ID, default 0"},{"mesh",Kind::Id,"Cooked mesh ID, omit for a group"},
                 {"x",Kind::Number,"Place a root mesh at world X and Z"},{"z",Kind::Number,"World Z"},
                 {"y",Kind::Number,"Optional height. Defaults to terrain"}},
             .run=SceneCommands::Create});
        const auto change = [&](std::string key, std::string label, std::string description, Action action,
                                std::vector<Parameter> params, Access access = Access::Edit) {
            add({.id=std::move(key), .label=std::move(label), .description=std::move(description), .access=access,
                 .parameters=std::move(params),
                 .run=[action](Controller& app, const Arguments& args) { return SceneCommands::Change(app, args, action); }});
        };
        change("scene.rename", "Rename object", "Change an object's name.", Action::Rename, {id,name});
        change("scene.reparent", "Reparent object", "Keep the world transform when changing parent.",
               Action::Parent, {id,{"parent",Kind::Id,"New parent ID, 0 detaches",true}});
        change("scene.duplicate", "Duplicate subtree", "Copy a subtree with fresh IDs.", Action::Duplicate, {id});
        change("scene.delete", "Delete subtree", "Remove an object and all descendants.", Action::Delete, {id}, Access::Destructive);
        change("scene.mesh", "Assign mesh", "Bind a cooked mesh or clear the binding with 0.", Action::Assign, {id,mesh});
        change("scene.prefab.instantiate", "Create linked copy", "Instantiate a local object or a saved workspace source.",
               Action::Instantiate, {id,{"project",Kind::String,"Workspace project name, omit for this document"}});
        change("scene.prefab.refresh", "Refresh instance", "Inherit source changes while preserving overrides.", Action::RefreshLink, {id});
        change("scene.prefab.revert", "Revert overrides", "Restore source properties while retaining root placement.",
               Action::RevertLink, {id}, Access::Destructive);
        change("scene.prefab.unlink", "Unlink instance", "End inheritance and keep current values.", Action::Unlink, {id});

        const Parameter cells{"cells",Kind::Array,"1 to 4096 [x,y] pairs on the integer grid within ±1000000",true,
            R"({"type":"array","minItems":2,"maxItems":2,"items":{"type":"integer","minimum":-1000000,"maximum":1000000}})",
            1, 4096};
        add({.id="scene.tiles.paint", .label="Paint tiles", .description="Paint unit cells as one stroke. Hand-placed objects are protected.",
             .access=Access::Edit, .parameters={mesh,cells},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::PaintTiles(app, args, false); }, .disabled=TwoD});
        add({.id="scene.tiles.erase", .label="Erase tiles", .description="Erase only brush-created tiles.",
             .access=Access::Destructive, .parameters={cells},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::PaintTiles(app, args, true); }, .disabled=TwoD});

        add({.id="scene.landscape.inspect", .label="Inspect world recipe",
             .description="Read world identity, terrain, routes, habitats and retained sites in metres. Pages apply to each layer.",
             .parameters={offset,limit}, .run=LandscapeEdits::Inspect});
        add({.id="scene.landscape.explain", .label="Why here?",
             .description="Sample an explicit point in the current world, including a pending remote preview.",
             .parameters={{"x",Kind::Number,"World X in metres",true},{"z",Kind::Number,"World Z in metres",true}},
             .run=LandscapeEdits::Explain});
        add({.id="scene.landscape.preview", .label="Preview world changes",
             .description="Validate ordered edits as one reversible draft. Use landscape.diff and commit or cancel within 60 seconds.",
             .access=Access::Edit, .parameters={LandscapeEdits::Input()},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::World(app, args, false); }, .disabled=ThreeD});
        add({.id="scene.landscape.apply", .label="Apply world changes",
             .description="Validate and apply an ordered world recipe batch as one undoable edit.",
             .access=Access::Edit, .parameters={LandscapeEdits::Input()},
             .run=[](Controller& app, const Arguments& args) { return SceneCommands::World(app, args, true); }, .disabled=ThreeD});
        add({.id="scene.landscape.commit", .label="Keep world preview", .description="Commit the owned landscape draft as one undo step.",
             .access=Access::Edit, .run=[](Controller& app, const Arguments&) { return SceneCommands::Finish(app, true); }});
        add({.id="scene.landscape.cancel", .label="Cancel world preview", .description="Restore the original landscape and retain redo history.",
             .access=Access::Edit, .run=[](Controller& app, const Arguments&) { return SceneCommands::Finish(app, false); }});
        add({.id="scene.landscape.list", .label="Inspect landscape", .description="Read wind and page through strokes and trees.",
             .parameters={offset,limit}, .run=Landscape});
        add({.id="scene.camera.list", .label="Inspect camera track", .description="Read camera keys at 60 ticks per second.",
             .parameters={offset,limit}, .run=CameraKeys});
        const auto surface = [&](std::string key, std::string label, std::string description, std::vector<Parameter> params,
                                 auto update, Access access = Access::Edit) {
            const bool terrain = key == "scene.landscape.paint" || key.starts_with("scene.tree.");
            add({.id=std::move(key), .label=std::move(label), .description=std::move(description), .access=access,
                 .parameters=std::move(params), .run=[update](Controller& app, const Arguments& args) {
                     return SceneCommands::Surface(app, args, update);
                 }, .disabled=[terrain](const Controller& app) -> std::string {
                     if (terrain && !app.landscapeSupported) return "This preview does not support terrain or tree edits";
                     return ThreeD(app);
                 }});
        };
        surface("scene.landscape.remove", "Remove world layer", "Remove one named layer by ID. Detach linked outlets first.",
            {{"layer",Kind::String,"route, anchor, zone, sculpt, protection, objectProtection, replacement or suppression",true},
             {"id",Kind::Id,"Layer ID, protected subject or promoted tree ID. Omit for suppression."},
             {"route",Kind::Id,"Owner route when removing an anchor"},
             {"cellX",Kind::Integer,"Signed 4 m home cell X for suppression"},
             {"cellZ",Kind::Integer,"Signed 4 m home cell Z for suppression"}}, LandscapeEdits::Remove, Access::Destructive);
        surface("scene.landscape.paint", "Paint landscape", "Append world XZ disks as one undoable stroke.",
            {{"strokes",Kind::Array,"World XZ disks. Radius and raise are in metres. Cover defaults to 1.",true,
              R"({"type":"object","required":["x","z","radius"],"additionalProperties":false,"properties":{)"
              R"("x":{"type":"number","minimum":-1000000,"maximum":1000000},)"
              R"("z":{"type":"number","minimum":-1000000,"maximum":1000000},)"
              R"("radius":{"type":"number","minimum":0.05,"maximum":4096},)"
              R"("raise":{"type":"number","minimum":-8,"maximum":8},"cover":{"type":"number","minimum":0,"maximum":2},)"
              R"("exclude":{"type":"boolean"},"biome":{"type":"string","enum":["natural","meadow","spruce","birch","autumn"]}}})",
              1,4096}}, Paint);
        surface("scene.landscape.wind", "Set wind", "Set the scene wind multiplier.",
            {{"wind",Kind::Number,"Wind in [0,2]",true}},
            [](Scene::Landscape& land, const Arguments& args) { land.wind = Scalar(args, "wind", 0, 2); });
        const Parameter tree{"id",Kind::Id,"Nonzero planted tree ID",true};
        surface("scene.tree.set", "Plant or move tree", "Place a tree or update it by ID. Eight trees per 16 m cell.",
            {tree,{"x",Kind::Number,"X in metres within landscape bounds",true},{"z",Kind::Number,"Z in metres within landscape bounds",true},
             {"species",Kind::String,"spruce, birch or maple. New trees default to spruce"},
             {"scale",Kind::Number,"Scale in [0.25,2.5]. New trees default to 1"}},
            [](Scene::Landscape& land, const Arguments& args) { Tree(land, args, false); });
        surface("scene.tree.remove", "Remove tree", "Remove one planted tree.", {tree},
            [](Scene::Landscape& land, const Arguments& args) { Tree(land, args, true); }, Access::Destructive);

        const Parameter tick{"tick",Kind::Integer,"60 Hz tick in [0,5184000]",true};
        surface("scene.camera.set", "Set camera key", "Insert or replace a camera key. Angles are in radians.",
            {tick,{"x",Kind::Number,"X in metres",true},{"y",Kind::Number,"Y in metres",true},{"z",Kind::Number,"Z in metres",true},
             {"yaw",Kind::Number,"Zero faces -Z, positive toward +X",true},{"pitch",Kind::Number,"Pitch in [-1.52,1.52]",true},
             {"fov",Kind::Number,"Vertical field of view in [0.1,3]",true}},
            [](Scene::Landscape& land, const Arguments& args) { Key(land, args, false); });
        surface("scene.camera.remove", "Remove camera key", "Remove a camera key at the given tick.", {tick},
            [](Scene::Landscape& land, const Arguments& args) { Key(land, args, true); }, Access::Destructive);
    }
}
