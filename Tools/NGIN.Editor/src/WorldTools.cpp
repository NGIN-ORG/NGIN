#include "Controller.hpp"
#include <algorithm>
#include <cmath>
#include <format>

namespace NGIN::Editor
{
    namespace WorldTools
    {
        auto Base(const Controller& app, const Scene::Landscape& land, float x, float z) -> float
        {
            const auto& w = land.world;
            if (w.id && w.base == Scene::BaseTerrain::Hills) return Scene::WorldElevation(w.seed, w.relief, x, z);
            if (w.id && w.base == Scene::BaseTerrain::Level) return 0;
            return app.groundHeight ? app.groundHeight(x, z, {}) : 0;
        }

        auto Sample(const Controller& app, const Scene::Landscape& land, float x, float z, float* elevation) -> Scene::Surface
        {
            return land.SampleWorld(x, z, [&](float u, float v) { return Base(app,land,u,v); }, elevation);
        }

        auto Cause(const Scene::Surface& s) -> std::string_view
        {
            if (s.road > 0) return "Road clearance";
            if (s.water > 0) return "Water and bank";
            if (s.exclude) return "Protection or exclusion";
            if (s.fernZone && s.fern > 0) return "Fern habitat";
            if (s.biome == Scene::Biome::Meadow) return "Clearing";
            if (s.forestZone || s.fernZone) return s.score > 0 ? "Habitat" : "Zero suitability";
            return "Base landscape";
        }

        auto Protect(const Session& doc, const Scene::Landscape& land, UInt64 id, bool fixed, float radius)
            -> std::optional<Scene::Protection>
        {
            if (fixed)
            {
                const auto transform = doc.WorldTransform(id);
                if (transform) return Scene::Protection{id, float((*transform)(0,3)), float((*transform)(2,3)), radius, true};
            }
            else
                for (const auto& t : land.trees)
                    if (t.id == id) return Scene::Protection{id, t.x, t.z, radius};
            return {};
        }

        auto Keep(Scene::Landscape& land, int x, int z, UInt64 id, float radius) -> std::string_view
        {
            const auto site = Scene::EvaluateSite(land, x, z);
            if (!site.accepted) return site.reason;
            if (!id || std::ranges::find(land.trees, id, &Scene::TreePlacement::id) != land.trees.end())
                return "Choose an unused tree ID";
            land.trees.PushBack({id, site.site.x, site.site.z, site.species, site.scale, site.site.appearance});
            land.world.suppressions.PushBack({x,z,0,id});
            land.world.protections.PushBack({id,site.site.x,site.site.z,radius});
            return {};
        }

        auto Issue(const Scene::Landscape& land) -> std::string
        {
            const auto& w = land.world;
            for (const auto& r : w.routes)
            {
                if (r.points.Size() < (r.kind == Scene::RouteKind::Lake ? 3 : 2))
                    return r.kind == Scene::RouteKind::Lake ? "Mark at least three lake corners" : "Place the next point";
                for (const auto& p : w.protections)
                    if (const auto d = w.Clearance(r, p); d < 0)
                        return std::format("Route {} overlaps {} {} by {:.2f} m", r.id, p.fixed ? "object" : "tree", p.id, -d);
            }
            if (const auto error = w.Diagnostic(); !error.empty()) return std::string(error);
            return land.Valid() ? "" : "Check placement and tree density";
        }

        namespace
        {
            template<class List>
            auto Find(List& items, UInt64 id) -> decltype(items.data())
            {
                for (auto& item : items) if (item.id == id) return &item;
                return nullptr;
            }

            auto FreeId(const auto& items) -> UInt64
            {
                UInt64 id = 1;
                while (Find(items, id)) ++id;
                return id;
            }

            auto IsPath(Button page) -> bool { return page <= Button::Lake; }

            void Prepare(Scene::Landscape& land)
            {
                if (land.world.id) return;
                land.world.id = 1;
                land.world.seed = 313;
                land.world.base = Scene::BaseTerrain::Hills;
            }

