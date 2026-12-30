#include "../src/Shop.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    namespace S = NGIN::Scene;
    using namespace AfterHours;
    using Path = std::filesystem::path;

    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

    auto ParseScene(std::string_view contents) -> S::Document
    {
        auto document = S::Parse(contents);
        if (!document)
            throw std::runtime_error(document.error().CStr());
        return std::move(*document);
    }

    auto ReadScene(const Path& path) -> S::Document
    {
        std::ifstream file(path, std::ios::binary);
        Check(file.good(), "Cannot open scene");
        return ParseScene(std::string(std::istreambuf_iterator<char>(file), {}));
    }

    auto Nodes(const S::Document& doc) -> std::span<const S::Object>
    {
        return {doc.objects.data(), doc.objects.Size()};
    }

    void CheckShop(const Path& directory)
    {
        auto workshop = ReadScene(directory / "after-hours.scene.json");
        auto bench = ReadScene(directory / "bench.scene.json");
        Check(bench.authoring.Annotation("afterHoursBench") == "true", "Missing bench variant");
        Check(bench.objects.Size() > workshop.objects.Size(), "Welding rig missing from bench");
        const auto initial = ShopRevision(Nodes(workshop));
        auto door = std::ranges::find(workshop.objects, 9001, &S::Object::id);
        Check(door != workshop.objects.end(), "Missing door");
        door->local(1, 3) = 2.45;
        Check(ShopRevision(Nodes(workshop)) == initial, "Door motion invalidated static uploads");
        auto sign = std::ranges::find_if(workshop.objects, [](const auto& node) { return node.Name() == "OPEN sign"; });
        Check(sign != workshop.objects.end(), "Missing sign");
        // Exercise the real .ahm reader using one tracked neon asset. The
        // standalone mesh, shadow and GI conversion needs no GPU or scans.
        Shop original(directory, {}, {&*sign, 1});
        sign->local(0, 3) += 2;
        Check(ShopRevision(Nodes(workshop)) != initial, "Object edit missed by geometry invalidation");
        auto saved = S::Serialize(workshop);
        Check(bool(saved), "Unable to serialize workshop");
        auto reopened = ParseScene(saved->View());
        auto moved = std::ranges::find(reopened.objects, sign->id, &S::Object::id);
        Check(moved != reopened.objects.end(), "Lost sign on reopen");
        Shop edited(directory, {}, {&*moved, 1});
        Check(!original.vertices.empty() && !original.triangles.empty(), "Missing sign geometry");
        Check(std::abs(edited.vertices[0].position[0] - original.vertices[0].position[0] - 2) < .001,
              "Sign edit missing from raster geometry");
        Check(std::abs(edited.triangles[0][0] - original.triangles[0][0] - 2) < .001,
              "Sign edit missing from GI geometry");
        Check(bool(moved->SetAnnotation("shop", R"({"asset":"../open"})")), "Cannot set test metadata");
        try
        {
            Shop invalid(directory, {}, {&*moved, 1});
        }
        catch (const std::runtime_error& error)
        {
            Check(std::string_view(error.what()).starts_with("Invalid shop placement"), "Unsafe cook name reached I/O");
            return;
        }
        throw std::runtime_error("Accepted unsafe cook name");
    }

    void CheckLab(const Path& directory)
    {
        auto lab = ReadScene(directory / "bleed.scene.json");
        const Settings settings{.lab = true};
        ShopPicker picker;
        const Shop initial(directory, settings, Nodes(lab), &picker);
        std::array<double, 3> point{};
        const auto look = [&](double x) { return picker.Pick({x, .62, 4}, {0, 0, -1}, point); };
        Check(look(-.52) == 10005 && std::abs(point[2] - 1.10) < .001, "Incorrect sphere pick");
        picker.cart = {1, 0, 0};
        Check(look(-.52) != 10005 && look(.48) == 10005, "Moving sphere selection drifted");
        auto sphere = std::ranges::find(lab.objects, 10005, &S::Object::id);
        Check(sphere != lab.objects.end(), "Missing ball");
        sphere->parent = 800;
        S::Object parent;
        parent.id = 800;
        parent.local(0, 3) = .8;
        lab.objects.PushBack(std::move(parent));
        const Shop shifted(directory, settings, Nodes(lab), &picker);
        Check(look(.28) == 10005, "Transform-only parent ignored");
        Check(std::abs(shifted.cartTriangles[0][0] - initial.cartTriangles[0][0] - .8) < .001,
              "Parent transform missing from ray scene");
        S::Document changed;
        for (const auto& node : lab.objects)
            if (node.id != 10005)
                changed.objects.PushBack(node);
        const Shop removed(directory, settings, Nodes(changed), &picker);
        Check(removed.cartTriangles.empty() && removed.indices.size() < shifted.indices.size() &&
              look(.28) != 10005, "Deleted object remained in the scene");
        Check(!HasShopGeometry({}) && HasShopGeometry(Nodes(changed)), "Wrong empty scene handling");
    }
} // namespace

int main(int argc, char** argv)
try
{
    const auto binary = std::filesystem::absolute(argv[0]).parent_path();
    const auto directory = binary.filename() == "bin" ? binary.parent_path() : binary;
    CheckShop(directory);
    CheckLab(directory);
    // Optionally check the full asset set from a staged player.
    if (argc == 2)
        for (const auto* name : {"after-hours.scene.json", "bench.scene.json"})
        {
            auto doc = ReadScene(directory / name);
            const AfterHours::Shop shop(argv[1], {}, Nodes(doc));
            Check(shop.glass.size() == 2 && shop.cartStart > shop.shutterStart && !shop.cartTriangles.empty(),
                  "Missing window, shutter or cart");
            Check(std::abs(shop.partition[2] - 1.f) < .001f, "Divider opening width changed");
            std::cout << name << " contains " << shop.indices.size() / 3 << " triangles\n";
        }
    std::cout << "After Hours placements passed\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
