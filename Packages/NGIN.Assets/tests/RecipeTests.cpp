#include <NGIN/Assets/Recipes.hpp>
#include <NGIN/IO/FileView.hpp>
#include <iostream>
#include <stdexcept>

namespace
{
    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    template<class Test>
    void Reject(Test test, std::string_view reason)
    {
        try { test(); }
        catch (const std::runtime_error& error)
        {
            if (std::string_view(error.what()).contains(reason)) return;
            throw;
        }
        throw std::runtime_error("Expected recipe rejection");
    }
}

int main(int argc, char** argv)
try
{
    using namespace NGIN;
    using namespace Assets::Authoring;
    IO::FileView source;
    Check(argc == 2 && source.Open(IO::Path(argv[1])).has_value(), "Expected an NGAP fixture");
    const auto bytes = source.Data();
    const auto original = ValidatePack(bytes);
    const auto legacy = R"({"version":1,"meshes":[{"mesh":"102","pivot":[0,0,0],"instance":{"roughness":0.35},"graph":{"nodes":[],"outputs":{}}}]})" "\n";
    auto book = DecodeRecipes(legacy);
    if (EncodeRecipes(book) != legacy)
        throw std::runtime_error("Rewriting a v1 sidecar changed its bytes: " + EncodeRecipes(book));
    Recipes direct;
    direct[102].values["roughness"] = SurfaceValue(.35f);
    const auto baked = CookRecipes(bytes, book);
    Check(CookRecipes(bytes, direct).bytes == baked.bytes, "Headless edit differs from scene sidecar");
    Check(ValidatePack(baked.bytes).Mesh({102})->material.parameters.roughness == .35f,
          "Roughness was not lowered to an NGAP material");

    auto& edit = book.at(102);
    edit.proxy = ProxyRecipe{};
    edit.graph.nodes.push_back({"gain", "scalar", SurfaceValue(.5f)});
    edit.graph.nodes.push_back({"wet", "multiply", SurfaceValue{}, {"$roughness", "gain"}});
    edit.graph.outputs["roughness"] = "wet";
    const auto connected = CookRecipes(bytes, book);
    Check(connected.proxies.contains(102) &&
          ValidatePack(connected.bytes).Mesh({102})->material.parameters.roughness == .175f,
          "Graph or collision lost on host-only cook");
    Check(CookRecipes(bytes, DecodeRecipes(EncodeRecipes(book))).bytes == connected.bytes,
          "Graph changed after reopening");
    auto& link = edit.graph.nodes[1].inputs[1];
    link = "wet";
    Reject([&] { (void)CookRecipes(bytes, book); }, "Cycle");
    link = "missing";
    Reject([&] { (void)CookRecipes(bytes, book); }, "Unknown node");
    link = "$baseColor";
    Reject([&] { (void)CookRecipes(bytes, book); }, "incompatible pins");
    link = "gain";
    Check(CookRecipes(bytes, book).bytes == connected.bytes, "Rejected graph damaged previous input");
    ResetMaterial(edit, "roughness");
    Check(!edit.values.contains("roughness") && edit.proxy && edit.graph.nodes.size() == 2,
          "Field reset erased other authored data");
    ResetMaterial(edit, "all");
    Check(!edit.SurfaceChanged() && edit.proxy && CookRecipes(bytes, book).bytes.empty(),
          "Material reset changed collision or cooked the original surface");
    Check(original.Mesh({102})->material.shading == Assets::MaterialTemplate::Palette, "Source pack mutated");
    Reject([&] { (void)DecodeRecipes(R"({"version":2,"meshes":[]})"); }, "Unsupported");
    Reject([&] { (void)DecodeRecipes(std::string(MaxRecipeBytes + 1, ' ')); }, "2 MiB");
    Reject([&] { (void)CookRecipes(bytes.first(4), {}); }, "");
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