            void Graph(Scene::Zone& zone)
            {
                using enum Scene::RuleOp;
                const auto threshold = zone.rules.Size() && zone.rules[zone.rules.Size()-1].op == Threshold;
                const auto smooth = zone.rules.Size() && zone.rules[zone.rules.Size()-1].op == Smoothstep;
                zone.rules.Clear();
                if (smooth) return;
                zone.rules.PushBack({1,Falloff});
                zone.rules.PushBack({2,Density});
                zone.rules.PushBack({3,Moisture});
                zone.rules.PushBack({4,Multiply,1,2});
                zone.rules.PushBack({5,Multiply,4,3});
                zone.rules.PushBack({6,threshold ? Smoothstep : Threshold,5,0,.32f});
            }

            // Inspector and nudge use the same descriptors. Values are applied
            // only to a detached mutable recipe, never to the live document.
            template<class Land>
            auto Inspect(const Controller& app, Land& land, int step = 0) -> Readout
            {
                const auto& p = app.land.plan;
                auto& w = land.world;
                Readout out;
                using enum Button;
                const auto adjust = [&](std::string_view name, auto& value, float delta, float low, float high,
                                        std::string_view unit = "") {
                    if constexpr (!std::is_const_v<std::remove_reference_t<Land>>)
                    {
                        using V = std::remove_reference_t<decltype(value)>;
                        if constexpr (std::is_same_v<V, bool>) value = step > 0;
                        else value = V(std::clamp(double(value) + double(delta) * step, double(low), double(high)));
                    }
                    out.parameter = std::format("{}   {:.2f}{}", name, float(value), unit);
                };
                if (IsPath(p.page))
                {
                    const auto* path = Find(w.routes, p.route);
                    if (!path || path->kind != Scene::RouteKind(p.page))
                    {
                        out.title = "Click the map to start";
                        out.detail = "Drag a handle to move it";
                        out.actions = {Draw,Move,Next};
                        out.count = 3;
                        return out;
                    }
                    auto& r = *Find(w.routes, p.route);
                    auto* a = Find(r.points, p.anchor);
                    out.title = std::format("{} points    /    {:.1f} m wide", r.points.Size(), r.width);
                    out.detail = !a ? "Select an anchor" : r.conform && r.kind == Scene::RouteKind::Road
                        ? std::format("X {:.1f}   Z {:.1f} m    Follows terrain",a->x,a->z)
                        : std::format("X {:.1f}   Z {:.1f}   Y {:.1f} m", a->x, a->z, a->y);
                    out.actions = {Draw,Next,Insert,Remove};
                    const auto field = p.field % (r.kind == Scene::RouteKind::Road ? 9 : 6);
                    if (field == 0) adjust("Width", r.width, .5f, .25f, 256, " m");
                    if (field == 1) adjust(p.page == Road ? "Shoulder" : "Bank", r.shoulder, .25f, 0, 128, " m");
                    if (field == 2 && a) adjust("Point X", a->x, .25f, -1536, 1536, " m");
                    if (field == 3 && a) adjust("Point Z", a->z, .25f, -2560, 2560, " m");
                    if (field == 4 && a)
                    {
                        adjust("Elevation", a->y, .25f, -4096, 4096, " m");
                        if constexpr (!std::is_const_v<std::remove_reference_t<Land>>)
                            if (r.kind == Scene::RouteKind::Lake) for (auto& item : r.points) item.y = a->y;
                    }
                    if (field == 5 && p.page != Road)
                    {
                        if constexpr (!std::is_const_v<std::remove_reference_t<Land>>)
                        {
                            std::vector<UInt64> choices{0};
                            for (const auto& target : w.routes)
                                if (target.kind != Scene::RouteKind::Road && target.id != r.id) choices.push_back(target.id);
                            const auto i = std::ranges::find(choices,r.outlet)-choices.begin();
                            r.outlet = choices[(i+choices.size()+step)%choices.size()];
                        }
                        out.parameter = r.outlet ? std::format("Outlet    Route {}",r.outlet) : "Outlet    None";
                    }
                    else if (field == 5) adjust("Crossfall", r.crossfall, .01f, -.5f, .5f);
                    if (field == 6) adjust("Max grade", r.grade, .01f, 0, 2);
                    if (field == 7) adjust("Conform", r.conform, 1, 0, 1);
                    if (field == 8) adjust("Crossing", r.crossing, 1, 0, 1);
                }
                else if (p.page == Why)
                {
                    const auto s = Sample(app, land, p.x, p.z);
                    const auto site = Scene::EvaluateSite(land, Scene::HomeCell(p.x), Scene::HomeCell(p.z));
                    constexpr std::string_view types[]{"Spruce","Birch","Maple"};
                    out.title = std::format("{}    /    {:.1f}, {:.1f} m", Cause(s), p.x, p.z);
                    out.detail = std::format("{}   {}    {:.2f} / {:.2f}", types[UIntSize(site.species)],
                                             site.reason, site.probability, site.site.chance);
                    out.parameter = std::format("Ferns  {:.2f}    Forest  {:.2f}", s.fern, s.forestZone ? s.score : 0.f);
                    out.actions = {Keep,Protect};
                    out.count = 2;
                }
                else if (p.page == Habitat || p.page == Rules)
                {
                    out.actions = {Draw,Next,Kind,Remove};
                    auto* z = Find(w.zones, p.zone);
                    if (!z)
                    {
                        out.title = "Select a habitat";
                        out.detail = "Click to place a stand";
                        out.actions = {Draw,Next};
                        out.count = 2;
                        return out;
                    }
                    if (p.page == Rules)
                    {
                        out.actions = {Kind,Next,Habitat};
                        out.count = 3;
                        out.title = "Falloff × density × moisture";
                        out.detail = "Preset adds a threshold";
                        if (z->rules.Size())
                        {
                            out.count = 4;
                            out.actions = {Kind,Next,Change,Habitat};
                            const auto index = p.node % z->rules.Size();
                            auto& n = z->rules[index];
                            float values[32]{};
                            const auto score = z->Evaluate(p.x, p.z, values);
                            out.title = std::format("{}    {}   = {:.2f}", n.id, Operations[UIntSize(n.op)], values[index]);
                            out.detail = std::format("Site  {:.1f}, {:.1f} m      Output  {:.2f}", p.x, p.z, score);
                            const auto field = p.field % (n.b || n.op == Scene::RuleOp::Smoothstep ||
                                                          n.op == Scene::RuleOp::Threshold ? 2 : 1);
                            if (n.b || n.op == Scene::RuleOp::Invert || (field && n.a))
                            {
                                const bool second = field && n.b;
                                auto& target = second ? n.b : n.a;
                                if constexpr (!std::is_const_v<std::remove_reference_t<Land>>)
                                {
                                    for (UIntSize i = 0; i < index; ++i)
                                        if (z->rules[i].id == target)
                                        {
                                            target = z->rules[(i+index+step)%index].id;
                                            break;
                                        }
                                }
                                out.parameter = std::format("Input {}    Rule {}", second ? "B" : "A", target);
                            }
                            else if (n.op == Scene::RuleOp::Smoothstep)
                                adjust("Lower edge", n.value, .05f, 0, .99f);
                            else if (n.op == Scene::RuleOp::Threshold || n.op == Scene::RuleOp::Constant)
                                adjust("Value", n.value, .05f, 0, 1);
                            else if (n.op == Scene::RuleOp::Density) adjust("Density", z->density, .05f, 0, 1);
                            else if (n.op == Scene::RuleOp::Moisture) adjust("Moisture", z->moisture, .05f, 0, 1);
                            else if (n.op == Scene::RuleOp::Falloff) adjust("Falloff", z->falloff, .5f, 0, z->radius, " m");
                        }
                        return out;
                    }
                    constexpr std::string_view names[]{"Natural","Clearing","Spruce","Birch","Maple"};
                    out.title = std::format("{}    /    {:.1f} m radius", z->fern ? "Ferns" : names[UIntSize(z->biome)], z->radius);
                    out.detail = std::format("Density {:.0f}%    Age {:.2f}×", z->density * 100, z->age);
                    switch (p.field % 7)
                    {
                        case 0: adjust("Radius", z->radius, 1, std::max(.05f,z->falloff), 4096, " m"); break;
                        case 1: adjust("Density", z->density, .05f, 0, 1); break;
                        case 2: adjust("Falloff", z->falloff, .5f, 0, z->radius, " m"); break;
                        case 3: adjust("Moisture", z->moisture, .05f, 0, 1); break;
                        case 4: adjust("Spacing", z->spacing, .25f, 0, 3, " m"); break;
                        case 5: adjust("Age", z->age, .1f, .25f, 2.5f); break;
                        case 6: adjust("Priority", z->priority, 1, -4096, 4096); break;
                    }
                }
                else if (p.page == Shape)
                {
                    out.actions = {Kind,Next,Remove};
                    out.count = 3;
                    constexpr std::string_view names[]{"Raise / lower","Smooth","Flatten","Erode","Soil","Rock","Grass"};
                    out.title = std::format("{}    /    {} layers", names[UIntSize(p.brush)], w.sculpts.Size());
                    out.detail = "Click to stamp, drag to aim";
                    if (auto* s = Find(w.sculpts, p.sculpt))
                    {
                        if (p.field % 3 == 0) adjust("Radius", s->radius, 1, .05f, 4096, " m");
                        if (p.field % 3 == 1) adjust("Strength", s->strength, .05f, 0, 1);
                        if (p.field % 3 == 2) adjust("Height", s->value, .25f, -4096, 4096, " m");
                    }
                }
                else
                {
                    out.actions = {Kind,Shape};
                    out.count = 2;
                    constexpr std::string_view names[]{"Basin","Hills","Level"};
                    out.title = w.id ? std::format("{}    /    Seed {}", names[UIntSize(w.base)], w.seed) : "New rolling landscape";
                    out.detail = w.id ? "Type changes base terrain" : "Use Type to create";
                    if (p.field % 2 == 0) adjust("Relief", w.relief, .1f, 0, 8);
                    else adjust("Seed", w.seed, 1, 0, 4294967040.f);
                }
                return out;
            }
        }

