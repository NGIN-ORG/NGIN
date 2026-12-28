#include "Controller.hpp"
#include <algorithm>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using Field = AssetField;
        using KindOfShape = Assets::CollisionKind;
        using Error = std::runtime_error;
        struct Property { std::string_view key, label; bool color{}; };
        constexpr Property Properties[]{
            {"baseColor","Base colour",true}, {"roughness","Roughness"}, {"metallic","Metallic"},
            {"normalScale","Normal strength"}, {"occlusion","Occlusion"}, {"alpha","Opacity"},
            {"cutoff","Alpha cutoff"}, {"scaleU","UV scale U"}, {"scaleV","UV scale V"},
            {"emission","Emission",true}};
        constexpr std::string_view Channels[]{"R","G","B"};
        constexpr std::string_view Axes[]{"X","Y","Z"};

        auto Input(const Controller& app, UInt64 id) -> Values
        {
            auto values = SurfaceParameters(*ValidatePack(app.Scene().Raw()).Mesh({id}));
            for (const auto& [key, v] : app.Scene().recipes.Get(id).values) values.at(key) = v;
            return values;
        }

        auto Scale(F32 x, int sign, F32 min = 0, F32 limit = 1, F32 step = .05f) -> F32
        {
            return std::clamp(x + F32(sign) * step, min, limit);
        }

        template<typename T>
        auto Cycle(const std::vector<T>& list, const T& prior, int sign) -> T
        {
            if (list.empty()) throw Error("No compatible inputs");
            const auto it = std::ranges::find(list,prior);
            if (it == list.end()) return sign == 1 ? list.front() : list.back();
            return list[(std::size_t(it - list.begin()) + list.size() + sign) % list.size()];
        }
    }

    void AssetInspector::Refresh(const Controller& app)
    {
        rows.clear();
        probe.reset();
        if (!mesh) return;
        const auto& scene = app.Scene();
        const auto& book = scene.recipes;
        const auto& recipe = book.Get(mesh);
        const auto resolved = scene.pack.Mesh({mesh});
        if (!resolved) return;
        const auto& surface = resolved->material;
        const auto& graph = recipe.graph;
        uv = ResolveSurface(mesh,*ValidatePack(scene.Raw()).Mesh({mesh}),recipe).uvScale;
        const auto text = [&](std::string label, std::string value) {
            rows.push_back({std::move(label),std::move(value)});
        };
        if (page == AssetPage::Material)
        {
            rows.push_back({"Template",std::string(ShaderName(surface.shading)),Field::Shader,{},0,recipe.shading.has_value()});
            const auto values = Input(app,mesh);
            const auto evaluated = EvaluateGraph(graph,values);
            for (const auto& prop : Properties)
            {
                const std::string key(prop.key);
                const auto wired = graph.outputs.find(key);
                const auto channels = prop.color ? 3 : 1;
                const auto& v = wired != graph.outputs.end() ? evaluated.at(wired->second) : values.at(key);
                for (int c = 0; c < channels; ++c)
                {
                    auto label = prop.color ? std::format("{}  {}",prop.label,Channels[c]) : std::string(prop.label);
                    if (wired != graph.outputs.end()) label += "  /  graph";
                    rows.push_back({label, std::format("{:.2f}",v.data[c]),
                        wired != graph.outputs.end() ? Field::Text : Field::Scalar, key, c, recipe.values.contains(key)});
                }
            }
            const auto map = [&](std::string key, std::string title, UInt64 id) {
                rows.push_back({title,id ? std::to_string(id) : "None",Field::Map,key,0,recipe.maps.contains(key)});
            };
            map("texture","Base texture",resolved->texture.value);
            map("normal","Normal map",surface.normal.value);
            map("orm","ORM map",surface.orm.value);
            if (surface.shading == Assets::MaterialTemplate::Foliage) text("Backlighting","0.45  /  fixed");
        }
        else if (page == AssetPage::Graph)
        {
            const auto values = Input(app,mesh);
            const auto results = EvaluateGraph(graph,values);
            text("Nodes",std::format("{} / 64",graph.nodes.size()));
            for (const auto& n : graph.nodes)
            {
                const auto& v = results.at(n.id);
                if (n.inputs.empty())
                {
                    for (int i = 0; i < (v.rgb ? 3 : 1); ++i)
                        rows.push_back({n.id + (v.rgb ? "  " + std::string(Channels[i]) : ""),std::format("{:.2f}",v.data[i]),
                                        Field::Node,n.id,i,true});
                }
                else
                {
                    text(n.id + "  /  " + n.op,v.rgb ? std::format("{:.2f} {:.2f} {:.2f}",v.data[0],v.data[1],v.data[2]) :
                         std::format("{:.2f}",v.data[0]));
                    for (int i = 0; i < int(n.inputs.size()); ++i)
                        rows.push_back({std::format("   Input {}",i+1),n.inputs[i],Field::Link,n.id,i});
                }
            }
            rows.push_back({"Add input","Scalar   /   RGB",Field::NewNode,"input"});
            rows.push_back({"Add blend","Mix   /   Scale",Field::NewNode,"blend"});
            rows.push_back({"Add math","Invert   /   Add",Field::NewNode,"math"});
            for (const auto& p : Properties)
            {
                const auto key = std::string(p.key);
                const auto wired = graph.outputs.find(key);
                rows.push_back({std::string(p.label),wired != graph.outputs.end() ? wired->second : "Source",
                                Field::Output,key,int(p.color),wired != graph.outputs.end()});
            }
        }
        else if (page == AssetPage::Mesh)
        {
            const auto& report = book.Inspect(mesh,*resolved);
            const auto& m = report.mesh;
            const auto size = m.maximum - m.minimum;
            text("Size  /  m",std::format("{:.2f} × {:.2f} × {:.2f}",size.X(),size.Y(),size.Z()));
            text("Vertices  /  faces",std::format("{}  /  {}",m.vertices,m.triangles));
            text("Meshlets",std::format("{}    {:.1f} KiB",report.meshlets,m.bytes / 1024.));
            for (UIntSize i = 0; i < report.levels.size(); ++i)
                text(std::format("LOD {}   /   max error",i),std::format("{}   {:.3f} m",report.levels[i].triangles,report.levels[i].error));
            if (!report.lodError.empty()) text("LOD",report.lodError);
            text("Suggested collider",std::string(ShapeName(m.suggested)));
            for (const auto option : {KindOfShape::Box,KindOfShape::Sphere,KindOfShape::Capsule,KindOfShape::Hull,
                                      KindOfShape::Compound,KindOfShape::Triangles,KindOfShape::Custom})
            {
                const bool active = recipe.proxy && recipe.proxy->kind == option;
                constexpr std::string_view names[]{"Box","Sphere","Capsule","Convex hull","Compound","Triangle mesh","Custom"};
                rows.push_back({std::string(names[UIntSize(option)]),active ? "Active" : "Fit",Field::Proxy,{},int(option),active});
            }
            if (recipe.proxy)
            {
                const auto& p = *recipe.proxy;
                const auto& c = *book.Collision(mesh);
                text("Shapes  /  cost",std::format("{}    {} B",c.shapes.size(),c.stats.bytes));
                rows.push_back({"Test passage","Ray   /   Sweep",Field::Probe});
                if (p.kind == KindOfShape::Box || p.kind == KindOfShape::Sphere || p.kind == KindOfShape::Capsule)
                    text("Fit error",std::format("{:.3f} m",c.stats.fitError));
                if (p.kind == KindOfShape::Compound || p.kind == KindOfShape::Hull)
                {
                    if (p.kind == KindOfShape::Compound)
                        rows.push_back({"Hull budget",std::to_string(p.maxHulls),Field::Limit,"count",0,p.maxHulls!=16});
                    rows.push_back({"Vertex limit",std::to_string(p.maxVertices),Field::Limit,"vertices",0,p.maxVertices!=64});
                }
                rows.push_back({"Body",p.moving ? "Moving" : "Static",Field::Moving,{},0,p.moving});
                if (p.kind != KindOfShape::Custom)
                {
                    rows.push_back({"Trigger",p.trigger ? "Yes" : "No",Field::Trigger,{},0,p.trigger});
                    rows.push_back({"Layer mask",std::to_string(p.layer),Field::Layer,{},0,p.layer != 1});
                }
                else
                {
                    for (const auto kind : {KindOfShape::Box,KindOfShape::Sphere,KindOfShape::Capsule})
                        rows.push_back({std::format("Add {}",ShapeName(kind)),"Create",Field::AddPart,{},int(kind)});
                    for (const auto& part : p.parts)
                    {
                        const auto id = std::to_string(part.id);
                        rows.push_back({std::format("{}   /   {}",id,ShapeName(part.kind)),"Remove",Field::Part,id});
                        const auto box = part.kind == KindOfShape::Box;
                        const auto dim = [&](std::string_view name, int first, Math::Vector3F v) {
                            for (int i = 0; i < 3; ++i)
                                rows.push_back({std::format("{} {}",name,Axes[i]),std::format("{:.2f}",v[i]),
                                                Field::Dimension,id,first+i});
                        };
                        dim(box ? "Min" : "Center A",0,box ? part.minimum : part.a);
                        if (part.kind != KindOfShape::Sphere) dim(box ? "Max" : "Center B",3,box ? part.maximum : part.b);
                        if (!box) rows.push_back({"Radius",std::format("{:.2f}",part.radius),Field::Radius,id});
                        rows.push_back({"Layer mask",std::to_string(part.layer),Field::PartLayer,id,0,part.layer!=1});
                        rows.push_back({"Trigger",part.trigger ? "Yes" : "No",Field::Sensor,id,0,part.trigger});
                        rows.push_back({"Enabled",part.enabled ? "Yes" : "No",Field::Enable,id,0,!part.enabled});
                    }
                }
            }
            for (int i = 0; i < 3; ++i)
                rows.push_back({"Pivot  " + std::string(Axes[i]),std::format("{:.2f} m",recipe.pivot[i]),Field::Pivot,{},i,recipe.pivot[i]!=0});
            text("Boundary / nonmanifold",std::format("{}  /  {}",m.boundaryEdges,m.nonManifoldEdges));
            text("Winding errors",std::to_string(m.inconsistentEdges));
            text("Degenerate faces / UVs",std::format("{}  /  {}",m.degenerateTriangles,m.uvDegenerates));
            text("Axes  /  units","Y up   ·   metres");
            text("Normals / tangents","Pixel derivatives");
        }
    }

    void AssetInspector::Adjust(Controller& app, UInt64 id)
    {
        if (!mesh || id / 3 >= rows.size()) throw Error("Unknown asset control");
        const auto& row = rows[id / 3];
        const auto sign = int(id % 3) - 1;
        const auto& scene = app.Scene();
        const auto& key = row.key;
        const auto channel = row.component;
        auto r = scene.recipes.Get(mesh);
        auto& g = r.graph;
        const auto active = *scene.pack.Mesh({mesh});
        switch (row.field)
        {
        case Field::Scalar:
        {
            if (!sign) r.values.erase(key);
            else
            {
                auto value = Input(app,mesh).at(key);
                const auto max = key == "normalScale" ? 8.f : key == "emission" ? 65504.f : 1.f;
                const auto uv = key == "scaleU" || key == "scaleV";
                value.data[channel] = uv ? Scale(value.data[channel],sign,.1f,1024,.1f) : Scale(value.data[channel],sign,0,max);
                r.values[key] = value.rgb ? value : SurfaceValue(value.data[0]);
            }
            break;
        }
        case Field::Shader:
            if (!sign) r.shading.reset();
            else
            {
                using M = Assets::MaterialTemplate;
                r.shading = Cycle<M>({M::Standard,M::Foliage,M::Unlit},active.material.shading,sign);
            }
            break;
        case Field::Map:
            if (!sign) r.maps.erase(key);
            else
            {
                std::vector<UInt64> choices;
                if (key != "texture") choices.push_back(0);
                for (UIntSize i = 0; i < scene.pack.Count(); ++i)
                {
                    const auto item = *scene.pack.IdAt(i);
                    if (scene.pack.Texture(item)) choices.push_back(item.value);
                }
                const auto old = key == "texture" ? active.texture : key == "normal" ? active.material.normal : active.material.orm;
                r.maps[key] = Cycle(choices,old.value,sign);
            }
            break;
        case Field::NewNode:
        {
            if (!sign) throw Error("Choose a graph node");
            SurfaceNode node;
            for (int i = 1; i <= 65; ++i)
            {
                node.id = "n" + std::to_string(i);
                if (std::ranges::find(g.nodes,node.id,&SurfaceNode::id) == g.nodes.end()) break;
            }
            if (key == "input")
            {
                node.op = sign < 0 ? "scalar" : "color";
                node.value = sign < 0 ? SurfaceValue(.5f) : SurfaceValue({.8f,.55f,.35f});
            }
            else if (key == "blend")
            {
                node.op = sign < 0 ? "mix" : "scale";
                node.inputs = {"$baseColor"};
                if (sign < 0) node.inputs.push_back("$emission");
                node.inputs.push_back("$roughness");
            }
            else
            {
                node.op = sign < 0 ? "invert" : "add";
                node.inputs = {"$roughness"};
                if (sign > 0) node.inputs.push_back("$metallic");
            }
            g.nodes.push_back(std::move(node));
            break;
        }
        case Field::Node: case Field::Link: case Field::Output:
        {
            const auto variables = Input(app,mesh);
            const auto values = EvaluateGraph(g,variables);
            if (row.field == Field::Output)
            {
                if (!sign) g.outputs.erase(key);
                else
                {
                    std::vector<std::string> choices;
                    for (const auto& [name,v] : values)
                        if (int(v.rgb) == channel) choices.push_back(name);
                    g.outputs[key] = Cycle(choices,g.outputs[key],sign);
                }
                break;
            }
            const auto node = std::ranges::find(g.nodes,key,&SurfaceNode::id);
            if (node == g.nodes.end()) throw Error("Unknown node");
            if (!sign) g.nodes.erase(node);
            else if (row.field == Field::Node)
            {
                auto& v = node->value;
                v.data[channel] = Scale(v.data[channel],sign,0,65504);
                if (!v.rgb) v = SurfaceValue(v.data[0]);
            }
            else
            {
                auto& link = node->inputs.at(channel);
                const auto rgb = link.starts_with("$") ? variables.at(link.substr(1)).rgb : values.at(link).rgb;
                std::vector<std::string> choices;
                for (const auto& [name,v] : variables) if (v.rgb == rgb) choices.push_back("$" + name);
                for (const auto& [name,v] : values) if (name != key && v.rgb == rgb) choices.push_back(name);
                link = Cycle(choices,link,sign);
            }
            break;
        }
        case Field::Proxy:
            if (!sign) r.proxy.reset();
            else
            {
                const auto kind = KindOfShape(channel);
                if (r.proxy && r.proxy->kind == kind) return;
                ProxyRecipe next;
                next.kind = kind;
                if (r.proxy) { next.layer = r.proxy->layer; next.trigger = r.proxy->trigger; next.moving = r.proxy->moving; }
                if (kind == KindOfShape::Custom)
                {
                    const auto fitted = Assets::BuildCollision(active);
                    if (!fitted) throw Error(std::string(fitted.error()));
                    auto box = fitted->shapes.front();
                    box.id = 1;
                    box.layer = next.layer;
                    box.trigger = next.trigger;
                    next.parts.push_back(std::move(box));
                }
                r.proxy = std::move(next);
            }
            break;
        case Field::Limit:
            if (key == "count") r.proxy->maxHulls = sign ? UInt32(std::clamp(int(r.proxy->maxHulls)+sign,1,128)) : 16;
            else r.proxy->maxVertices = sign ? UInt32(std::clamp(int(r.proxy->maxVertices)+sign*4,4,256)) : 64;
            break;
        case Field::Probe:
        {
            if (!sign) { probe.reset(); return; }
            const auto& info = scene.recipes.Inspect(mesh,active).mesh;
            const auto center = (info.maximum+info.minimum)*.5f;
            const auto size = info.maximum - info.minimum;
            CollisionProbe test;
            test.origin = Math::Vector3F{center.X(),center.Y(),info.minimum.Z()-1};
            test.end = test.origin;
            test.delta = Math::Vector3F{0,0,size.Z()+2};
            const auto& proxy = *scene.recipes.Collision(mesh);
            if (sign < 0) test.hit = Assets::Raycast(proxy,test.origin,test.delta);
            else
            {
                test.radius = .25f;
                test.origin = Math::Vector3F{center.X(),center.Y()-.55f,info.minimum.Z()-1};
                test.end = Math::Vector3F{center.X(),center.Y()+.55f,info.minimum.Z()-1};
                test.hit = Assets::SweepCapsule(proxy,test.origin,test.end,test.radius,test.delta);
            }
            probe = test;
            app.message = test.hit ? std::format("Contact   /   part {}   /   {:.2f} m",
                proxy.shapes.at(test.hit->shape).id, Math::Length(test.delta)*test.hit->fraction) : "Clear passage";
            return;
        }
        case Field::AddPart:
        {
            if (!sign) throw Error("Choose a proxy shape");
            auto& p = *r.proxy;
            if (p.parts.size() >= 64) throw Error("Maximum 64 custom parts");
            Assets::CollisionOptions fit;
            fit.kind = KindOfShape(channel);
            const auto fitted = Assets::BuildCollision(active,fit);
            if (!fitted) throw Error(std::string(fitted.error()));
            auto shape = fitted->shapes.front();
            shape.id = 1;
            while (std::ranges::find(p.parts,shape.id,&Assets::CollisionShape::id) != p.parts.end()) ++shape.id;
            shape.layer = p.layer;
            shape.trigger = p.trigger;
            p.parts.push_back(std::move(shape));
            break;
        }
        case Field::Part: case Field::Dimension: case Field::Radius: case Field::PartLayer:
        case Field::Enable: case Field::Sensor:
        {
            auto& parts = r.proxy->parts;
            const auto it = std::ranges::find(parts,ReadId(key),&Assets::CollisionShape::id);
            if (it == parts.end()) throw Error("Missing collision part");
            if (row.field == Field::Part)
            {
                if (parts.size() == 1) throw Error("Remove custom collision to clear its last part");
                parts.erase(it);
                break;
            }
            const auto increment = sign*.05f;
            if (row.field == Field::Dimension)
            {
                auto& v = it->kind == KindOfShape::Box ? (channel < 3 ? it->minimum : it->maximum) :
                                                        (channel < 3 ? it->a : it->b);
                v[channel%3] += increment;
            }
            if (row.field == Field::Radius) it->radius = std::max(.01f,it->radius+increment);
            if (row.field == Field::Sensor) it->trigger = sign > 0;
            if (row.field == Field::Enable) it->enabled = sign >= 0;
            if (row.field == Field::PartLayer)
            {
                if (!sign) it->layer = 1;
                else if (sign < 0) it->layer = std::max(UInt32(1),it->layer >> 1);
                else if (it->layer <= UINT32_MAX / 2) it->layer <<= 1;
            }
            break;
        }
        case Field::Moving:
            r.proxy->moving = sign > 0;
            if (r.proxy->moving && r.proxy->kind == KindOfShape::Triangles) r.proxy->kind = KindOfShape::Compound;
            break;
        case Field::Layer:
            if (!sign) r.proxy->layer = 1;
            else if (sign < 0) r.proxy->layer = std::max(UInt32(1),r.proxy->layer >> 1);
            else if (r.proxy->layer <= UINT32_MAX / 2) r.proxy->layer <<= 1;
            break;
        case Field::Trigger: r.proxy->trigger = sign > 0; break;
        case Field::Pivot: r.pivot[channel] = sign ? r.pivot[channel] + sign * .05f : 0; break;
        default: throw Error("This asset property is read-only");
        }
        app.EditAsset(mesh,std::move(r));
    }

    void Controller::AssetControls(Rect p)
    {
        const auto x = p.x + 10.f;
        const bool edit = !Playing();
        const auto add = [&](Action action, UInt64 id, float offset, float y, float w, bool enabled) {
            if (y >= p.y && y + 26.f <= p.y + p.h && w > 0)
                controls.PushBack({action,id,{x + offset,y,w,26},edit && enabled});
        };
        const auto width = (p.w - 20) / 4.f;
        for (UInt64 i = 0; i < 4; ++i) add(Action::Author,i,i*width,p.y + 10,width-2,true);
        const auto& recipes = Scene().recipes;
        add(Action::UndoAsset,0,0,p.y+147,width-2,recipes.CanUndo());
        add(Action::RedoAsset,0,width,p.y+147,width-2,recipes.CanRedo());
        add(Action::SaveAssets,0,2*width,p.y+147,width-2,recipes.Dirty());
        add(Action::BakeAssets,0,3*width,p.y+147,width-2,true);
        inspectorLimit = std::max(0.f, 196.f + studio.rows.size() * 30.f - p.h);
        inspectorOffset = std::clamp(inspectorOffset,0.f,inspectorLimit);
        for (UIntSize i = 0; i < studio.rows.size(); ++i)
        {
            const auto& row = studio.rows[i];
            if (row.field == Field::Text) continue;
            const auto y = p.y + 185 + i * 30.f - inspectorOffset;
            if (y < p.y + 184.f) continue;
            if (row.field == Field::Proxy || row.field == Field::AddPart || row.field == Field::Part)
                add(Action::AdjustAsset,3*i+(row.changed ? 1 : 2),p.w-95,y,73,true);
            else if (row.field == Field::NewNode || row.field == Field::Probe)
            {
                add(Action::AdjustAsset,3*i,p.w-146,y,60,true);
                add(Action::AdjustAsset,3*i+2,p.w-84,y,62,true);
            }
            else
            {
                const bool remove = row.field == Field::Link || row.field == Field::Node;
                add(Action::AdjustAsset,3*i,p.w-95,y,23,true);
                add(Action::AdjustAsset,3*i+1,p.w-70,y,23,row.changed || remove);
                add(Action::AdjustAsset,3*i+2,p.w-45,y,23,true);
            }
        }
    }
}
