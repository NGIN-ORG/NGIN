#include "CommandClient.hpp"

namespace
{

    void Catalog(Client& client)
    {
        const auto catalog = client.Send(R"({"command":"editor.commands","arguments":{}})", true);
        const auto commands = *Result(catalog).Find("commands")->TryArray();
        unsigned matched{};
        for (const auto item : commands)
        {
            const auto command = *item.TryObject();
            const auto id = command.Find("id")->TryString();
            if (id != "scene.edit.preview" && id != "scene.tiles.paint" && id != "scene.landscape.paint") continue;
            const auto properties = *command.Find("inputSchema")->TryObject()->Find("properties")->TryObject();
            const auto key = id == "scene.edit.preview" ? "edits" : id == "scene.tiles.paint" ? "cells" : "strokes";
            const auto list = *properties.Find(key)->TryObject();
            const auto schema = *list.Find("items")->TryObject();
            Check(list.Find("minItems")->TryUInt64() == 1 && list.Find("maxItems")->TryUInt64() ==
                  (id == "scene.edit.preview" ? 64 : 4096), "Missing operation bounds");
            if (id == "scene.tiles.paint")
                Check(schema.Find("maxItems")->TryUInt64() == 2, "Missing tile coordinate schema");
            else
                Check(schema.Find("additionalProperties")->TryBool() == false && schema.Find("properties")->IsObject(),
                      "Missing nested object schema");
            ++matched;
        }
        Check(matched == 3, "Missing scene operations in catalog");
    }

