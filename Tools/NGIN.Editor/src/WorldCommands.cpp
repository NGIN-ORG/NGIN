#include "WorldCommands.hpp"
#include "Controller.hpp"
#include "SceneInput.hpp"
#include "WorldTools.hpp"

namespace NGIN::Editor::LandscapeEdits
{
    namespace
    {
        using namespace SceneInput;
        constexpr std::array<std::string_view,3> Bases{"basin","hills","level"};
        constexpr std::array<std::string_view,3> Paths{"road","river","lake"};
        constexpr std::array<std::string_view,7> Brushes{"raise","smooth","flatten","erode","soil","rock","grass"};
        constexpr std::array<std::string_view,10> Rules{"constant","density","moisture","falloff","multiply","maximum","minimum","invert","threshold","smoothstep"};

        auto Describe(const Scene::DirectedWorld& w) -> std::string
        {
            return std::format(R"({{"id":"{}","base":"{}","relief":{},"seed":{}}})", w.id, Bases[UIntSize(w.base)], w.relief, w.seed);
        }

        auto Describe(const Scene::Anchor& p) -> std::string
        {
            return std::format(R"({{"id":"{}","x":{},"z":{},"y":{}}})", p.id, p.x, p.z, p.y);
        }

        auto Describe(const Scene::Route& r, bool points = true) -> std::string
        {
            std::string items;
            if (points) for (const auto& p : r.points) Append(items, Describe(p));
            const auto paths = points ? R"(,"points":[)" + items + "]" : "";
            return std::format(R"({{"id":"{}","kind":"{}","width":{},"shoulder":{},"grade":{},"crossfall":{},)"
                               R"("conform":{},"crossing":{},"outlet":"{}"{}}})",
                               r.id, Paths[UIntSize(r.kind)], r.width, r.shoulder, r.grade, r.crossfall,
                               r.conform, r.crossing, r.outlet, paths);
        }

        auto Describe(const Scene::Sculpt& s) -> std::string
        {
            return std::format(R"({{"id":"{}","mode":"{}","x":{},"z":{},"radius":{},"strength":{},"value":{}}})",
                               s.id, Brushes[UIntSize(s.mode)], s.x, s.z, s.radius, s.strength, s.value);
        }

        auto Describe(const Scene::Zone& z) -> std::string
        {
            std::string items;
            for (const auto& node : z.rules)
                Append(items, std::format(R"({{"id":{},"op":"{}","a":{},"b":{},"value":{}}})",
                       node.id, Rules[UIntSize(node.op)], node.a, node.b, node.value));
            return std::format(R"({{"id":"{}","biome":"{}","x":{},"z":{},"radius":{},"density":{},"falloff":{},)"
                               R"("moisture":{},"priority":{},"age":{},"spacing":{},"fern":{},"ruleVersion":{},"rules":[{}]}})",
                               z.id, Biomes[UIntSize(z.biome)], z.x, z.z, z.radius, z.density, z.falloff,
                               z.moisture, z.priority, z.age, z.spacing, z.fern, z.ruleVersion, items);
        }

        auto Describe(const Scene::Protection& p) -> std::string
        {
            return std::format(R"({{"id":"{}","x":{},"z":{},"radius":{},"fixed":{}}})",
                               p.id, p.x, p.z, p.radius, p.fixed);
        }

        auto Describe(const Scene::Suppression& site) -> std::string
        {
            return std::format(R"({{"cellX":{},"cellZ":{},"slot":{},"tree":"{}"}})", site.x, site.z, site.slot, site.tree);
        }

        auto Signed(const Arguments& args, std::string_view key, int low, int high) -> Int32
        {
            const auto value = Required(args, key).TryInt64();
            if (!value || *value < low || *value > high) throw Error(std::format("Invalid integer {}", key));
            return Int32(*value);
        }

        auto Metres(const Arguments& args, std::string_view key) -> float
        {
            return Scalar(args, key, -4096, 4096);
        }

        auto Anchor(const Arguments& row) -> Scene::Anchor
        {
            return {Id(row), Metres(row, "x"), Metres(row, "z"), row.Find("y") ? Metres(row, "y") : 0};
        }

        void Profile(Scene::Route& r, const Arguments& row)
        {
            if (row.Find("width")) r.width = Scalar(row, "width", .25, 256);
            if (row.Find("shoulder")) r.shoulder = Scalar(row, "shoulder", 0, 128);
            if (row.Find("grade")) r.grade = Scalar(row, "grade", 0, 2);
            if (row.Find("crossfall")) r.crossfall = Scalar(row, "crossfall", -.5, .5);
            if (row.Find("conform")) r.conform = Flag(row, "conform");
            if (row.Find("crossing")) r.crossing = Flag(row, "crossing");
            if (row.Find("outlet")) r.outlet = Id(row, "outlet");
        }

