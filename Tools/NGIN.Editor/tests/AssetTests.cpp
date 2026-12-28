#include "CommandClient.hpp"
#include <cstring>

namespace
{
    auto Load(const fs::path& path) -> std::string
    {
        std::ifstream in(path,std::ios::binary);
        Check(bool(in),"Missing test file");
        return {std::istreambuf_iterator<char>(in), {}};
    }

    auto Bytes(const std::string& data) -> std::span<const Byte>
    {
        return {reinterpret_cast<const Byte*>(data.data()),data.size()};
    }

    void Click(Controller& app, Action action, UInt64 id)
    {
        for (const auto& c : app.controls)
        {
            if (c.action != action || c.id != id || !c.enabled) continue;
            const auto box = c.box;
            Platform::InputFrame input;
            input.focused = true;
            input.MoveTo(float(box.x + box.width/2),float(box.y + box.height/2));
            input.Set(Platform::Key::MouseLeft,true);
            input.Set(Platform::Key::MouseLeft,false);
            app.Update(input,0);
            return;
        }
        throw std::runtime_error(std::format("Missing native asset control {} / {}",int(action),id));
    }

    void Exercise(const fs::path& pack, const fs::path& content, const fs::path& scratch)
    {
        fs::create_directories(scratch);
        const auto path = scratch / "tree.scene.json";
        const auto sidecar = fs::path(path).concat(".recipes.json");
        const auto baked = fs::path(path).concat(".baked.ngap");
        const auto shapes = fs::path(path).concat(".102.ngcl");
        for (const auto& file : {sidecar,baked,shapes}) fs::remove(file);
        fs::copy_file(content / "grove.scene.json",path,fs::copy_options::overwrite_existing);
        const auto original = Load(path);
        Containers::Vector<Source> sources;
        sources.PushBack({"Grove",{path,pack}, Pipeline::ThreeD});
        auto& files = sources[0].files;
        files.boundary = scratch;
        for (const auto* name : {"tree.asset.json","quad.asset.json","checker.asset.json","palette.asset.json"})
        {
            fs::copy_file(content/name,scratch/name,fs::copy_options::overwrite_existing);
            files.assetInputs.PushBack(fs::path(name));
        }
        Controller app(std::move(sources));
        app.Resize(1408,832);
        Client client{app};
        const auto current = [&] { return *app.Scene().pack.Mesh({102}); };
        const auto& doc = app.Document();
        const auto packBytes = Load(pack);
        const auto initial = current();
        const auto peer = app.Scene().pack.Mesh({101})->revision;

        // Work only against the scratch copy. A native edit and a command
        // share a single recipe undo stack independent of object history.
        Click(app,Action::Author,1);
        Check(app.studio.mesh == 102 && app.studio.page == AssetPage::Material,"No material panel");
        Click(app,Action::AdjustAsset,3);
        Check(current().material.parameters.baseColor[0] == .95f,"Native red control");
        app.Invoke(Action::UndoAsset);
        Check(current().revision == initial.revision && !app.Unsaved(),"Reset to authored pack");
        client.Write("assets.redo");
        Check(!doc.Dirty() && app.Unsaved(),"Asset change leaked into scene history");
        app.Invoke(Action::Reload);
        Check(app.Prompt(),"Reload lost unsaved overrides");
        app.Invoke(Action::Cancel);
        client.Write("scene.reload","{}",false);
        client.Write("assets.save","{}",false,Access::Edit);
        client.Write("assets.bake","{}",false,Access::Edit);
        Check(!fs::exists(sidecar) && !fs::exists(baked),"Edit-only client wrote files");
        client.Write("material.set",R"({"mesh":"102","values":{"template":"foliage","normal":"201","roughness":0.8,"cutoff":0.4,"scaleU":2}})");
        client.Write("material.graph",R"({"mesh":"102","graph":{"nodes":[{"id":"amount","op":"scalar","value":0.25},{"id":"blend","op":"multiply","inputs":["amount","$roughness"]},{"id":"leaf","op":"scale","inputs":["$baseColor","amount"]}],"outputs":{"roughness":"blend","baseColor":"leaf"}}})");
        const auto value = current();
        Check(value.material.shading == Assets::MaterialTemplate::Foliage && value.material.parameters.roughness == .2f &&
              value.material.parameters.baseColor[0] == .2375f && value.material.normal.value == 201,"Material did not bake");
        const auto graph = client.Read("material.inspect",R"({"mesh":"102","search":"blend"})");
        const auto intermediate = *Result(graph).Find("intermediate")->TryObject();
        Check(intermediate.Find("blend")->TryDouble() == .2 && !intermediate.Find("leaf"),"Graph inspection");
        F32 u{};
        std::memcpy(&u,value.vertices.data()+3*sizeof(F32),sizeof(u));
        Check(u == .5f && app.Scene().pack.Mesh({101})->revision == peer,"UV scale or unrelated mesh changed");
        Click(app,Action::Author,2);
        Check(app.studio.page == AssetPage::Graph,"Graph did not open");
        const auto generation = app.Generation();
        client.Write("material.graph",R"({"mesh":"102","graph":{"nodes":[{"id":"bad","op":"invert","inputs":["bad"]}],"outputs":{}}})",false);
        Check(app.Scene().recipes.Diagnostic().contains("Cycle"),"No offending node diagnostic");
        client.Write("material.graph",R"({"mesh":"102","graph":{"nodes":[{"id":"a","op":"add","inputs":["$baseColor","$roughness"]}],"outputs":{}}})",false);
        client.Write("material.set",R"({"mesh":"102","values":{"texture":"999"}})",false);
        client.Write("material.set",R"({"mesh":"102","values":{"cutoff":2}})",false);
        Check(app.Generation() == generation && current().revision == value.revision,"Rejected graph replaced preview");
        client.Write("assets.undo");
        Check(current().material.parameters.roughness == .8f,"Rejected graph polluted history");
        client.Write("assets.redo");
        client.Write("mesh.pivot",R"({"mesh":"102","pivot":[0.5,0,0]})");
        F32 x{};
        const auto now = current();
        std::memcpy(&x,now.vertices.data(),sizeof(x));
        Check(std::abs(x+.62f)<1e-5f,"Pivot not subtracted");
        client.Write("mesh.collision",R"({"mesh":"102","recipe":{"kind":"triangles","moving":true}})",false);
        client.Write("mesh.collision",R"({"mesh":"102","recipe":{"kind":"custom","parts":[{"kind":"box","id":"7","a":[-2,0,-0.5],"b":[-1,4,0.5]},{"kind":"box","id":"8","a":[1,0,-0.5],"b":[2,4,0.5]}]}})");
        const auto query = [&](std::string_view args) {
            return Result(client.Read("mesh.query",args)).Find("hit")->TryBool().value();
        };
        Check(!query(R"({"mesh":"102","origin":[0,0.3,-1],"end":[0,1.7,-1],"radius":0.3,"delta":[0,0,2]})") &&
                query(R"({"mesh":"102","origin":[1.5,1,-1],"delta":[0,0,2]})"),"Passage or wall lost");
        client.Write("assets.mesh");
        Check(app.studio.page == AssetPage::Mesh && !app.studio.rows.empty(),"Missing mesh controls");
        const auto adjust = [&](AssetField field, int direction) {
            const auto& rows = app.studio.rows;
            const auto where = std::ranges::find(rows,field,&AssetRow::field);
            Check(where != rows.end(),"Missing shape control");
            client.Write("assets.adjust",std::format(R"({{"row":{},"direction":{}}})",where-rows.begin(),direction));
        };
        adjust(AssetField::Probe,1);
        Check(app.studio.probe && !app.studio.probe->hit,"Native sweep blocked by the custom opening");
        adjust(AssetField::Dimension,1);
        Check(!app.studio.probe && app.Scene().recipes.Collision(102)->shapes[0].minimum.X() == -1.95f,
              "Changing a proxy dimension did not refresh the preview");
        adjust(AssetField::AddPart,1);
        Check(app.Scene().recipes.Collision(102)->shapes.size()==3,"Did not append custom part");
        client.Write("assets.undo");
        client.Write("assets.undo");
        client.Write("assets.save");
        const auto saved = Load(sidecar);
        client.Write("assets.bake");
        const auto packOutput = Load(baked);
        const auto cooked = ValidatePack(Bytes(packOutput));
        const auto shapeData = Load(shapes);
        const auto collision = Assets::ReadCollision(cooked,{102},Bytes(shapeData));
        Check(collision && collision->shapes.size()==2 && collision->shapes[1].id==8,"Baked part lost identity");
        Check(!Assets::ReadCollision(ValidatePack(Bytes(packBytes)),{102},Bytes(shapeData)),"Accepted stale proxy");
        client.Write("assets.bake","{}",false);
        Check(Load(baked) == packOutput && Load(shapes)==shapeData,"Overwrite accepted");
        client.Write("scene.reload");
        Check(!app.Unsaved() && current().revision == cooked.Mesh({102})->revision &&
              app.Scene().recipes.Collision(102)->shapes[1].id == 8,"Reopened recipe diverged");
        const auto palette = scratch/"palette.asset.json";
        std::ofstream(palette) << R"({"version":1,"id":202,"kind":"rgba8","width":1,"height":1,"rgba8":[7,8,9,255]})";
        client.Write("assets.reimport");
        Check(current().revision != cooked.Mesh({102})->revision && current().material.parameters.roughness == .2f &&
              app.Scene().recipes.Collision(102)->shapes[1].id==8,"Reimport lost material or custom collision");
        const auto revision = current().revision;
        std::ofstream(palette) << "{bad";
        client.Write("assets.reimport","{}",false);
        Check(current().revision == revision && Load(sidecar)==saved && !app.Unsaved(),"Bad source displaced preview");
        client.Write("material.reset",R"({"mesh":"102","field":"graph"})");
        std::ofstream(sidecar) << "external";
        client.Write("assets.save","{}",false);
        Check(Load(sidecar)=="external" && app.Unsaved() && Load(path)==original && Load(pack)==packBytes,
              "External edit or immutable source overwritten");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4,"Expected pack, content directory and scratch directory");
    Exercise(argv[1],argv[2],fs::absolute(argv[3]));
}
catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