    void Grove(Client& client)
    {
        auto& app = client.app;
        const auto& doc = app.Document();
        const auto assets = client.Read("assets.list");
        Check(Result(assets).Find("assets")->TryArray()->Size() == 4, "Expected two meshes and two textures");
        const auto uses = client.Read("assets.uses", R"({"id":"202","limit":1})");
        Check(Result(uses).Find("total")->TryUInt64() == 3 && Result(uses).Find("objects")->TryArray()->Size() == 1,
              "Dependency uses or pagination");
        const auto page = client.Read("scene.list", R"({"parent":"1","mesh":"102","offset":1,"limit":1})");
        const auto rows = *Result(page).Find("objects")->TryArray();
        Check(rows.Size() == 1 && rows[0].TryObject()->Find("id")->TryString() == "3", "Mesh query returned wrong object");
        const auto inspect = client.Read("scene.inspect", R"({"id":"3"})");
        Check(Result(inspect).Find("parent")->TryString() == "1" &&
              Result(inspect).Find("parentWorld")->TryArray()->Size() == 12, "Missing parent space");
        client.Read("scene.list", R"({"limit":0})", false);
        client.Read("scene.inspect", R"({"id":3})", false);
        client.Read("assets.uses", R"({"id":"999"})", false);

        client.Write("scene.select", R"({"id":"3"})");
        client.Write("scene.select", R"({"id":"2","extend":true})");
        client.Write("scene.select", R"({"id":"999"})", false);
        Check(app.Selected(3) && app.Selected(2) && doc.Selected() == 2 && !doc.Dirty(), "Selection lost on rejection");

        const auto before = doc.Find(3)->local;
        const auto original = Scene::Serialize(doc.Document()).value();
        const auto serial = doc.Revision();
        constexpr auto batch = R"({"edits":[{"id":"3","translate":[1,0,0],"space":"local"},{"id":"3","tint":[1,0.5,0.25,1]},{"id":"2","field":1,"value":2}]})";
        const auto preview = client.Write("scene.edit.preview", batch);
        const auto changes = *Result(preview).Find("changes")->TryArray();
        Check(changes.Size() == 2 && changes[0].TryObject()->Find("before")->TryObject()->Find("local")->TryArray()->Size() == 12,
              "Ordered edits did not coalesce into an explicit diff");
        Check(doc.Editing() && doc.Find(3)->local(0,3) == before(0,3) + 1 && doc.Find(2)->local(1,3) == 2 &&
              doc.Find(3)->tint.channels[1] == .5f && app.Snapshot().objects[1].tint == doc.Find(3)->tint,
              "Preview did not propagate into the live viewport");
        client.Write("scene.edit.cancel");
        Check(!doc.Editing() && !doc.Dirty() && !doc.CanUndo() && doc.Revision() == serial &&
              Scene::Serialize(doc.Document())->View() == original.View(), "Cancel changed document or history");

        client.Write("scene.edit.preview", batch);
        client.Write("scene.edit.commit");
        Check(doc.Revision() == serial + 1 && doc.Dirty(), "Commit did not create exactly one change");
        const auto final = Scene::Serialize(doc.Document()).value();
        app.Invoke(Action::Undo);
        Check(!doc.Dirty() && !doc.CanUndo() && doc.CanRedo() && doc.Selected() == 2, "Native undo of client edits");
        client.Write("scene.edit.apply", R"({"edits":[{"id":"2","translate":[1,0,0]},{"id":"3","tint":[0,1.000000001,1,1]}]})", false);
        client.Write("scene.edit.apply", R"({"edits":[{"id":"2","field":0,"value":7},{"id":"999","field":0,"value":1}]})", false);
        client.Write("scene.edit.apply", R"({"edits":[{"id":"2","field":1,"value":2,"typo":1}]})", false);
        client.Write("scene.edit.apply", R"({"edits":[{"id":"2","local":[1,2,3]}]})", false);
        client.Write("scene.edit.apply", R"({"edits":[{"id":"2","translate":[1,0,0],"space":"unknown"}]})", false);
        client.Write("scene.edit.apply", R"({"edits":[{"id":"2","tint":[1,1,1,"1"]}]})", false);
        Check(!doc.Dirty() && doc.CanRedo() && !doc.Editing() && Scene::Serialize(doc.Document())->View() == original.View(),
              "Invalid batch left partial state");
        app.Invoke(Action::Redo);
        Check(Scene::Serialize(doc.Document())->View() == final.View(), "Native redo after rejected batches");
        app.Invoke(Action::Undo);
        client.Write("scene.edit.apply", batch);
        Check(Scene::Serialize(doc.Document())->View() == final.View(), "Apply and preview produced different scenes");
        app.Invoke(Action::Undo);
        client.Write("scene.edit.preview", batch);
        app.commands.Disconnect(app, "scene-tests");
        Check(!doc.Editing() && !doc.Dirty() && doc.CanRedo(), "Disconnect left preview edits live");
    }

    void Hierarchy(Client& client)
    {
        auto& app = client.app;
        const auto& doc = app.Document();
        const auto before = doc.Selected();
        client.Write("scene.reparent", R"({"id":"1","parent":"2"})", false);
        client.Write("scene.mesh", R"({"id":"3","mesh":"999"})", false);
        client.Write("scene.delete", R"({"id":"1"})", false, Access::Edit);
        client.Write("scene.prefab.instantiate", R"({"id":"1","project":"../../other"})", false);
        client.Write("scene.prefab.instantiate", R"({"id":"1","project":"Escaped"})", false);
        Check(doc.Selected() == before && !doc.Dirty() && doc.CanRedo(), "Bad hierarchy input changed the editor");
        client.Write("scene.create", R"({"name":"A \"quoted\" group","parent":"1"})");
        const auto parent = doc.Selected();
        const auto list = client.Read("scene.list", R"({"parent":"1"})");
        const auto rows = *Result(list).Find("objects")->TryArray();
        Check(rows[rows.Size()-1].TryObject()->Find("name")->TryString() == "A \"quoted\" group", "Name encoding");
        client.Write("scene.mesh", std::format(R"({{"id":"{}","mesh":"101"}})", parent));
        Check(doc.Find(parent)->mesh.value == 101, "Assign cooked mesh");
        client.Write("scene.mesh", std::format(R"({{"id":"{}","mesh":"0"}})", parent));
        const auto world = *doc.WorldTransform(2);
        client.Write("scene.reparent", std::format(R"({{"id":"2","parent":"{}"}})", parent));
        Check(doc.Find(2)->parent == parent && *doc.WorldTransform(2) == world, "Reparent lost world transform");
        client.Write("scene.duplicate", std::format(R"({{"id":"{}"}})", parent));
        const auto copy = doc.Selected();
        Check(copy != parent && doc.Document().objects.Size() == 7, "Subtree copy");
        client.Write("scene.delete", std::format(R"({{"id":"{}"}})", copy));
        Check(!doc.Find(copy) && doc.Document().objects.Size() == 5, "Subtree removal");
        app.Invoke(Action::Undo);
        Check(doc.Find(copy), "Native undo after subtree removal");