        auto Layer(auto& items, UInt64 id) -> auto&
        {
            for (auto& item : items) if (item.id == id) return item;
            throw Error(std::format("No matching landscape record {}", id));
        }

        // Every operation mutates the detached draft only. A batch can first move
        // a river and then reconnect its outlet, so validation runs on the whole.
        auto Edit(const Controller& app, Scene::Landscape& land, JSON::ValueView entry) -> std::string
        {
            auto& w = land.world;
            const auto object = entry.TryObject();
            if (!object) throw Error("Expected an object");
            const auto op = String(*object, "operation");
            std::string before = "null", after;
            if (op == "create" || op == "terrain")
            {
                const auto row = Item(entry, {"operation","id","seed","base","relief"});
                if (op == "create")
                {
                    if (w.id) throw Error("A world already exists");
                    if (!(w.id = Id(row))) throw Error("World ID cannot be zero");
                    w.base = Scene::BaseTerrain::Hills;
                }
                else
                {
                    if (!w.id || Id(row) != w.id) throw Error("World ID mismatch");
                    before = Describe(w);
                }
                if (row.Find("seed")) w.seed = UInt32(Integer(row, "seed", UINT32_MAX));
                if (row.Find("relief")) w.relief = Scalar(row, "relief", 0, 8);
                if (row.Find("base")) w.base = Scene::BaseTerrain(Choice(Bases, String(row, "base")));
                after = Describe(w);
            }
            else if (!w.id) throw Error("Create a directed world first");
            else if (op == "route")
            {
                const auto row = Item(entry, {"operation","id","kind","points","width","shoulder","grade","crossfall",
                                              "conform","crossing","outlet"});
                Scene::Route route;
                route.id = Id(row);
                route.kind = Scene::RouteKind(Choice(Paths, String(row, "kind")));
                Profile(route, row);
                for (auto p : Items(row, "points", 128)) route.points.PushBack(Anchor(Item(p, {"id","x","z","y"})));
                after = Describe(route);
                w.routes.PushBack(std::move(route));
            }
            else if (op == "profile")
            {
                const auto row = Item(entry, {"operation","route","width","shoulder","grade","crossfall","conform","crossing","outlet"});
                auto& r = Layer(w.routes, Id(row, "route"));
                before = Describe(r, false);
                Profile(r, row);
                after = Describe(r, false);
            }
            else if (op == "moveAnchor")
            {
                const auto row = Item(entry, {"operation","route","anchor","x","z","y"});
                auto& r = Layer(w.routes, Id(row, "route"));
                auto& p = Layer(r.points, Id(row, "anchor"));
                before = Describe(p);
                p.x = Metres(row, "x");
                p.z = Metres(row, "z");
                if (row.Find("y")) p.y = Metres(row, "y");
                after = Describe(p);
            }
            else if (op == "addAnchor")
            {
                const auto row = Item(entry, {"operation","route","id","x","z","y","after"});
                auto& r = Layer(w.routes, Id(row, "route"));
                const auto p = Anchor(row);
                const auto at = row.Find("after") ? UIntSize(&Layer(r.points, Id(row, "after")) - r.points.data()) + 1 : r.points.Size();
                r.points.PushBack(p);
                std::rotate(r.points.begin() + at, r.points.end() - 1, r.points.end());
                after = Describe(p);
            }
            else if (op == "sculpt")
            {
                const auto row = Item(entry, {"operation","id","mode","x","z","radius","strength","value"});
                Scene::Sculpt s{Id(row), Scene::SculptMode(Choice(Brushes, String(row,"mode"))),
                    Metres(row,"x"), Metres(row,"z"), Scalar(row,"radius",.05,4096)};
                if (row.Find("strength")) s.strength = Scalar(row,"strength",0,1);
                if (row.Find("value")) s.value = Metres(row,"value");
                const auto it = std::ranges::find(w.sculpts, s.id, &Scene::Sculpt::id);
                if (it == w.sculpts.end()) w.sculpts.PushBack(s);
                else { before = Describe(*it); *it = s; }
                after = Describe(s);
            }
            else if (op == "zone")
            {
                const auto row = Item(entry, {"operation","id","biome","x","z","radius","density","falloff","moisture",
                                              "priority","age","spacing","fern"});
                const auto id = Id(row);
                const auto it = std::ranges::find(w.zones, id, &Scene::Zone::id);
                if (it == w.zones.end())
                {
                    Scene::Zone zone;
                    zone.id = id;
                    zone.x = Metres(row,"x");
                    zone.z = Metres(row,"z");
                    w.zones.PushBack(std::move(zone));
                }
                else before = Describe(*it);
                auto& z = Layer(w.zones, id);
                if (row.Find("x")) z.x = Metres(row,"x");
                if (row.Find("z")) z.z = Metres(row,"z");
                if (row.Find("biome")) z.biome = Scene::Biome(Choice(Biomes, String(row,"biome")));
                if (row.Find("radius")) z.radius = Scalar(row,"radius",.05,4096);
                if (row.Find("density")) z.density = Scalar(row,"density",0,1);
                if (row.Find("falloff")) z.falloff = Scalar(row,"falloff",0,4096);
                if (row.Find("moisture")) z.moisture = Scalar(row,"moisture",0,1);
                if (row.Find("age")) z.age = Scalar(row,"age",.25,2.5);
                if (row.Find("spacing")) z.spacing = Scalar(row,"spacing",0,3);
                if (row.Find("priority")) z.priority = Signed(row,"priority",-4096,4096);
                if (row.Find("fern")) z.fern = Flag(row,"fern");
                after = Describe(z);
            }
            else if (op == "rules")
            {
                const auto row = Item(entry, {"operation","zone","nodes","ruleVersion"});
                auto& z = Layer(w.zones, Id(row, "zone"));
                before = Describe(z);
                if (row.Find("ruleVersion")) z.ruleVersion = UInt32(Integer(row,"ruleVersion",UINT32_MAX));
                z.rules.Clear();
                const auto nodes = Required(row,"nodes").TryArray();
                if (!nodes || nodes->Size() > 32) throw Error("Expected an array of up to 32 rule nodes");
                for (const auto v : *nodes)
                {
                    const auto n = Item(v, {"id","op","a","b","value"});
                    Scene::Rule node{UInt32(Integer(n,"id",UINT32_MAX)), Scene::RuleOp(Choice(Rules, String(n,"op")))};
                    if (n.Find("a")) node.a = UInt32(Integer(n,"a",UINT32_MAX));
                    if (n.Find("b")) node.b = UInt32(Integer(n,"b",UINT32_MAX));
                    if (n.Find("value")) node.value = Scalar(n,"value",0,1);
                    z.rules.PushBack(node);
                }
                after = Describe(z);
            }
            else if (op == "copyRules")
            {
                const auto row = Item(entry, {"operation","zone","source"});
                const auto& source = Layer(w.zones, Id(row, "source"));
                auto& z = Layer(w.zones, Id(row, "zone"));
                before = Describe(z);
                z.ruleVersion = source.ruleVersion;
                z.rules = source.rules;
                after = Describe(z);
            }
            else if (op == "protect")
            {
                const auto row = Item(entry, {"operation","id","radius","fixed"});
                auto pin = WorldTools::Protect(app.Document(), land, Id(row), Flag(row,"fixed"), Scalar(row,"radius",.05,4096));
                if (!pin) throw Error("Unknown landmark");
                after = Describe(*pin);
                w.protections.PushBack(*pin);
            }
            else if (op == "keep" || op == "suppress")
            {
                const auto row = op == "keep" ? Item(entry, {"operation","id","cellX","cellZ","radius"}) :
                                               Item(entry, {"operation","cellX","cellZ"});
                const auto x = Signed(row,"cellX",-384,383), z = Signed(row,"cellZ",-640,639);
                if (op == "suppress") w.suppressions.PushBack({x,z});
                else
                {
                    if (!land.Valid()) throw Error("Resolve invalid layers before promoting a site");
                    const auto reason = WorldTools::Keep(land, x, z, Id(row), row.Find("radius") ? Scalar(row,"radius",.05,4096) : 1.5f);
                    if (!reason.empty()) throw Error(std::string(reason));
                }
                after = Describe(w.suppressions[w.suppressions.Size()-1]);
            }
            else throw Error("Unknown operation");
            const auto route = object->Find("route") ? std::format(R"(,"route":"{}")", Id(*object,"route")) : "";
            return std::format(R"({{"operation":{}{},"before":{},"after":{}}})", Quote(op), route, before, after);
        }
    }

