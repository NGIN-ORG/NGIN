#include "../src/Workspace.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    using namespace NGIN::Editor;
    namespace fs = std::filesystem;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void Reject(auto operation)
    {
        try { operation(); }
        catch (const std::runtime_error&) { return; }
        throw std::runtime_error("Invalid snapshot accepted");
    }

    auto Replace(std::string json, std::string_view from, std::string_view to) -> std::string
    {
        const auto position = json.find(from);
        if (position == std::string::npos) throw std::logic_error("Missing test fixture fragment");
        return json.replace(position, from.size(), to);
    }

    auto Fixture(std::string json) -> std::string
    {
        // Use absolute paths in the native format. No project files are required.
        const auto root = fs::current_path().root_path().generic_string() + "Workshop";
        while (json.contains("$root")) json = Replace(std::move(json), "$root", root);
        return json;
    }

    void Test()
    {
        const auto workspace = Fixture(R"({
            "kind":"NGIN.EditorWorkspaceSnapshot","version":2,"state":"ready",
            "workspaces":[{"projects":[
                {"projectSystem":"CMake","name":"Backend"},
                {"projectSystem":"Ngin","artifactKind":"Executable","id":"a","name":"Cards",
                 "manifest":"$root/Game/Cards.nginproj","boundary":"$root/Game","capabilities":["Inspect","Stage"]},
                {"projectSystem":"Ngin","artifactKind":"Executable","id":"b","name":"Hills",
                 "manifest":"$root/Game/Hills.nginproj","boundary":"$root/Game","capabilities":["Stage","Inspect"]},
                {"projectSystem":"Ngin","artifactKind":"Executable","id":"tool","name":"Both",
                 "manifest":"$root/Game/Both.nginproj","boundary":"$root/Game","capabilities":["Stage","Inspect"]}
            ],"packages":[
                {"name":"NGIN.Renderer.3D","consumingProjectIds":["b","tool"]},
                {"name":"NGIN.Renderer.2D","consumingProjectIds":["a","tool"]}
            ]}]
        })");
        const auto product = Fixture(R"({
            "kind":"NGIN.EditorProductSnapshot","version":1,"state":"ready",
            "capabilities":{"fileRoles":true},"context":{"configuration":"Release"},
            "product":{"name":"Hills","id":"different-product-id","artifactKind":"Executable",
                       "manifest":"$root/Game/Hills.nginproj","boundary":"$root/Game"},
            "fileRoles":[
                {"role":"Build","path":"wrong.scene.json"},
                {"role":"ActionInput","kind":"File","path":"other.asset.json","generated":false,
                 "provenance":{"kind":"ActionSelection","owner":"Hills","document":"Hills.nginproj","line":3,"column":3}},
                {"role":"ActionInput","kind":"File","path":"art/source.asset.json","generated":false,
                 "provenance":{"kind":"ActionSelection","owner":"Hills","document":"Hills.nginproj","line":9,"column":3}},
                {"role":"StageInput","kind":"ProjectFile","path":"levels/hill.scene.json","generated":false,
                 "provenance":{"kind":"ProjectStage","owner":"Hills"}},
                {"role":"StageInput","kind":"ProjectFile","path":"../out/actions/assets/hill.ngap","generated":false,
                 "provenance":{"kind":"ProjectStage","owner":"Hills"}},
                {"role":"ActionOutput","kind":"File","path":"assets/hill.ngap","generated":true,
                 "provenance":{"kind":"ActionSelection","owner":"Hills","document":"Hills.nginproj","line":9,"column":3}}
            ]
        })");
        const auto projects = ReadWorkspace(workspace);
        Check(projects.Size() == 2 && projects[0].pipeline == Pipeline::TwoD && projects[1].pipeline == Pipeline::ThreeD,
              "Renderer selection must follow package consumers");
        const auto root = fs::current_path().root_path() / "Workshop";
        Check(&ResolveProduct(projects, product) == &projects[1], "Did not resolve product by manifest and name");
        Reject([&] { (void)ResolveProduct(projects, Replace(product, "Hills.nginproj", "Cards.nginproj")); });
        Reject([&] { (void)ResolveProduct(projects, Replace(product, "Hills", "Cards")); });
        const auto files = ResolveScene(projects[1], product, root / "out");
        const auto flat = Replace(Replace(workspace, R"(["b","tool"])", R"(["tool"])"),
                                  R"(["a","tool"])", R"(["a","b","tool"])");
        Check(ResolvePreview(flat, product, files.scene, files.pack, files.output, Pipeline::TwoD).scene == files.scene,
              "2D preview must retain the selected staged scene");
        Reject([&] { (void)ResolvePreview(flat, product, files.scene, files.pack, files.output, Pipeline::ThreeD); });
        Reject([&] { (void)ResolvePreview(workspace, product, files.scene, files.pack, files.output, Pipeline::TwoD); });
        Check(files.manifest == projects[1].manifest && files.output == root / "out",
              "Build target lost the matched manifest or generator output");
        const auto independent = Replace(workspace, "NGIN.Renderer.3D", "NGIN.Other");
        const auto generated = ResolvePreview(independent, product, files.scene, files.pack, files.output);
        Check(generated.assetInputs.Size() == 1 && generated.assetInputs[0] == files.assetInputs[0],
              "Provider with a matching cook lost its editable source inputs");
        const auto preview = ResolvePreview(independent, product, files.scene, files.pack, root / "preview");
        Check(preview.manifest == files.manifest && preview.output == root / "preview" &&
              preview.configuration == files.configuration, "Preview lost its project identity");
        const auto routes = Replace(product, R"("role":"Build","path":"wrong.scene.json")",
            R"("role":"StageInput","kind":"ProjectFile","path":"levels/second.scene.json","generated":false,
                 "provenance":{"kind":"ProjectStage","owner":"Hills"})");
        Check(ResolvePreview(independent, routes, files.scene, files.pack, root / "preview").scene == files.scene,
              "Another staged route obscured the selected preview scene");
        const auto second = root / "Game/levels/second.scene.json";
        const auto shared = ResolvePreview(independent, routes, second, files.pack, files.output);
        Check(shared.scene == second && shared.pack == files.pack && shared.assetInputs.Size() == 1 &&
              shared.assetInputs[0] == files.assetInputs[0], "A second scene lost its shared cooked pack or sources");
        Check(ResolvePreview(independent, routes, files.scene, files.pack, files.output).scene == files.scene,
              "The first staged entry overrode the explicitly selected scene");
        Reject([&] { (void)ResolveScene(projects[1], routes, files.output); });
        Reject([&] { (void)ResolvePreview(independent, Replace(routes, "second.scene", "hill.scene"),
                                           files.scene, files.pack, files.output); });
        Reject([&] { (void)ResolvePreview(independent, Replace(routes, "second.scene", "hill.scene"),
                                           files.scene, files.pack, root / "preview"); });
        Reject([&] { (void)ResolvePreview(independent, product, root / "other.scene.json", files.pack, root / "out"); });
        Reject([&] { (void)ResolvePreview(Replace(independent, "Hills.nginproj", "Other.nginproj"),
                                           product, files.scene, files.pack, root / "out"); });
        Check(files.scene == root / "Game/levels/hill.scene.json" && files.configuration.View() == "Release",
              "Expected an authored scene from Stage");
        Check(files.pack == root / "out/actions/assets/hill.ngap" && ResolveScene(projects[1], product).pack == files.pack,
              "Expected a matching staged action output");
        Check(files.assetInputs.Size() == 1 && files.boundary / files.assetInputs[0] == root / "Game/art/source.asset.json",
              "Source reimport included another action or lost the selected input");
        Check(ReadWorkspace(Replace(workspace, "\"Inspect\",\"Stage\"", "\"Inspect\"")).Size() == 1,
              "An unstageable product should not be selectable");
        Check(ReadWorkspace(Replace(workspace, "NGIN.Renderer.3D", "NGIN.Other")).Size() == 2,
              "A missing package must not hide direct consumers of another renderer");
        Reject([&] { (void)ReadWorkspace("{"); });
        Reject([&] { (void)ReadWorkspace(Replace(workspace, "\"version\":2", "\"version\":1")); });
        Reject([&] { (void)ReadWorkspace(Replace(workspace, "ready", "degraded")); });
        Reject([&] { (void)ReadWorkspace(Replace(workspace, "Renderer.2D", "Renderer.3D")); });
        Reject([&] { (void)ReadWorkspace(Replace(workspace, "Cards.nginproj", "Hills.nginproj")); });
        Reject([&] { (void)ReadWorkspace(Replace(workspace, "[\"b\",\"tool\"]", "[42]")); });
        Reject([&] { (void)ResolveScene(projects[0], product); });
        Reject([&] { (void)ResolveScene(projects[1], product, root / "old"); });
        const auto invalid = [&](std::string_view from, std::string_view to) {
            Reject([&] { (void)ResolveScene(projects[1], Replace(product, from, to)); });
        };
        invalid("EditorProductSnapshot", "EditorCMakeProjectSnapshot");
        invalid("\"version\":1", "\"version\":2");
        invalid("Hills.nginproj", "Cards.nginproj");
        invalid("\"fileRoles\":true", "\"fileRoles\":false");
        invalid("StageInput", "ExternalInput");
        invalid("ProjectStage", "Convention");
        invalid("levels/hill", "../outside");
        invalid("levels/hill", R"(..\\outside)");
        invalid("levels/hill", "levels/\\u0000");
        invalid("art/source", "../outside");
        invalid("art/source", R"(art\\..\\..\\outside)");
        invalid("art/source", "/outside");
        invalid(R"("path":"art/source.asset.json","generated":false)", R"("path":"art/source.asset.json","generated":true)");
        invalid("out/actions/assets", "out/actions/wrong");
        invalid("ActionOutput", "ActionInput");
        invalid("\"generated\":true", "\"generated\":false");
        invalid(R"({"role":"Build","path":"wrong.scene.json"})",
                R"({"role":"StageInput","kind":"ProjectFile","path":"extra.scene.json","generated":false,
                     "provenance":{"kind":"ProjectStage","owner":"Hills"}})");
    }
}

int main()
try
{
    Test();
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