        client.Write("scene.prefab.instantiate", R"({"id":"3"})");
        const auto instance = doc.Selected();
        const auto target = std::format(R"({{"id":"{}"}})", instance);
        Check(doc.PrefabSource(instance) == 3, "Missing prefab link");
        client.Write("scene.rename", std::format(R"({{"id":"{}","name":"Overridden"}})", instance));
        client.Write("scene.rename", R"({"id":"3","name":"New source"})");
        client.Write("scene.prefab.refresh", target);
        Check(doc.Find(instance)->Name() == "Overridden", "Refresh lost an override");
        client.Write("scene.prefab.revert", target);
        Check(doc.Find(instance)->Name() == "New source", "Revert lost source");
        client.Write("scene.prefab.unlink", target);
        Check(!doc.PrefabRoot(instance), "Unlink retained source");
        client.Write("scene.prefab.instantiate", R"({"id":"1","project":"Checker"})");
        const auto link = doc.Selected();
        Check(doc.PrefabProject(link).View() == "Checker" && doc.Find(link)->mesh.value == 101, "External link");
        client.Write("scene.prefab.refresh", std::format(R"({{"id":"{}"}})", link));
    }

    void Landscape(Client& client)
    {
        const auto& doc = client.app.Document();
        const auto& land = doc.Document().landscape;
        client.Write("scene.tiles.paint", R"({"mesh":"101","cells":[[1,2]]})", false);
        client.Write("scene.landscape.paint", R"({"strokes":[{"x":0,"z":0,"radius":2},{"x":0,"z":1,"radius":-1}]})", false);
        Check(!land.strokes.Size(), "Rejected stroke changed surface");
        client.Write("scene.landscape.paint", R"({"strokes":[{"x":0,"z":0,"radius":2,"raise":1,"biome":"birch"},{"x":8,"z":0,"radius":2,"exclude":true}]})");
        Check(land.strokes.Size() == 2 && land.Sample(0,0).raise == 1 && land.Sample(8,0).exclude, "Landscape stroke");
        client.app.Invoke(Action::Undo);
        Check(!land.strokes.Size(), "Stroke split across multiple undo steps");
        client.Write("scene.landscape.wind", R"({"wind":1.25})");
        client.Write("scene.tree.set", R"({"id":"9007199254740993","x":0,"z":0,"species":"maple","scale":1.25})");
        client.Write("scene.tree.set", R"({"id":"9007199254740993","x":16,"z":0})");
        client.Write("scene.tree.set", R"({"id":"9007199254740993","x":512,"z":0})", false);
        const auto result = client.Read("scene.landscape.list");
        const auto trees = *Result(result).Find("trees")->TryArray();
        Check(land.wind == 1.25f && trees.Size() == 1 && trees[0].TryObject()->Find("id")->TryString() == "9007199254740993" &&
              land.trees[0].x == 16 && land.trees[0].species == Scene::Tree::Maple && land.trees[0].scale == 1.25f, "Tree move lost attributes");
        client.Write("scene.tree.remove", R"({"id":"9007199254740993"})");
        Check(!land.trees.Size(), "Failed to erase tree");
        client.Write("scene.camera.set", R"({"tick":60,"x":1,"y":1,"z":0,"yaw":0,"pitch":0,"fov":1})");
        client.Write("scene.camera.set", R"({"tick":0,"x":0,"y":1,"z":0,"yaw":0,"pitch":0,"fov":1})");
        client.Write("scene.camera.set", R"({"tick":60,"x":2,"y":1,"z":0,"yaw":0,"pitch":0,"fov":1})");
        client.Write("scene.camera.set", R"({"tick":60,"x":3,"y":1,"z":0,"yaw":0,"pitch":2,"fov":1})", false);
        Check(land.camera.Size() == 2 && land.CameraAt(30).x == 1, "Camera key replacement or ordering");
        const auto keys = client.Read("scene.camera.list", R"({"limit":1})");
        Check(Result(keys).Find("total")->TryUInt64() == 2 && Result(keys).Find("keys")->TryArray()->Size() == 1,
              "Camera paging");
        client.Write("scene.camera.remove", R"({"tick":0})");
        Check(land.camera.Size() == 1 && land.camera[0].tick == 60, "Camera key removal");
    }

    void DirectedWorld(Client& client)
    {
        const auto& session = client.app.Document();
        const auto& land = session.Document().landscape;
        const auto batch = R"({"edits":[
            {"operation":"create","id":"9007199254740993","base":"level","seed":71},
            {"operation":"route","id":"120","kind":"road","points":[{"id":"1","x":-30,"z":0},{"id":"3","x":0,"z":-9},{"id":"5","x":30,"z":0}]},
            {"operation":"zone","id":"35","x":2,"z":8,"density":0.75,"moisture":0.8,"fern":true},
            {"operation":"rules","zone":"35","ruleVersion":1,"nodes":[{"id":1,"op":"density"},{"id":2,"op":"moisture"},
                {"id":3,"op":"multiply","a":1,"b":2},{"id":4,"op":"smoothstep","a":3,"value":0.32}]},
            {"operation":"sculpt","id":"7","mode":"raise","x":12,"z":15,"radius":8,"value":2}]})";
        const auto before = land;
        const auto preview = client.Write("scene.landscape.preview",batch);
        Check(session.Landscaping() && !session.CanUndo() && Result(preview).Find("changes")->TryArray()->Size() == 5,
              "Missing provisional world");
        client.Write("scene.edit.commit","{}",false);
        client.Write("scene.save","{}",false);
        const auto inspect = client.Read("scene.landscape.inspect");
        Check(Result(inspect).Find("world")->TryObject()->Find("id")->TryString() == "9007199254740993",
              "World ID was rounded");
        const auto diff = client.Read("scene.landscape.diff");
        Check(Result(diff).Find("changes")->TryArray()->Size() == 5,"Missing draft diff");
        client.Write("scene.landscape.cancel");
        Check(!session.Editing() && land.world == before.world, "Landscape cancellation failed");
        client.Write("scene.landscape.preview",batch);
        client.Write("scene.landscape.commit");
        const auto committed = land.world;
        const auto bend = R"({"edits":[{"operation":"moveAnchor","route":"120","anchor":"3","x":0,"z":9}]})";
        client.Write("scene.landscape.preview",bend);
        const auto why = client.Read("scene.landscape.explain",R"({"x":0,"z":9})");
        Check(Result(why).Find("road")->TryDouble() == 1 && Result(why).Find("fern")->TryDouble() == 0,
              "Preview does not explain the road veto");
        client.app.commands.Disconnect(client.app,{});
        Check(land.world == committed && !session.Editing(),"Disconnected client retained landscape ownership");
        client.Write("scene.landscape.apply",bend);
        Check(land.world.routes[0].points[1].z == 9, "Did not move anchor by identity");
        client.app.Invoke(Action::Undo);
        client.Write("scene.landscape.preview",R"({"edits":[{"operation":"zone","id":"35","density":0},
            {"operation":"rules","zone":"35","nodes":[{"id":1,"op":"invert","a":1}]}]})",false);
        client.Write("scene.landscape.apply",R"({"edits":[{"operation":"zone","id":"35","typo":1}]})",false);
        client.Write("scene.landscape.remove",R"({"layer":"route","id":"120"})",false,Access::Edit);
        Check(!session.Editing() && session.CanRedo() && land.world == committed,"Invalid edit changed world or history");
        client.Write("scene.landscape.apply",R"({"edits":[{"operation":"zone","id":"36","x":14,"z":0},
            {"operation":"copyRules","source":"35","zone":"36"},{"operation":"suppress","cellX":-4,"cellZ":1}]})");
        Check(land.world.zones[1].rules.Size() == 4 && land.world.Suppressed(-4,1), "Could not reuse rules or suppress a site");
        client.Write("scene.landscape.remove",R"({"layer":"suppression","cellX":-4,"cellZ":1})");
        Check(!land.world.Suppressed(-4,1), "Site suppression was not released");
        client.app.Invoke(Action::Undo);
        client.app.Invoke(Action::Undo);
        client.app.Invoke(Action::Undo);
        Check(land.world == before.world,"World creation did not undo as one transaction");
    }

    void Tiles(const char* pack, const fs::path& path)
    {
        Containers::Vector<Source> sources;
        sources.PushBack({"Checker", {path, pack}, Pipeline::TwoD});
        Controller app(std::move(sources));
        Client client{app};
        const auto& doc = app.Document();
        client.Write("scene.landscape.wind", R"({"wind":0})", false);
        client.Write("scene.setPostProcessing", R"({"ev":1})", false);
        client.Write("scene.tiles.paint", R"({"mesh":"101","cells":[[1,2],[0.2,0]]})", false);
        Check(!doc.Dirty(), "Rejected tile stroke changed document");
        client.Write("scene.tiles.paint", R"({"mesh":"101","cells":[[1,2],[1,2],[0,0],[-1,-1]]})");
        Check(doc.Document().objects.Size() == 3, "Duplicate or occupied tiles painted");
        client.Write("scene.tiles.erase", R"({"cells":[[0,0],[1,2],[-1,-1]]})");
        Check(doc.Document().objects.Size() == 1 && doc.Find(1), "Tile eraser touched a hand-placed sprite");
        app.Invoke(Action::Undo);
        Check(doc.Document().objects.Size() == 3, "Tile erase failed to undo as one edit");
    }

    void Lights(const char* pack, const fs::path& path)
    {
        std::ofstream(path) << R"({"version":1,"objects":[{"id":83,"doorLift":2.45},{"id":1}],
            "lights":[{"id":5,"circuit":2,"enabled":false},{"id":6,"circuit":3}]})";
        const auto sources = [&] {
            Containers::Vector<Source> result;
            result.PushBack({"Rig", {path, pack}, Pipeline::ThreeD});
            return result;
        };
        Controller app(sources());
        Client client{app};
        const auto& doc = app.Document();
        const auto& lights = doc.Document().lights;
        client.Write("scene.setLight", R"({"id":4,"color":[1,0.12,0],"spot":true,"shadow":true,"circuit":2})");
        client.Write("scene.setLight", R"({"id":4,"intensity":6.2,"direction":[-1,0,0]})");
        const auto page = client.Read("scene.lights", R"({"offset":2,"limit":1})");
        Check(Result(page).Find("total")->TryUInt64() == 3 && Result(page).Find("lights")->TryArray()->Size() == 1 &&
              lights[2].spot && lights[2].shadow && lights[2].color[1] == .12f && lights[2].direction[0] == -1,
              "Light paging or partial patch");
        const auto revision = doc.Revision();
        client.Write("scene.setLight", R"({"id":4,"radius":10})", false);
        client.Write("scene.setLight", R"({"id":4,"outer":10})", false);
        client.Write("scene.setLight", R"({"id":4,"position":[1,null,3]})", false);
        client.Write("scene.setCircuit", R"({"circuit":4,"enabled":true})", false);
        client.Write("scene.removeLight", R"({"id":4})", false, Access::Edit);
        client.Write("scene.removeLight", R"({"id":9})", false);
        client.Write("scene.toggleDoor", R"({"id":"1"})", false);
        Check(doc.Revision() == revision && lights.Size() == 3, "Rejected lighting edits changed history");
        client.Write("scene.setCircuit", R"({"circuit":2,"enabled":false})");
        Check(!lights[0].enabled && lights[1].enabled && !lights[2].enabled &&
              lights[2].intensity == 6.2f && doc.Revision() == revision + 1, "Circuit changed other lights");
        app.Invoke(Action::Undo);
        Check(!lights[0].enabled && lights[2].enabled, "Undo lost per-light switch states");
        app.Invoke(Action::Redo);
        client.Write("scene.removeLight", R"({"id":6})");
        Check(lights.Size() == 2 && lights[1].id == 4 && !lights[1].enabled, "Removal reordered lights");
        app.Invoke(Action::Undo);
        client.Write("scene.toggleDoor");
        Check(doc.Find(83)->local(1,3) == 2.45f, "Opening door");
        client.Write("scene.toggleDoor", R"({"id":"83"})");
        Check(doc.Find(83)->local(1,3) == 0, "Closing door");
        app.Invoke(Action::Undo);
        client.Write("scene.save");
        Controller reopened(sources());
        Check(std::ranges::equal(reopened.LightPreview(), app.LightPreview()) &&
              reopened.Document().Find(83)->local(1,3) == 2.45f, "Saved rig or door changed on reload");
    }

    void PostProcessing(const char* pack, const fs::path& path)
    {
        std::ofstream(path) << R"({"version":1,"objects":[{"id":1,"mesh":102}]})";
        const auto sources = [&] {
            Containers::Vector<Source> result;
            result.PushBack({"Post", {path, pack}, Pipeline::ThreeD});
            return result;
        };
        Scene::PostProcessing expected;
        {
            Controller app(sources());
            Client client{app};
            const auto& doc = app.Document();
            const auto& p = doc.Document().postProcessing;
            const auto first = client.Read("scene.postProcessing");
            Check(Result(first).Find("tone")->TryString() == "classic" && !doc.Dirty(), "Unexpected default scene tone");
            const auto base = doc.Revision();
            client.Write("scene.setPostProcessing", R"({"ev":1})", false, Access::Read);
            client.Write("scene.setPostProcessing", R"({"tone":"agx","automatic":true,"ev":0.5,"minEV":3,"maxEV":5})");
            Check(doc.Revision() == base + 1 && doc.Dirty() && p.tone == Scene::ToneMapper::AgX &&
                  p.automatic && p.ev == .5f && p.minEV == 3 && p.maxEV == 5, "Post settings were not one atomic edit");
            app.Invoke(Action::Undo);
            const auto undone = doc.Revision();
            for (auto invalid : {"{}", R"({"tone":"other"})", R"({"ev":2,"minEV":6})", R"({"automatic":1})",
                                 R"({"lowPercent":60,"highPercent":60.1})", R"({"freezeExposure":true})",
                                 R"({"bloom":1.00000001})", R"({"speedUp":0})"})
                client.Write("scene.setPostProcessing", invalid, false);
            client.Write("scene.setPostProcessing", R"({"tone":"classic"})");
            Check(!doc.Dirty() && doc.CanRedo() && doc.Revision() == undone && p == Scene::PostProcessing{},
                  "Rejected or unchanged settings changed the session");
            app.Invoke(Action::Redo);
            const auto updated = client.Write("scene.setPostProcessing", R"({"temperature":4500,"bloom":0.2})");
            Check(Result(updated).Find("tone")->TryString() == "agx" && p.automatic && p.bloom == .2f &&
                  p.temperature == 4500 && p.ev == .5f, "Partial adjustment discarded existing settings");
            expected = p;
            client.Write("scene.resetPostProcessing");
            Check(p == Scene::PostProcessing{}, "Reset retained authored settings");
            app.Invoke(Action::Undo);
            Check(p == expected && app.PostPreview() == expected, "Undo did not restore preview settings");
            const auto revision = doc.Revision();
            client.Write("view.freezeExposure", R"({"frozen":true})", false);
            app.previewLit = app.supportsPostProcessing = true;
            client.Write("view.freezeExposure", R"({"frozen":true})");
            client.Write("view.postDebug", R"({"mode":"falseColor"})");
            client.Write("view.postDebug", R"({"mode":"invalid"})", false);
            const auto view = client.Read("view.exposure");
            Check(Result(view).Find("frozen")->TryBool() == true && Result(view).Find("mode")->TryString() == "falseColor" &&
                  app.postDebug == 2 && doc.Revision() == revision && doc.CanRedo(), "Preview overrides changed history");
            app.Invoke(Action::Save);
            Check(!doc.Dirty(), "Failed to save scene settings");
        }
        Controller reopened(sources());
        Check(reopened.PostPreview() == expected && !reopened.freezeExposure && !reopened.postDebug,
              "Reopening changed authored settings or retained transient overrides");
    }

    void LargeId(const char* pack, const fs::path& path)
    {
        std::ofstream(path) << R"({"version":1,"objects":[{"id":9007199254740993,"mesh":102,"local":[0,-1,0,0,2,0,0,0,0,0,1,0]}]})";
        Containers::Vector<Source> sources;
        sources.PushBack({"Large", {path, pack}, Pipeline::ThreeD});
        Controller app(std::move(sources));
        Client client{app};
        const auto list = client.Read("scene.list");
        const auto entries = *Result(list).Find("objects")->TryArray();
        Check(entries[0].TryObject()->Find("id")->TryString() == "9007199254740993", "Object ID lost precision");
        client.Write("scene.edit.apply", R"({"edits":[{"id":9007199254740993,"field":0,"value":7}]})", false);
        client.Write("scene.edit.apply", R"({"edits":[{"id":"9007199254740993","translate":[1,0,0],"space":"local"}]})");
        const auto& local = app.Document().Find(9007199254740993ull)->local;
        Check(local(0,3) == 0 && local(1,3) == 1, "Normalized rotated axis did not move one metre");
        client.Write("scene.select", R"({"id":"0"})");
        Check(!app.Document().Selected() && !app.selection.Size(), "Clear selection");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4, "Expected pack, content directory and scratch directory");
    const fs::path content(argv[2]), scratch(argv[3]);
    fs::create_directories(scratch);
    const auto grove = scratch / "grove.scene.json", quad = scratch / "quad.scene.json";
    fs::copy_file(content / grove.filename(), grove, fs::copy_options::overwrite_existing);
    fs::copy_file(content / quad.filename(), quad, fs::copy_options::overwrite_existing);
    Containers::Vector<Source> sources;
    sources.PushBack({"Grove", {grove, argv[1]}, Pipeline::ThreeD});
    sources.PushBack({"Checker", {quad, argv[1]}, Pipeline::TwoD});
    fs::create_directories(scratch / "allowed");
    sources.PushBack({"Escaped", {quad, argv[1], {}, scratch / "allowed"}, Pipeline::TwoD});
    Controller app(std::move(sources));
    Client client{app};
    Catalog(client);
    Grove(client);
    Hierarchy(client);
    Landscape(client);
    DirectedWorld(client);
    Tiles(argv[1], quad);
    PostProcessing(argv[1], scratch / "post.scene.json");
    Lights(argv[1], scratch / "lights.scene.json");
    LargeId(argv[1], scratch / "large.scene.json");
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