    auto Inspect(const Controller& app, const Arguments& args) -> std::string
    {
        const auto& w = app.Document().Document().landscape.world;
        const Page page(args);
        const auto list = [&](const auto& items) {
            std::string rows;
            for (auto i = page.offset; i < items.Size() && page.Contains(i); ++i) Append(rows, Describe(items[i]));
            return std::format(R"({{"count":{},"items":[{}]}})", items.Size(), rows);
        };
        return std::format(R"({{"enabled":{},"preview":{},"world":{},"units":"m","minXZ":[-1536,-2560],"maxXZ":[1536,2560],)"
                           R"("routes":{},"zones":{},"sculpts":{},"protections":{},"suppressions":{}}})",
                           w.id != 0, app.Document().Landscaping(), Describe(w), list(w.routes), list(w.zones),
                           list(w.sculpts), list(w.protections), list(w.suppressions));
    }

    auto Explain(const Controller& app, const Arguments& args) -> std::string
    {
        const auto& land = app.Document().Document().landscape;
        const auto& w = land.world;
        if (!w.id) throw Error("No directed world");
        const auto x = Scalar(args, "x", -1536, 1536), z = Scalar(args, "z", -2560, 2560);
        const auto s = WorldTools::Sample(app, land, x, z);
        std::string zones, routes;
        for (const auto& zone : w.zones)
        {
            if (std::hypot(x - zone.x, z - zone.z) > zone.radius) continue;
            std::array<float,32> values{};
            const auto score = zone.Evaluate(x, z, values.data());
            std::string nodes;
            for (UIntSize i = 0; i < zone.rules.Size(); ++i)
                Append(nodes, std::format(R"({{"id":{},"op":"{}","result":{}}})", zone.rules[i].id,
                                        Rules[UIntSize(zone.rules[i].op)], values[i]));
            Append(zones, std::format(R"({{"id":"{}","fern":{},"priority":{},"density":{},"moisture":{},"score":{},"nodes":[{}]}})",
                        zone.id, zone.fern, zone.priority, zone.density, zone.moisture, score, nodes));
        }
        for (const auto& route : w.routes)
        {
            const auto distance = route.Distance(x, z);
            Append(routes, std::format(R"({{"id":"{}","distance":{},"clearance":{}}})", route.id, distance,
                                       distance - route.width * .5f - route.shoulder));
        }
        const auto i = Scene::HomeCell(x), j = Scene::HomeCell(z);
        const auto candidate = Scene::EvaluateSite(land, i, j);
        return std::format(R"({{"world":"{}","preview":{},"x":{},"z":{},"cause":{},"road":{},"water":{},"waterHeight":{},)"
                           R"("cover":{},"excluded":{},"fern":{},"forestZone":"{}","fernZone":"{}","routes":[{}],"zones":[{}],)"
                           R"("canopy":{{"cellX":{},"cellZ":{},"slot":0,"x":{},"z":{},"accepted":{},"cause":{},"probability":{},"threshold":{}}}}})",
                           w.id, app.Document().Landscaping(), x, z, Quote(WorldTools::Cause(s)), s.road, s.water, s.waterHeight,
                           s.cover, s.exclude, s.fern, s.forestZone, s.fernZone, routes, zones, i, j, candidate.site.x,
                           candidate.site.z, candidate.accepted, Quote(candidate.reason), candidate.probability, candidate.site.chance);
    }