        auto Read(const Controller& app) -> Readout { return Inspect(app, app.SurfacePreview()); }
    }

    void Controller::PlanControls(Rect p)
    {
        using enum WorldTools::Button;
        const auto x = p.x + 12, w = p.w - 24;
        const auto& plan = land.plan;
        const auto ui = WorldTools::Read(*this);
        const auto size = WorldTools::Side(w, p.h);
        const auto add = [&](WorldTools::Button tool, float u, float v, float width, bool enabled = true) {
            controls.PushBack({Action::WorldTool, UInt64(tool), {x+u,p.y+v,width,26}, !Playing() && enabled});
        };
        for (UInt64 i = 0; i < 5; ++i) add(WorldTools::Button(i), w*i/5, 9, w/5);
        for (UInt64 i = 0; i < 4; ++i) add(WorldTools::Button(5+i), w*i/4, 38, w/4, i < 3 || !plan.draft);
        controls.PushBack({Action::Surface,0,{x+(w-size)*.5f,p.y+74,size,size},!Playing() && !plan.before});
        const float row = size + 131;
        for (unsigned i = 0; i < ui.count; ++i)
            add(ui.actions[i], w*i/ui.count, row, w/ui.count, !plan.before);
        if (!ui.parameter.empty() && plan.page != Why)
        {
            add(Property, 0, row+30, w-66, !plan.before);
            add(Less, w-63, row+30, 30, !plan.before);
            add(More, w-31, row+30, 31, !plan.before);
        }
        controls.PushBack({Action::TerrainMode,0,{x,p.y+row+61,w-105,26},!Playing() && landscapeSupported});
        controls.PushBack({Action::MapOrigin,0,{x+w-101,p.y+row+61,52,26},!Playing()});
        controls.PushBack({Action::MapCamera,0,{x+w-48,p.y+row+61,48,26},!Playing()});
        add(Before,0,row+127,w/3,bool(plan.draft));
        add(Cancel,w/3,row+127,w/3,bool(plan.draft));
        add(Apply,2*w/3,row+127,w/3,plan.draft && !plan.blocked && Document().Revision() == plan.revision);
    }

