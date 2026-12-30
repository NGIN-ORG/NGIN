#include <NGIN/Scene/Document.hpp>
#include <NGIN/Scene/Placement.hpp>
#include <NGIN/IO/FileView.hpp>

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
    using namespace NGIN;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Read(std::string_view text) -> Scene::Document
    {
        auto result = Scene::Parse(text);
        if (!result) throw std::runtime_error(result.error().CStr());
        return std::move(*result);
    }

    void Fixture(const char* path, const Assets::PackView& pack, UInt64 mesh)
    {
        IO::FileView file;
        Check(file.Open(IO::Path(path)).has_value(), "Cannot map scene fixture");
        auto scene = Read({reinterpret_cast<const char*>(file.Data().data()), file.Data().size()});
        Check(Scene::Validate(scene, &pack).has_value(), "Fixture did not bind to pack");
        auto& object = scene.objects[scene.objects.Size() - 1];
        Check(object.mesh.value == mesh, "Wrong mesh in scene");
        for (auto invalid : {201, 404})
        {
            object.mesh.value = invalid;
            Check(!Scene::Validate(scene, &pack), "Accepted wrong-kind or absent mesh");
        }
    }

    void Rendering()
    {
        using namespace Scene;
        auto scene = Read(R"({"version":1,"objects":[],"renderProfile":{"indirect":"surface","aa":"spatial"}})");
        Check(scene.Rendering() == RenderProfile{"surface", "spatial"}, "Legacy rendering profile changed");
        RenderProfile profile{"surface", "quality", true, 512, 7};
        profile.surface = {SurfaceModel::Patches, SurfaceFilter::Spatial, 8, 64, true};
        Check(scene.SetRendering(profile).has_value() && scene.Rendering() == profile, "Patch settings lost");
        profile.surface.history = 0;
        Check(!scene.SetRendering(profile), "Invalid patch history");
        profile.surface = {.model=SurfaceModel::Atlas, .batches=12, .slices=4};
        Check(scene.SetRendering(profile).has_value() && scene.Rendering() == profile, "Atlas settings lost");
        profile.indirect = "probes";
        Check(!scene.SetRendering(profile), "Surface settings on unrelated method");
        for (const auto* invalid : {
                 R"({"model":"atlas","batches":8,"slices":3})",
                 R"({"model":"atlas","batches":4294967297,"slices":2})",
                 R"({"model":"patches","filter":"stable","history":96,"rays":0,"accumulation":"live"})",
                 R"({"model":"patches","filter":"bad","history":96,"rays":2,"accumulation":"live"})",
                 R"({"model":"atlas","batches":8,"slices":2,"extra":1})"})
            Check(!Parse(std::string(R"({"version":1,"objects":[],"renderProfile":{"indirect":"surface","aa":"spatial","surface":)") +
                         invalid + "}}"), "Invalid surface options parsed");
    }

    void RoundTrip()
    {
        auto scene = Read(R"({
            "version":1,"name":"The\u0020grove","objects":[
                {"id":18446744073709551615,"parent":3,"mesh":101,"name":"Tree \"A\"","future":{"label":"a\"b","flags":[1,true,null]}},
                {"id":3,"name":{"other":true}}
            ],"editor\u0020view": {"grid":0.25}
        })");
        Check(scene.objects[0].id == UINT64_MAX && scene.objects[1].local(2, 2) == 1, "ID or default transform");
        Check(scene.Name() == "The grove" && scene.objects[0].Name() == "Tree \"A\"" &&
              scene.objects[1].Name().empty(), "Decoded authoring names");
        std::swap(scene.objects[0], scene.objects[1]);
        auto& local = scene.objects[1].local;
        local(0, 0) = -2;
        local(1, 2) = std::nextafter(0.125, 1.);
        local(2, 3) = 10000000000.125;
        scene.objects[1].tint = {{0, 1, .34f, .52f}};
        auto bytes = Scene::Serialize(scene);
        Check(bytes.has_value(), "Save failed");
        const std::string_view text{bytes->Data(), bytes->Size()};
        Check(text.contains(R"("editor\u0020view": {"grid":0.25})") &&
              text.contains(R"("name":"The\u0020grove")") && text.contains(R"("name":{"other":true})") &&
              text.contains(R"("future":{"label":"a\"b","flags":[1,true,null]})") &&
              text.find("future") > text.find("18446744073709551615"), "Lost or moved authoring data");
        const auto loaded = Read(text);
        const auto& object = loaded.objects[1];
        Check(object.tint == scene.objects[1].tint && loaded.objects[0].tint == Scene::Tint{}, "Tint round trip");
        Check(object.Name() == "Tree \"A\"" && loaded.objects[0].Name().empty(), "Name did not follow its object");
        Check(object.id == UINT64_MAX && object.parent == 3 && object.mesh.value == 101, "Changed references");
        for (UIntSize i = 0; i < 12; ++i) Check(object.local.Data()[i] == local.Data()[i], "Changed local transform");
        auto renamed = loaded;
        Check(renamed.objects[0].SetName("Branch").has_value(), "Replace non-string name");
        Check(renamed.objects[1].SetName("new\n\"tree\"").has_value(), "Escape name");
        Check(!renamed.objects[1].SetName("\xff"), "Accepted invalid UTF-8");
        const auto renamedBytes = Scene::Serialize(renamed);
        Check(renamedBytes && renamedBytes->View().contains(R"("future":{"label":"a\"b","flags":[1,true,null]})"),
              "Rename lost authoring data");
        const auto readBack = Read(renamedBytes->View());
        Check(readBack.objects[0].Name() == "Branch" && readBack.objects[1].Name() == "new\n\"tree\"" &&
              object.Name() == "Tree \"A\"", "Rename was not isolated or round-trippable");
        auto annotated = readBack;
        auto& item = annotated.objects[1];
        Check(item.Annotation("future") == R"({"label":"a\"b","flags":[1,true,null]})", "Borrow annotation");
        Check(item.SetAnnotation("editor.link", R"({"id":18446744073709551615})").has_value() &&
              item.Annotation("editor.link") == R"({"id":18446744073709551615})", "Read editor data");
        Check(!item.SetAnnotation("editor.link", R"(1,"mesh":99)") && !item.SetAnnotation("id", "3") &&
              !item.SetAnnotation("requires", "[]") && !item.SetAnnotation("name", "{}") &&
              item.Annotation("editor.link") == R"({"id":18446744073709551615})", "Inject object members");
        Check(item.SetAnnotation("future", "[]").has_value() && item.SetAnnotation("editor.link", {}).has_value() &&
              item.SetName("New name").has_value(), "Replace or remove annotation");
        const auto edited = Read(Scene::Serialize(annotated)->View());
        Check(edited.objects[1].Name() == "New name" && edited.objects[1].Annotation("future") == "[]" &&
              edited.objects[1].Annotation("editor.link").empty(), "Annotation edit lost neighboring fields");
        local(1, 2) = std::numeric_limits<double>::quiet_NaN();
        Check(!Scene::Serialize(scene), "Saved invalid transform");
    }

    void Lights()
    {
        const auto legacy = Read(R"({"version":1,"objects":[]})");
        Check(!Scene::Serialize(legacy)->View().contains("lights"), "Empty lights changed legacy JSON");
        auto scene = Read(R"({"version":1,"objects":[],"lights":[{"id":65535},{"id":1,"spot":true,
            "position":[-1,2.4,0],"color":[0.05,1,1.3],"direction":[0.1,-2,0],"intensity":0,
            "inner":0,"outer":43,"range":6,"radius":0.04,"shadow":true,"circuit":2,"enabled":false}]})");
        Check(scene.lights.Size() == 2 && scene.lights[0].enabled && !scene.lights[0].spot &&
              !scene.lights[1].enabled && scene.lights[1].spot && scene.lights[1].shadow &&
              scene.lights[1].circuit == 2 && scene.lights[1].intensity == 0, "Incorrect light defaults or flags");
        const auto saved = Scene::Serialize(scene);
        Check(saved && Read(saved->View()).lights[1] == scene.lights[1], "Light round trip changed fields");
        for (auto list : {"null", "[{}]", R"([{"id":0}])", R"([{"id":65536}])", R"([{"id":1},{"id":1}])",
                          R"([{"id":2,"color":[-1,1,1]}])", R"([{"id":3,"direction":[0,0,0]}])",
                          R"([{"id":2,"position":[1,2]}])", R"([{"id":2,"intensity":-0.1}])",
                          R"([{"id":3,"inner":30}])", R"([{"id":4,"outer":90}])", R"([{"id":2,"range":0}])",
                          R"([{"id":5,"radius":6}])", R"([{"id":1,"enabled":0}])", R"([{"id":1,"typo":1}])"})
            Check(!Scene::Parse(std::string(R"({"version":1,"objects":[],"lights":)") + list + "}"), "Invalid light accepted");
        scene.lights[1].intensity = std::numeric_limits<float>::quiet_NaN();
        Check(!Scene::Serialize(scene), "Nonfinite intensity serialized");
        scene.lights.Clear();
        for (unsigned id = 1; id <= Scene::MaxLights; ++id) scene.lights.PushBack(Scene::Light{id});
        Check(Scene::Validate(scene).has_value(), "Rejected 512 lights");
        scene.lights.PushBack(Scene::Light{65535});
        Check(!Scene::Validate(scene), "Accepted 513 lights");
    }

    void PostProcessing()
    {
        const auto legacy = Read(R"({"version":1,"objects":[]})");
        Check(legacy.postProcessing == Scene::PostProcessing{} &&
              !Scene::Serialize(legacy)->View().contains("postProcessing"), "Default settings changed legacy scene JSON");
        auto doc = Read(R"({"version":1,"objects":[],"postProcessing":{"tone":"agx","automatic":true},"project":"demo"})");
        auto& p = doc.postProcessing;
        Check(p.tone == Scene::ToneMapper::AgX && p.automatic && p.temperature == 6500 && p.centerWeighted,
              "Missing post-processing fields should inherit defaults");
        p = {Scene::ToneMapper::ACES2, -2.35f, true, false, -10, 4, .05f, 20, 0, 100, .25f,
             4200, -.2f, .8f, 1.4f, .75f, .125f};
        const auto saved = Scene::Serialize(doc);
        Check(saved && saved->View().contains(R"("tone":"aces2")"), "Tone name lost on save");
        const auto loaded = Read(saved->View());
        Check(loaded.postProcessing == p && loaded.authoring.Annotation("project") == R"("demo")",
              "Post-processing round trip changed settings or annotations");
        p.ev = std::numeric_limits<float>::quiet_NaN();
        Check(!Scene::Serialize(doc), "Serialized non-finite compensation");
        p = {};
        p.tone = Scene::ToneMapper(99);
        Check(!Scene::Serialize(doc), "Serialized unknown tone mapper");
    }

    void Landscape()
    {
        Scene::Document doc;
        auto& surface = doc.landscape;
        surface.strokes.PushBack({0,0,4,.2f,1,false,Scene::Biome::Birch});
        surface.trees.PushBack({UINT64_MAX,511.99997f,-512,Scene::Tree::Maple,1.3f});
        Check(surface.Valid() && surface.Sample(0,0).biomeWeight == 1 && surface.Sample(3,0).biomeWeight < .5f &&
              surface.Sample(4,0).biome == Scene::Biome::Natural, "Biome falloff");
        const auto loaded = Read(Scene::Serialize(doc)->View());
        Check(loaded.landscape.strokes[0] == surface.strokes[0] && loaded.landscape.trees[0] == surface.trees[0],
              "Changing biome or tree identity on save");
        surface.trees.PushBack({UINT64_MAX,0,0});
        Check(!surface.Valid(), "Duplicate tree ID");
        surface.trees.PopBack();
        for (UInt64 i = 1; i <= 8; ++i) surface.trees.PushBack({i,0,F32(i)});
        Check(surface.Valid(), "Rejected complete cell");
        surface.trees.PushBack({9,1,1});
        Check(!surface.Valid(), "Tree capacity exceeded");
        surface.trees[9].x = 16;
        Check(surface.Valid(), "Neighboring cell leaked capacity");
        surface.trees[9].x = 512;
        Check(!Scene::Serialize(doc), "Tree outside world");
        Check(!Scene::Parse(R"({"version":1,"objects":[],"landscape":{"trees":[{"id":1,"species":"unknown","x":0,"z":0,"scale":1}]}})"),
              "Unknown species");
    }

    void WorldRoundTrip()
    {
        auto scene = Read(R"({
            "version":2,"objects":[{"id":8002,"name":"Cabin"}],"survey":{"revision":4},
            "landscape":{
                "trees":[{"id":9821,"species":"maple","x":0.25,"z":0.25,"scale":1,"appearance":4294967295}],
                "world":{
                    "id":18446744073709551615,"seed":4294967295,"base":"hills","relief":0.83,
                    "sculpts":[{"id":12,"x":17,"z":3,"mode":"raise","radius":8,"value":3,"strength":0.75}],
                    "routes":[{"id":120,"kind":"road","points":[{"id":1,"x":-32,"z":-13},{"id":2,"x":-14,"z":-8},
                              {"id":3,"x":0,"z":-9},{"id":4,"x":14,"z":-7},{"id":5,"x":32,"z":-13}]}],
                    "zones":[{"id":22,"x":7,"z":11,"radius":12,"falloff":3,"moisture":0.8,"density":0.75,
                              "fern":true,"priority":-2,"rules":[{"id":5,"op":"density"},{"id":7,"op":"moisture"},
                              {"id":8,"op":"multiply","a":5,"b":7}]}],
                    "protections":[{"id":9821,"x":0.25,"z":0.25},{"id":8002,"fixed":true,"x":17,"z":3,"radius":2}],
                    "suppressions":[{"x":-1,"z":-2,"tree":9821}]
                }
            }
        })");
        auto& land = scene.landscape;
        auto& world = land.world;
        const auto recipe = Scene::SerializeWorld(world);
        Check(recipe && Scene::ParseWorld(recipe->View()).value() == world && world.id == UINT64_MAX &&
              world.seed == UINT32_MAX && world.base == Scene::BaseTerrain::Hills, "Directed recipe did not round trip");
        const auto saved = Scene::Serialize(scene);
        Check(saved && saved->View().contains(R"("survey":{"revision":4})"), "Lost scene annotation in v2");
        const auto copy = Read(saved->View());
        Check(copy.landscape.world == world && copy.landscape.trees[0].appearance == UINT32_MAX &&
              Scene::Serialize(copy)->View() == saved->View(), "Scene v2 canonical round trip");
        Scene::Document assigned;
        assigned = copy;
        Check(copy.landscape.world == world && assigned.landscape.world == world,
              "Copy assignment moved nested route points or rule nodes out of a scene");
        assigned.landscape.world.routes[0].points[0].x += 1;
        assigned.landscape.world.zones[0].rules[0].op = Scene::RuleOp::Falloff;
        Check(copy.landscape.world == world && assigned.landscape.world != world,
              "Preview edits leaked back into the authored recipe");
        Check(land.Sample(17, 3).raise == 0 && land.Sample(17, 6).raise > 0, "Fixed landmark did not protect pad");
        Check(land.Sample(2, -8).road == 1 && land.Sample(2, 8).fern == .6f, "Original bend and habitat");
        auto& bend = world.routes[0].points[2];
        bend.z = 0;
        Check(!world.Valid() && !Scene::Serialize(scene) && world.Clearance(world.routes[0], world.protections[0]) < 0,
              "Road intersected protected maple");
        bend.z = 9;
        Check(world.Valid() && land.Sample(2, 8).road == 1 && land.Sample(2, 8).fern == 0 &&
              land.Sample(2, -8).road == 0, "Moved road failed to clear fern field");
        scene.objects[0].id = 8003;
        Check(!Scene::Validate(scene), "Orphaned landmark");
        scene.objects[0].id = 8002;
        land.trees[0].x += 1;
        Check(!land.Valid(), "Orphaned protected tree");
        land.trees[0].x -= 1;
        world.suppressions[0].tree = 888;
        Check(!land.Valid(), "Missing promoted tree");
        world.suppressions[0].tree = 9821;
        land.trees.PushBack({77, -1536, 2559, Scene::Tree::Birch, .6f, 100});
        Check(land.Valid(), "Clipped authored tree to legacy extent");
        land.trees[1].z = 2560;
        Check(!land.Valid(), "World ownership must be half open");
    }

    void WorldFields()
    {
        using namespace Scene;
        Scene::Landscape land;
        auto& w = land.world;
        w.id = 42;
        w.base = BaseTerrain::Level;
        w.sculpts.PushBack({1, SculptMode::Raise, 0, 0, 8, 4});
        w.sculpts.PushBack({2, SculptMode::Flatten, 0, 0, 8, 12, .5f});
        Check(land.Sample(0, 0, 10).raise == 3 && land.Sample(8, 0, 10).raise == 0, "Layer order or footprint");
        w.sculpts.PushBack({3, SculptMode::Erode, 0, 0, 8, .5f});
        Check(land.Sample(0, 0, 10, 11).raise == 1.5f && land.Sample(0, 0, 10, 20).raise == 3, "Erosion talus");
        w.sculpts.PushBack({4, SculptMode::Smooth});
        w.sculpts.PushBack({5, SculptMode::Rock});
        w.sculpts.PushBack({6, SculptMode::Grass, 0, 0, 8, 1, .25f});
        const auto paint = land.Sample(0, 0, 10, 11);
        Check(paint.raise == 1 && paint.rock == .75f && paint.grass == .25f && paint.soil == 0, "Smooth and paint");
        w.zones.PushBack({.id = 101, .biome = Biome::Birch, .priority = -1});
        w.zones.PushBack({.id = 102, .biome = Biome::Spruce, .falloff = 4, .density = .75f, .moisture = .8f,
                          .age = .65f, .spacing = 2.75f});
        w.zones.PushBack({.id = 103, .density = .4f, .fern = true});
        auto& zone = w.zones[1];
        auto& graph = zone.rules;
        graph.PushBack({11, RuleOp::Density});
        graph.PushBack({12, RuleOp::Moisture});
        graph.PushBack({13, RuleOp::Multiply, 11, 12});
        graph.PushBack({14, RuleOp::Falloff});
        graph.PushBack({15, RuleOp::Minimum, 13, 14});
        float trace[32]{};
        const auto s = land.Sample(10, 0);
        Check(w.Valid() && s.forestZone == 102 && s.fernZone == 103 && s.fern == .4f && s.score == .5f &&
              s.spacing == 2.75f && s.biome == Biome::Spruce && zone.Evaluate(10, 0, trace) == .5f &&
              trace[2] == .6f && zone.Evaluate(12, 0) == 0, "Field graph, priority or falloff");
        graph.PushBack({16, RuleOp::Smoothstep, 11, 0, .5f});
        Check(w.Valid() && zone.Evaluate(10, 0) == .5f &&
              ParseWorld(SerializeWorld(w)->View()).value() == w, "Parameterized habitat ramp");
        zone.ruleVersion = 2;
        Check(!w.Valid() && !SerializeWorld(w) && zone.Evaluate(10, 0) == 0, "Executed unsupported rules");
        zone.ruleVersion = 1;
        graph[5].value = 1;
        Check(!w.Valid(), "Accepted empty smoothstep interval");
        graph[5].value = .5f;
        graph[0] = {11, RuleOp::Invert, 15};
        Check(!w.Valid(), "Accepted cyclic graph");
        graph[0] = {11, RuleOp::Constant, 0, 0, .6f};
        for (UInt32 i = 17; i <= 42; ++i) graph.PushBack({i, RuleOp::Invert, i - 1});
        Check(w.Valid(), "Rejected 32-node graph");
        graph.PushBack({43, RuleOp::Threshold, 42, 0, .8f});
        Check(!w.Valid(), "Unbounded graph");
    }

    void WaterAndRoads()
    {
        using namespace Scene;
        Scene::Landscape land;
        auto& w = land.world;
        w.id = 7;
        Route road{.id = 1, .crossfall = .1f, .conform = false};
        road.points.PushBack({1, -8, 0, 2});
        road.points.PushBack({2, 8, 0, 3});
        w.routes.PushBack(road);
        Check(w.Valid() && land.Sample(0, 1, 1).raise == 1.4f && land.Sample(0, 2.5f).road == .5f &&
              !land.Sample(0, 3).exclude, "Road profile or shoulder");
        w.routes[0].grade = .05f;
        Check(!w.Valid(), "Ignored grade limit");
        w.routes[0].grade = .15f;
        auto incline = road;
        incline.points[1] = {2, 8, 24, 6};
        int pieces{};
        incline.VisitSegments([&](const Anchor& a, const Anchor& b) {
            Check(std::abs(a.y - b.y) <= incline.grade * std::hypot(a.x - b.x, a.z - b.z) + 1e-5f,
                  "Curve exceeded grade between anchors");
            Check(incline.Distance(b.x, b.z) < 1e-5f, "Displayed and projected curves disagree");
            ++pieces;
        });
        Check(pieces > 1, "Curved span dropped");
        Route stream{.id = 2, .kind = RouteKind::River, .outlet = 3};
        stream.points.PushBack({1, 0, -16, 5});
        stream.points.PushBack({2, 0, 16, 1});
        w.routes.PushBack(stream);
        w.routes[0].crossing = true;
        Check(!w.Valid(), "Dangling outlet");
        Route pond{.id = 3, .kind = RouteKind::Lake};
        pond.points.PushBack({1, -8, 12, 1});
        pond.points.PushBack({2, 8, 12, 1});
        pond.points.PushBack({3, 0, 32, 1});
        w.routes.PushBack(pond);
        const auto bank = land.Sample(0, 22, 10);
        Check(w.Valid() && bank.exclude && bank.water == 1 && bank.waterHeight == 1 && bank.raise < -9 &&
              land.Sample(0, -8).waterHeight == 4, "Joined stream and lake interior");
        Check(land.Sample(0, 0).raise == 2.5f, "Road crossing missed the explicit vertical profile");
        w.routes[0].conform = true;
        std::swap(w.routes[1], w.routes[0]);
        const auto ford = land.Sample(0, 0);
        std::swap(w.routes[1], w.routes[0]);
        Check(ford.raise == 2.9f && ford.waterHeight == 3 && ford.road == 1 && ford.raise == land.Sample(0, 0).raise,
              "Crossing depended on water insertion order");
        int edges{};
        pond.VisitSegments([&](const Anchor&, const Anchor&) { ++edges; });
        Check(edges == 3, "Lake missing closing edge");
        w.routes[0].crossing = false;
        Check(!w.Valid(), "Missed crossing between anchors");
        w.routes[0].crossing = true;
        w.routes[1].points[0].y = 0;
        Check(!w.Valid(), "Uphill river");
        w.routes[1].points[0].y = 5;
        w.routes[2].points[0].y = 2;
        Check(!w.Valid(), "Tilted lake");
        w.routes[2].points[0].y = 1;
        w.routes[2].outlet = 3;
        Check(!w.Valid(), "Drainage cycle");
        w.routes[2].outlet = 0;
        w.routes[2].points.PushBack({4, -5, 6, 1});
        Check(w.Diagnostic().contains("crosses itself"), "Accepted intersecting lake boundary");
    }

    void SiteDecisions()
    {
        using namespace Scene;
        Scene::Landscape land;
        auto& world = land.world;
        world.id = 9;
        world.seed = 13;
        world.zones.PushBack({.id = 1, .biome = Biome::Autumn, .radius = 150, .age = 1.5f});
        const auto tree = EvaluateSite(land, -2, 1);
        Check(tree.accepted && tree.species == Tree::Maple && tree.scale == 1.5f && tree.probability == 1 &&
              tree.site == CanopySite(SiteAddress::Canopy(9, -2, 1), 13), "Wrong stable canopy decision");
        world.suppressions.PushBack({-2, 1});
        Check(EvaluateSite(land, -2, 1).reason == "suppressed" && EvaluateSite(land, -1, 1).accepted,
              "Suppression affected other home cells");
        world.suppressions.PushBack({-2, 1});
        Check(!world.Valid(), "Duplicate suppression");
        world.suppressions.Clear();
        world.zones[0].biome = Biome::Meadow;
        Check(EvaluateSite(land, -2, 1).reason == "clearing", "Meadow admitted tree");
        world.zones[0].biome = Biome::Spruce;
        world.zones[0].spacing = 3;
        int kept{}, rejected{};
        for (int j = -6; j <= 6; ++j)
            for (int i = -6; i <= 6; ++i)
            {
                const auto decision = EvaluateSite(land, i, j);
                if (!decision.accepted)
                {
                    Check(decision.reason == "spacing", "Unexpected spacing rejection");
                    ++rejected;
                    continue;
                }
                ++kept;
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        if (!dx && !dz) continue;
                        const auto near = EvaluateSite(land, i + dx, j + dz);
                        Check(!near.accepted || std::hypot(near.site.x - decision.site.x, near.site.z - decision.site.z) >= 3,
                              "Accepted adjacent stems closer than their spacing");
                    }
            }
        Check(kept && rejected && !EvaluateSite(land, 384, 640).accepted, "Unbounded or empty canopy");
        Route road{.id = 2};
        road.points.PushBack({1, tree.site.x, tree.site.z});
        road.points.PushBack({2, 10, tree.site.z});
        world.routes.PushBack(road);
        Check(EvaluateSite(land, -2, 1).reason == "road", "Road admitted tree");
    }

    void RejectWorld()
    {
        for (auto scene : {
            R"({"version":1,"objects":[],"landscape":{"world":{"id":1}}})",
            R"({"version":2,"objects":[]})",
            R"({"version":2,"objects":[],"landscape":{"world":{"id":0}}})",
            R"({"version":1,"objects":[],"landscape":{"trees":[{"id":1,"x":1,"z":1,"scale":1,"species":"birch","appearance":1}]}})"})
            Check(!Scene::Parse(scene), scene);
        for (auto recipe : {
            R"({"id":1,"base":"unknown"})",
            R"({"id":1,"seed":4294967296})",
            R"({"id":1,"id":2})",
            R"({"id":1,"sculpts":[{"id":1,"mode":"raise","x":0}]})",
            R"({"id":1,"zones":[{"id":1,"x":1,"z":1,"unknown":0}]})",
            R"({"id":1,"zones":[{"id":1,"x":1,"z":1,"ruleVersion":2}]})",
            R"({"id":1,"zones":[{"id":1,"x":1,"z":1,"rules":[{"id":1,"op":"minimum","a":2}]}]})",
            R"({"id":1,"zones":[{"id":1,"x":1,"z":1,"spacing":3.1}]})",
            R"({"id":1,"routes":[{"id":1,"points":[{"id":1,"x":1,"z":1},{"id":1,"x":2,"z":3}]}]})",
            R"({"id":1,"suppressions":[{"x":384,"z":0}]})"})
            Check(!Scene::ParseWorld(recipe), recipe);
        Scene::Document dormant;
        dormant.landscape.world.seed = 23;
        Check(!Scene::Serialize(dormant), "Dropped directed edits on v1 save");
    }

    void Reject()
    {
        for (auto input : {
            R"({"version":1,"objects":[],"postProcessing":[]})",
            R"({"version":1,"objects":[],"postProcessing":{"tone":"unrecognized"}})",
            R"({"version":1,"objects":[],"postProcessing":{"automatic":1}})",
            R"({"version":1,"objects":[],"postProcessing":{"freezeExposure":true}})",
            R"({"version":1,"objects":[],"postProcessing":{"bloom":1.00000001}})",
            R"({"version":1,"objects":[],"postProcessing":{"minEV":4,"maxEV":2}})",
            R"({"version":1,"objects":[],"postProcessing":{"lowPercent":50,"highPercent":50.5}})",
            R"({"version":1,"objects":[{"id":1,"tint":[1,1,1,1.00000001]}]})",
            R"({"version":1,"objects":[{"id":1,"tint":[1,1,1]}]})",
            R"({"version":1,"objects":[{"id":1,"tint":[1,0,-0.1,1]}]})",
            R"({)", R"([])", R"({"objects":[]})", R"({"version":2,"objects":[]})",
            R"({"version":1,"requires":["unknown"],"objects":[]})", R"({"version":1,"objects":1})",
            R"({"version":1,"objects":[{"id":0}]})", R"({"version":1,"objects":[{}]})",
            R"({"version":1,"objects":[{"id":1,"id":2}]})", R"({"version":1,"objects":[{"id":1},{"id":1}]})",
            R"({"version":1,"objects":[{"id":1,"parent":2}]})", R"({"version":1,"objects":[{"id":1,"parent":1}]})",
            R"({"version":1,"objects":[{"id":1,"mesh":-2}]})", R"({"version":1,"objects":[{"id":2,"local":[1]}]})",
            R"({"version":1,"objects":[{"id":1,"local":[1,0,0,0,0,1,0,0,0,0,1,"x"]}]})"})
        {
            const auto result = Scene::Parse(input);
            Check(!result && result.error().Size(), input);
        }
        Scene::Document chain;
        for (UInt64 i = 50000; i; --i) chain.objects.PushBack(Scene::Object{.id = i, .parent = i - 1});
        Check(Scene::Validate(chain).has_value(), "Deep hierarchy rejected");
        chain.objects[49999].parent = 50000;
        Check(!Scene::Validate(chain), "Deep cycle accepted");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4, "Expected pack and two scenes");
    IO::FileView file;
    Check(file.Open(IO::Path(argv[1])).has_value(), "Cannot map cooked pack");
    auto pack = Assets::PackView::Open(file.Data());
    Check(pack.has_value(), "Invalid cooked pack");
    Fixture(argv[2], *pack, 101);
    Fixture(argv[3], *pack, 102);
    RoundTrip();
    Rendering();
    Lights();
    PostProcessing();
    Landscape();
    WorldRoundTrip();
    WorldFields();
    WaterAndRoads();
    SiteDecisions();
    RejectWorld();
    Reject();
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