    auto Stage(const Controller& app, const Arguments& args, Scene::Landscape& next) -> std::string
    {
        std::string changes;
        for (const auto& edit : Items(args,"edits",64))
        {
            Append(changes, Edit(app, next, edit));
            if (changes.size() > 512 * 1024) throw Error("Split the landscape change set into smaller batches");
        }
        if (const auto issue = WorldTools::Issue(next); !issue.empty()) throw Error(issue);
        return std::format(R"({{"world":"{}","ready":true,"changes":[{}]}})", next.world.id, changes);
    }

    void Remove(Scene::Landscape& next, const Arguments& args)
    {
        const auto layer = String(args, "layer");
        const auto id = layer == "suppression" ? UInt64(0) : Id(args);
        auto& world = next.world;
        const auto erase = [id](auto& items) {
            auto& target = Layer(items, id);
            items.Erase(UIntSize(&target - items.data()));
        };
        if (layer == "route") erase(world.routes);
        else if (layer == "anchor") erase(Layer(world.routes,Id(args,"route")).points);
        else if (layer == "suppression")
        {
            const auto x = Signed(args,"cellX",-384,383), z = Signed(args,"cellZ",-640,639);
            const auto it = std::ranges::find_if(world.suppressions, [&](const auto& s) {
                return s.x == x && s.z == z && s.slot == 0 && !s.tree;
            });
            if (it == world.suppressions.end()) throw Error("No matching suppressed site");
            world.suppressions.Erase(UIntSize(it - world.suppressions.begin()));
        }
        else if (layer == "zone") erase(world.zones);
        else if (layer == "sculpt") erase(world.sculpts);
        else if (layer == "protection" || layer == "objectProtection")
        {
            const auto it = std::ranges::find_if(world.protections, [&](const auto& p) {
                return p.id == id && p.fixed == (layer == "objectProtection");
            });
            if (it == world.protections.end()) throw Error("No matching protection");
            world.protections.Erase(UIntSize(it - world.protections.begin()));
        }
        else if (layer == "replacement" && id)
        {
            const auto it = std::ranges::find(world.suppressions, id, &Scene::Suppression::tree);
            if (it == world.suppressions.end()) throw Error("No matching replacement");
            world.suppressions.Erase(UIntSize(it - world.suppressions.begin()));
            erase(next.trees);
            const auto pin = std::ranges::find_if(world.protections, [&](const auto& p) { return !p.fixed && p.id == id; });
            if (pin != world.protections.end()) world.protections.Erase(UIntSize(pin - world.protections.begin()));
        }
        else throw Error("Unknown layer");
    }

