#include <NGIN/Scene/Document.hpp>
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
    Lights();
    PostProcessing();
    Landscape();
    Reject();
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
