#include "Controller.hpp"
#include <algorithm>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using A = Action;
        using Error = std::runtime_error;
        auto Arg(const Arguments& args, std::string_view key) -> std::string_view { return *args.Find(key)->TryString(); }
        auto Target(const Controller& app, const Arguments& args) -> UInt64
        {
            const auto id = ReadId(Arg(args, "mesh"));
            if (!app.Scene().pack.Mesh({id})) throw Error("Unknown mesh");
            return id;
        }

        auto Status(const Controller& app) -> std::string
        {
            const auto& recipes = app.Scene().recipes;
            std::string rows;
            for (const auto& row : app.studio.rows)
            {
                if (!rows.empty()) rows += ',';
                rows += std::format(R"({{"name":{},"value":{},"modified":{},"adjustable":{}}})",
                    Quote(row.label), Quote(row.value), row.changed, row.field != AssetField::Text);
            }
            constexpr std::string_view pages[]{"object","material","graph","mesh"};
            return std::format(R"({{"dirty":{},"canUndo":{},"canRedo":{},"count":{},"diagnostic":{},"page":"{}","target":"{}","rows":[{}]}})",
                recipes.Dirty(), recipes.CanUndo(), recipes.CanRedo(), recipes.Count(), Quote(recipes.Diagnostic()),
                pages[UIntSize(app.studio.page)], app.studio.mesh, rows);
        }

        auto MaterialState(Controller& app, const Arguments& args) -> std::string
        {
            const auto id = Target(app,args);
            const auto& scene = app.Scene();
            const auto& r = scene.recipes.Get(id);
            const auto mesh = *scene.pack.Mesh({id});
            const auto source = *ValidatePack(scene.Raw()).Mesh({id});
            auto input = SurfaceParameters(source);
            for (const auto& [key,v] : r.values) input.at(key) = v;
            auto results = EvaluateGraph(r.graph, input);
            const auto resolved = ResolveSurface(id, source, r);
            auto display = SurfaceParameters(mesh);
            display["scaleU"] = SurfaceValue(resolved.uvScale[0]);
            display["scaleV"] = SurfaceValue(resolved.uvScale[1]);
            if (const auto search = args.Find("search"))
                std::erase_if(results, [&](const auto& item) { return !item.first.contains(*search->TryString()); });
            UInt64 bytes{};
            const auto& m = mesh.material;
            const std::array maps{mesh.texture, m.normal, m.orm};
            for (auto it = maps.begin(); it != maps.end(); ++it)
                if (std::find(maps.begin(),it,*it) == it)
                    if (const auto data = scene.pack.Texture(*it)) bytes += data->rgba8.size();
            return std::format(R"({{"mesh":"{}","source":{},"overrides":{},"graph":{},"intermediate":{},"parameters":{},"template":"{}","texture":"{}","normal":"{}","orm":"{}","mapBytes":{},"uses":{}}})",
                id, DescribeValues(SurfaceParameters(source)), DescribeInstance(r), DescribeGraph(r.graph),
                DescribeValues(results), DescribeValues(display), ShaderName(m.shading), mesh.texture.value, m.normal.value,
                m.orm.value, bytes, scene.meshUses.GetPtr(id) ? *scene.meshUses.GetPtr(id) : 0);
        }

        auto MeshState(Controller& app, const Arguments& args) -> std::string
        {
            const auto id = Target(app,args);
            const auto& scene = app.Scene();
            const auto& r = scene.recipes.Get(id);
            const auto mesh = *scene.pack.Mesh({id});
            const auto& report = scene.recipes.Inspect(id, mesh);
            const auto& s = report.mesh;
            std::string levels;
            for (const auto& l : report.levels)
            {
                if (!levels.empty()) levels += ',';
                levels += std::format(R"({{"triangles":{},"error":{}}})", l.triangles, l.error);
            }
            auto text = std::format(R"({{"mesh":"{}","revision":"{}","pivot":[{},{},{}],"vertices":{},"triangles":{},"bytes":{},"min":{},"max":{},"boundaryEdges":{},"nonManifoldEdges":{},"inconsistentEdges":{},"degenerateTriangles":{},"uvDegenerates":{},"meshlets":{},"levels":[{}],"lodError":{},"suggested":"{}")",
                id, mesh.revision, r.pivot[0], r.pivot[1], r.pivot[2], s.vertices, s.triangles, s.bytes,
                VectorText(s.minimum), VectorText(s.maximum), s.boundaryEdges, s.nonManifoldEdges, s.inconsistentEdges,
                s.degenerateTriangles, s.uvDegenerates, report.meshlets, levels, Quote(report.lodError), ShapeName(s.suggested));
            if (const auto c = scene.recipes.Collision(id))
            {
                text += std::format(R"(,"collision":{},"shapes":{},"fitError":{},"proxyBytes":{},"proxyVertices":{},"proxyTriangles":{})",
                    DescribeProxy(*r.proxy), c->shapes.size(), c->stats.fitError, c->stats.bytes, c->stats.vertices, c->stats.triangles);
            }
            return text + "}";
        }

        auto Trace(Controller& app, const Arguments& args) -> std::string
        {
            const auto* c = app.Scene().recipes.Collision(Target(app,args));
            if (!c) throw Error("Configure collision first");
            const auto vec = [&](std::string_view key) {
                const auto v = VectorArgs(args,key);
                return Math::Vector3F{v[0],v[1],v[2]};
            };
            const auto origin = vec("origin"), delta = vec("delta");
            Assets::CollisionFilter filter;
            if (const auto mask = args.Find("mask"))
            {
                const auto value = mask->TryUInt64();
                if (!value || *value > UINT32_MAX) throw Error("Invalid layer mask");
                filter.layerMask = UInt32(*value);
            }
            if (const auto triggers = args.Find("triggers")) filter.includeTriggers = *triggers->TryBool();
            Assets::CollisionQuery hit;
            if (const auto radius = args.Find("radius"))
            {
                const auto r = *radius->TryDouble();
                if (!(r > 0 && r <= 1e6)) throw Error("Invalid capsule radius");
                hit = Assets::SweepCapsule(*c, origin, vec("end"), F32(r), delta, filter);
            }
            else
            {
                if (args.Find("end")) throw Error("Supply a radius to sweep a capsule");
                hit = Assets::Raycast(*c, origin, delta, filter);
            }
            if (!hit) return R"({"hit":false})";
            return std::format(R"({{"hit":true,"id":"{}","fraction":{},"point":{},"normal":{}}})",
                c->shapes.at(hit->shape).id, hit->fraction, VectorText(hit->point), VectorText(hit->normal));
        }
    }

    auto Controller::AuthorMesh() const -> UInt64
    {
        if (studio.mesh) return studio.mesh;
        const auto* object = Document().Find(Document().Selected());
        if (object && object->mesh.value) return object->mesh.value;
        return asset;
    }

    void Controller::EditAsset(UInt64 mesh, AssetRecipe recipe)
    {
        auto& current = *m_scene;
        if (Playing() || !current.pack.Mesh({mesh})) throw Error("Expected an editable mesh");
        current.recipes.Set(current.Raw(), mesh, std::move(recipe));
        current.pack = current.recipes.View(current.Raw());
        ++m_generation;
        studio.Refresh(*this);
        message = std::format("Mesh {}   /   Preview updated", mesh);
        Reflow();
    }

    void Controller::AssetAction(Action action, UInt64 id)
    {
        if (Playing() || Prompt() || Document().Editing()) throw Error("Finish the current operation first");
        auto& s = *m_scene;
        auto& book = s.recipes;
        switch (action)
        {
        case A::Author:
        {
            const auto target = id ? AuthorMesh() : 0;
            if (id && !s.pack.Mesh({target})) throw Error("Select an object with a mesh");
            AssetInspector next{AssetPage(id),target};
            next.Refresh(*this);
            studio = std::move(next);
            post.open = false;
            lighting.open = false;
            inspectorOffset = 0;
            tintOwner = 0;
            desktop.Show(Panel::Inspector);
            message.clear();
            break;
        }
        case A::AdjustAsset: studio.Adjust(*this, id); return;
        case A::UndoAsset: case A::RedoAsset:
            book.Step(s.Raw(), action == A::RedoAsset);
            s.pack = book.View(s.Raw());
            ++m_generation;
            studio.Refresh(*this);
            message = action == A::RedoAsset ? "Asset edit restored" : "Asset edit undone";
            break;
        case A::SaveAssets:
            book.Save();
            message = "Saved asset recipes";
            break;
        case A::BakeAssets:
            book.Bake(s.Raw());
            message = "Exported a new pack and configured colliders beside the scene";
            break;
        default: throw Error("Unknown asset action");
        }
        Reflow();
    }

    void RegisterAssetCommands(CommandRegistry& registry)
    {
        const auto add = [&](Command c) {
            if (!registry.Add(std::move(c))) throw Error("Duplicate asset command");
        };
        const auto button = [&](A action, std::string id, std::string label, Access access, UInt64 value = 0) {
            add({.id=std::move(id), .label=label, .description=label, .access=access,
                 .run=[=](Controller& app, const Arguments&) {
                     app.AssetAction(action,value);
                     return Status(app);
                 },
                 .disabled=[=](const Controller& app) -> std::string {
                     if (action == A::Author && value && !app.AuthorMesh()) return "Select a mesh first";
                     if (action == A::Author && !value && !app.studio.mesh && !app.post.open && !app.lighting.open)
                         return "Already inspecting objects";
                     const auto& r = app.Scene().recipes;
                     if (action == A::UndoAsset && !r.CanUndo()) return "No asset edits to undo";
                     if (action == A::RedoAsset && !r.CanRedo()) return "No asset edits to redo";
                     if (action == A::SaveAssets && !r.Dirty()) return "Asset recipes unchanged";
                     return "";
                 }, .action=action, .actionValue=value});
        };
        button(A::Author,"assets.object","Return to object inspector",Access::Edit);
        button(A::Author,"assets.material","Edit mesh material",Access::Edit,1);
        button(A::Author,"assets.graph","Edit material graph",Access::Edit,2);
        button(A::Author,"assets.mesh","Inspect mesh and edit collision",Access::Edit,3);
        button(A::UndoAsset,"assets.undo","Undo asset edit",Access::Edit);
        button(A::RedoAsset,"assets.redo","Redo asset edit",Access::Edit);
        button(A::SaveAssets,"assets.save","Save asset recipes beside the scene",Access::Save);
        button(A::BakeAssets,"assets.bake","Export new pack and collision files",Access::Save);
        add({.id="assets.status", .label="Inspect asset history and controls",
             .run=[](Controller& app, const Arguments&) { return Status(app); }});
        add({.id="assets.adjust", .label="Adjust asset inspector setting", .access=Access::Edit,
             .parameters={{"row",Kind::Integer,"Zero-based row in assets.status",true},
                          {"direction",Kind::Integer,"-1 previous, 0 reset, 1 next",true}},
             .run=[](Controller& app, const Arguments& args) {
                 const auto row = args.Find("row")->TryUInt64();
                 const auto step = args.Find("direction")->TryInt64();
                 if (!row || *row >= app.studio.rows.size() || !step || *step < -1 || *step > 1)
                     throw Error("Invalid inspector row or step");
                 app.AssetAction(A::AdjustAsset, *row * 3 + UInt64(*step + 1));
                 return Status(app);
             },.action=A::AdjustAsset});

        const Parameter mesh{"mesh",Kind::Id,"Cooked mesh ID as decimal string",true};
        add({.id="assets.open", .label="Inspect mesh", .access=Access::Edit,
             .parameters={mesh},
             .run=[](Controller& app, const Arguments& args) {
                 const auto id = Target(app,args);
                 AssetInspector next{AssetPage::Mesh,id};
                 next.Refresh(app);
                 app.studio = std::move(next);
                 app.post.open = false;
                 app.lighting.open = false;
                 app.asset = id;
                 app.inspectorOffset = 0;
                 app.tintOwner = 0;
                 app.desktop.Show(Panel::Inspector);
                 app.Reflow();
                 return Status(app);
             }});
        add({.id="material.inspect", .label="Inspect instance and graph values",
             .parameters={mesh,{"search",Kind::String,"Filter intermediate values by node ID substring"}},
             .run=MaterialState});
        add({.id="material.set", .label="Override material parameters", .access=Access::Edit,
             .parameters={mesh,{"values",Kind::Object,
                 "Merge baseColor or emission RGB, alpha, roughness, metallic, occlusion, normalScale, cutoff, scaleU, scaleV, template and texture, normal, orm IDs",true}},
             .run=[](Controller& app, const Arguments& args) {
                 const auto id = Target(app,args);
                 auto r = app.Scene().recipes.Get(id);
                 ReadInstance(*args.Find("values")->TryObject(),r);
                 app.EditAsset(id,std::move(r));
                 return MaterialState(app,args);
             }});
        add({.id="material.graph", .label="Replace and evaluate typed material graph", .access=Access::Edit,
             .parameters={mesh,{"graph",Kind::Object,
                 "nodes array of {id,op,value or inputs}, outputs object from parameter to node ID. Ops scalar, color, add, multiply, invert, scale, mix. Use $parameter as an input.",true}},
             .run=[](Controller& app, const Arguments& args) {
                 const auto id = Target(app,args);
                 auto r = app.Scene().recipes.Get(id);
                 r.graph = ReadGraph(*args.Find("graph")->TryObject());
                 app.EditAsset(id,std::move(r));
                 return MaterialState(app,args);
             }});
        add({.id="material.reset", .label="Reset material override", .access=Access::Edit,
             .parameters={mesh,{"field",Kind::String,"Parameter, texture, template, graph or all",true}},
             .run=[](Controller& app, const Arguments& args) {
                 const auto id = Target(app,args);
                 auto r = app.Scene().recipes.Get(id);
                 const auto name = std::string(Arg(args,"field"));
                 if (name == "all") { r.values.clear(); r.shading.reset(); r.graph = {}; r.maps.clear(); }
                 else if (name == "template") r.shading.reset();
                 else if (name == "graph") r.graph = {};
                 else if (!r.values.erase(name) && !r.maps.erase(name)) throw Error("No such parameter override");
                 app.EditAsset(id,std::move(r));
                 return MaterialState(app,args);
             }});
        add({.id="mesh.inspect", .label="Inspect topology, LODs and collision cost", .parameters={mesh}, .run=MeshState});
        const auto vector = [](std::string key, std::string description, bool required = true) {
            return Parameter{std::move(key), Kind::Array,std::move(description),required,R"({"type":"number"})",3,3};
        };
        add({.id="mesh.pivot", .label="Set local mesh pivot", .access=Access::Edit,
             .parameters={mesh,vector("pivot","Local XYZ pivot in metres")},
             .run=[](Controller& app, const Arguments& args) {
                 const auto id = Target(app,args);
                 auto r = app.Scene().recipes.Get(id);
                 r.pivot = VectorArgs(args,"pivot");
                 app.EditAsset(id,std::move(r));
                 return MeshState(app,args);
             }});
        add({.id="mesh.collision", .label="Generate or replace mesh collision", .access=Access::Edit,
             .parameters={mesh,{"recipe",Kind::Object,
                 "kind box, sphere, capsule, hull, compound, triangles, custom with parts, or none. Optional layer, trigger, moving, maxHulls, maxVertices",true}},
             .run=[](Controller& app, const Arguments& args) {
                 const auto id = Target(app,args);
                 auto r = app.Scene().recipes.Get(id);
                 const auto recipe = *args.Find("recipe")->TryObject();
                 if (recipe.Find("kind") && recipe.Find("kind")->TryString() == "none")
                 {
                     for (const auto field : recipe)
                         if (field.Key() != "kind") throw Error("Unexpected field for disabled collision");
                     r.proxy.reset();
                 }
                 else r.proxy = ReadProxy(recipe);
                 app.EditAsset(id,std::move(r));
                 return MeshState(app,args);
             }});
        add({.id="mesh.query", .label="Trace a ray or sweep a capsule against mesh collision",
             .parameters={mesh,vector("origin","Local metres"),vector("delta","Local displacement"),
                          vector("end","Second capsule endpoint",false),{"radius",Kind::Number,"Capsule radius (metres)"},
                          {"mask",Kind::Integer,"Layer bitmask"},{"triggers",Kind::Boolean,"Include triggers"}},
             .run=Trace});
    }
}