    void Controller::Propose(Scene::Landscape next)
    {
        auto& p = land.plan;
        if (!p.draft) p.revision = Document().Revision();
        p.issue = WorldTools::Issue(next);
        p.blocked = !p.issue.empty();
        p.draft = std::move(next);
        p.before = false;
        message = p.blocked ? p.issue : "Landscape proposal    /    Enter to keep    Esc to cancel";
    }

    void Controller::PlanCommand(WorldTools::Button button)
    {
        using enum WorldTools::Button;
        using namespace WorldTools;
        if (Playing() || camera.orthographic) return;
        auto& p = land.plan;
        land.running = false;
        if (button == Classic)
        {
            if (p.draft) { message = "Apply or cancel the proposal first"; return; }
            p.open = false;
            return;
        }
        p.open = true;
        if (button == Open)
        {
            p.page = Document().Document().landscape.world.id ? Road : Ground;
            return;
        }
        if (button == Apply || button == Cancel)
        {
            if (!p.draft) return;
            if (button == Apply)
            {
                if (p.revision != Document().Revision()) { message = "Scene changed. Cancel this proposal"; return; }
                if (p.blocked) { message = p.issue; return; }
                if (!this->Apply(m_scene->session.SetLandscape(*p.draft))) return;
            }
            p.draft.reset();
            p.issue.clear();
            p.before = p.drawing = p.inserting = p.blocked = false;
            message = button == Apply ? "Landscape applied" : "Proposal discarded";
            return;
        }
        if (button == Before)
        {
            if (p.draft) p.before = !p.before;
            return;
        }
        if (button <= Ground)
        {
            p.page = button;
            p.field = p.node = 0;
            p.drawing = p.inserting = false;
            const auto& world = PlanPreview().world;
            if (IsPath(button))
            {
                p.route = p.anchor = 0;
                auto best = std::numeric_limits<double>::infinity();
                for (const auto& route : world.routes)
                    if (route.kind == Scene::RouteKind(button))
                        for (const auto& point : route.points)
                        {
                            const auto d = std::hypot(point.x-land.center.X(), point.z-land.center.Y());
                            if (d < best) { best = d; p.route = route.id; p.anchor = point.id; }
                        }
                p.drawing = !p.route;
            }
            if ((button == Habitat || button == Rules) && !Find(world.zones,p.zone) && world.zones.Size())
            {
                const auto nearest = std::ranges::min_element(world.zones, {}, [&](const auto& z) {
                    return std::hypot(z.x-p.x,z.z-p.z);
                });
                p.zone = nearest->id;
            }
            return;
        }
        if (p.before) return;
        if (button == Property) { ++p.field; return; }
        if (button == Move || button == Draw || button == Insert)
        {
            p.drawing = button == Draw;
            p.inserting = button == Insert;
            if (button == Draw) p.route = p.anchor = p.zone = 0;
            return;
        }
        auto next = PlanPreview();
        auto& world = next.world;
        auto* route = Find(world.routes,p.route);
        auto* zone = Find(world.zones,p.zone);
        if (button == Next)
        {
            const auto cycle = [](const auto& items, UInt64& id) {
                if (!items.Size()) return;
                const auto* at = Find(items,id);
                id = items[at ? (UIntSize(at - items.data()) + 1) % items.Size() : 0].id;
            };
            if (IsPath(p.page) && route) cycle(route->points,p.anchor);
            else if (p.page == Rules) ++p.node;
            else if (p.page == Shape) cycle(world.sculpts,p.sculpt);
            else cycle(world.zones,p.zone);
            return;
        }
        if (button == Keep)
        {
            if (!world.id || !next.Valid()) { message = "Finish a valid world before promoting a tree"; return; }
            const auto result = WorldTools::Keep(next, Scene::HomeCell(p.x), Scene::HomeCell(p.z), FreeId(next.trees),1.5f);
            if (!result.empty()) { message = std::format("Cannot keep tree    /    {}",result); return; }
        }
        else if (button == Protect)
        {
            const auto pin = WorldTools::Protect(Document(), next, Document().Selected(), true, 1.5f);
            if (!pin) { message = "Select a landmark in the hierarchy first"; return; }
            Prepare(next);
            world.protections.PushBack(*pin);
        }
        else if (button == Remove)
        {
            const auto erase = [](auto& items, UInt64 id) {
                if (const auto* target = Find(items,id)) items.Erase(UIntSize(target-items.data()));
            };
            if (IsPath(p.page) && route)
            {
                if (route->points.Size() <= (p.page == Lake ? 3 : 2)) { erase(world.routes,p.route); p.route = 0; }
                else erase(route->points,p.anchor);
                p.anchor = p.route ? route->points[0].id : 0;
                p.field = 0;
            }
            else if (p.page == Habitat) { erase(world.zones,p.zone); p.zone = 0; }
            else if (p.page == Shape) { erase(world.sculpts,p.sculpt); p.sculpt = 0; }
            else return;
        }
        else if (button == Change && p.page == Rules && zone && zone->rules.Size())
        {
            using enum Scene::RuleOp;
            auto& n = zone->rules[p.node % zone->rules.Size()];
            switch (n.op)
            {
                case Density: n.op = Moisture; break;
                case Moisture: n.op = Falloff; break;
                case Falloff: n.op = Constant; n.value = .5f; break;
                case Constant: n.op = Density; break;
                case Multiply: n.op = Maximum; break;
                case Maximum: n.op = Minimum; break;
                case Minimum: n.op = Multiply; break;
                case Threshold: n.op = Smoothstep; n.value = std::min(n.value,.99f); break;
                case Smoothstep: n.op = Invert; break;
                case Invert: n.op = Threshold; break;
            }
            p.field = 0;
        }
        else if (button == Kind)
        {
            if (p.page == Shape) { p.brush = Scene::SculptMode((int(p.brush)+1)%7); p.sculpt = 0; return; }
            if (p.page == Habitat && zone)
            {
                if (zone->fern) { zone->fern = false; zone->biome = Scene::Biome::Natural; }
                else if (zone->biome == Scene::Biome::Autumn) zone->fern = true;
                else zone->biome = Scene::Biome(int(zone->biome)+1);
            }
            else if (p.page == Rules && zone) { Graph(*zone); p.node = zone->rules.Size() ? unsigned(zone->rules.Size()-1) : 0; }
            else if (p.page == Ground)
            {
                if (!world.id) Prepare(next);
                else world.base = Scene::BaseTerrain((int(world.base)+1)%3);
            }
            else return;
        }
        else if (button == Less || button == More)
        {
            Prepare(next);
            if (Inspect(*this,next,button == More ? 1 : -1).parameter.empty()) return;
        }
        else return;
        Propose(std::move(next));
    }