    auto Input() -> Parameter
    {
        return {"edits", Kind::Array,
            "Ordered recipe edits. IDs are decimal strings except rule nodes. create initializes a world. terrain patches it. "
            "route creates a path with ordered points (id,x,z,y). profile patches it by route. moveAnchor needs route,anchor,x,z. "
            "addAnchor inserts id after another point or appends. zone creates at x,z or patches by id. rules replaces zone nodes "
            "(id,op,a,b,value) in execution order. copyRules copies source rules to zone. sculpt sets a brush disk. keep promotes the eligible tree in signed 4 m cellX,cellZ "
            "to id. suppress hides a site. protect uses a tree id or an object id with fixed=true, plus radius.", true,
            R"({"type":"object","required":["operation"],"additionalProperties":false,"properties":{)"
            R"("operation":{"enum":["create","terrain","sculpt","route","profile","moveAnchor","addAnchor","zone","rules","copyRules","protect","keep","suppress"]},)"
            R"("source":{"type":"string"},)"
            R"("id":{"type":"string"},"route":{"type":"string"},"anchor":{"type":"string"},"after":{"type":"string"},"zone":{"type":"string"},)"
            R"("seed":{"type":"integer"},"base":{"enum":["hills","level","basin"]},"relief":{"type":"number"},)"
            R"("x":{"type":"number"},"z":{"type":"number"},"y":{"type":"number"},"cellX":{"type":"integer"},"cellZ":{"type":"integer"},)"
            R"("mode":{"enum":["raise","smooth","flatten","erode","soil","rock","grass"]},"strength":{"type":"number"},"value":{"type":"number"},)"
            R"("kind":{"enum":["road","lake","river"]},"width":{"type":"number"},"shoulder":{"type":"number"},"grade":{"type":"number"},)"
            R"("crossfall":{"type":"number"},"conform":{"type":"boolean"},"crossing":{"type":"boolean"},"outlet":{"type":"string"},)"
            R"("points":{"type":"array","minItems":2,"maxItems":128,"items":{"type":"object","required":["id","x","z"],"properties":{)"
            R"("id":{"type":"string"},"x":{"type":"number"},"z":{"type":"number"},"y":{"type":"number"}}}},)"
            R"("biome":{"enum":["natural","meadow","spruce","birch","autumn"]},"radius":{"type":"number"},"priority":{"type":"integer"},)"
            R"("age":{"type":"number"},"spacing":{"type":"number"},"moisture":{"type":"number"},"falloff":{"type":"number"},)"
            R"("density":{"type":"number"},"fern":{"type":"boolean"},"fixed":{"type":"boolean"},)"
            R"("nodes":{"type":"array","maxItems":32,"items":{"type":"object","required":["id","op"],"properties":{"id":{"type":"integer"},)"
            R"("op":{"enum":["constant","density","moisture","falloff","multiply","maximum","minimum","invert","threshold","smoothstep"]},)"
            R"("a":{"type":"integer"},"b":{"type":"integer"},"value":{"type":"number"}}}},"ruleVersion":{"const":1}}})", 1, 64};
    }
}