    void Controller::PlanStamp(Math::Vector2D point)
    {
        using enum WorldTools::Button;
        using namespace WorldTools;
        auto& p = land.plan;
        if (p.before || std::abs(point.X()) > 1536 || std::abs(point.Y()) > 2560) return;
        auto& next = land.preview;
        auto& world = next.world;
        if (p.page == Rules && !m_drag.id)
        {
            const RuleRows rows(p,world,float(m_drag.box.width));
            if (rows.zone)
            {
                const auto n = (mouse.Y()-m_drag.box.y-rows.top)/rows.pitch;
                if (n >= 0 && n < rows.end-rows.first)
                {
                    p.node = unsigned(rows.first+n);
                    p.field = 0;
                }
                return;
            }
        }
        p.x = float(point.X());
        p.z = float(point.Y());
        if (p.page == Why)
        {
            const auto s = Sample(*this, next, p.x, p.z);
            p.zone = s.fernZone ? s.fernZone : s.forestZone;
        }
        if (p.page == Why || p.page == Rules || p.page == Ground) return;
        Prepare(next);
        const auto distance = [&](const auto& item) { return std::hypot(item.x-p.x,item.z-p.z); };
        const auto radius = m_drag.id ? 1.5f : float(9*land.extent/m_drag.box.width);
        if (IsPath(p.page))
        {
            auto* route = Find(world.routes,p.route);
            if (!land.grabbed)
            {
                float best = radius;
                for (auto& r : world.routes)
                {
                    if (r.kind != Scene::RouteKind(p.page)) continue;
                    for (auto& a : r.points)
                        if (distance(a) <= best)
                        {
                            best = distance(a);
                            route = &r;
                            p.route = r.id;
                            p.anchor = a.id;
                            land.grabbed = a.id;
                            land.grabOffset = Math::Vector2D{a.x,a.z} - point;
                        }
                }
                if (land.grabbed) { p.drawing = p.inserting = false; return; }
                if (!route || route->kind != Scene::RouteKind(p.page))
                {
                    p.route = FreeId(world.routes);
                    p.drawing = true;
                    Scene::Route r;
                    r.id = p.route;
                    r.kind = Scene::RouteKind(p.page);
                    world.routes.PushBack(std::move(r));
                    route = Find(world.routes,p.route);
                }
                auto& anchors = route->points;
                if (anchors.Size() >= 128) { message = "Anchor limit reached"; return; }
                const auto* previous = Find(anchors,p.anchor);
                const auto pos = p.inserting && previous ? UIntSize(previous-anchors.data()) + 1 : anchors.Size();
                auto y = this->Ground(p.x,p.z);
                if (p.page == Lake && anchors.Size()) y = anchors[0].y;
                if (p.page == River && pos) y = std::min(y,anchors[pos-1].y-.05f);
                p.anchor = land.grabbed = FreeId(anchors);
                land.grabOffset = {};
                anchors.PushBack({p.anchor,p.x,p.z,y});
                std::rotate(anchors.begin()+pos,anchors.end()-1,anchors.end());
                p.inserting = false;
                m_moved = true;
            }
            if (route)
                if (auto* a = Find(route->points,p.anchor))
                {
                    const auto q = point + land.grabOffset;
                    if (std::hypot(q.X()-a->x,q.Y()-a->z) < .001) return;
                    a->x = float(q.X());
                    a->z = float(q.Y());
                    m_moved = true;
                }
            return;
        }
        if (p.page == Habitat)
        {
            if (!land.grabbed && !p.drawing)
            {
                float best = radius;
                for (auto& z : world.zones)
                    if (distance(z) <= best)
                    {
                        best = distance(z);
                        p.zone = land.grabbed = z.id;
                        land.grabOffset = Math::Vector2D{z.x,z.z} - point;
                    }
                if (land.grabbed) return;
            }
            if (!land.grabbed)
            {
                p.zone = land.grabbed = FreeId(world.zones);
                Scene::Zone z;
                z.id = p.zone;
                z.biome = Scene::Biome::Birch;
                z.radius = 8; z.falloff = 3; z.density = .75f; z.moisture = .8f;
                world.zones.PushBack(std::move(z));
                land.grabOffset = {};
                p.drawing = false;
                m_moved = true;
            }
            auto& z = *Find(world.zones,p.zone);
            const auto q = point + land.grabOffset;
            if (std::hypot(q.X()-z.x,q.Y()-z.z) < .001) return;
            z.x = float(q.X());
            z.z = float(q.Y());
        }
        else if (p.page == Shape)
        {
            if (!land.grabbed)
            {
                const auto* prior = Find(world.sculpts,p.sculpt);
                Scene::Sculpt stamp;
                if (prior && prior->mode == p.brush) stamp = *prior;
                stamp.id = p.sculpt = land.grabbed = FreeId(world.sculpts);
                stamp.mode = p.brush;
                if (stamp.mode == Scene::SculptMode::Flatten && !prior) stamp.value = this->Ground(p.x,p.z);
                world.sculpts.PushBack(stamp);
            }
            auto& stamp = *Find(world.sculpts,p.sculpt);
            stamp.x = p.x; stamp.z = p.z;
        }
        m_moved = true;
    }
}
