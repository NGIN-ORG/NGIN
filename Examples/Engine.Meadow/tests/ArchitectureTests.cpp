#include "../src/Rooms.hpp"
#include "../preview/RoomPicker.hpp"
#include <cstring>
#include <fstream>
#include <iostream>

namespace
{
    using namespace Meadow;
    namespace S = NGIN::Scene;
    using Path = std::filesystem::path;

    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

    auto ReadParts(const S::Document& doc) -> ArchitecturePoses
    {
        Check(AuthoredChapel(doc), "Missing chapelParts");
        return ReadArchitecture({doc.objects.data(), doc.objects.Size()}, "chapelPart");
    }

    auto CountIndices(const Geometry& geometry) -> std::size_t
    {
        std::size_t count{};
        for (const auto& model : geometry.models)
        {
            for (auto index : model.indices)
                Check(index < model.vertices.size(), "Invalid triangle index");
            count += model.indices.size();
        }
        return count;
    }

    void CheckSponza(const Path& directory)
    {
        std::ifstream file(directory / "sponza.scene.json");
        auto scene = S::Parse(std::string(std::istreambuf_iterator<char>(file), {}));
        Check(bool(scene), "Unable to parse Sponza scene");
        const auto read = [](const S::Document& doc) {
            return RoomLayout::Read(doc, {doc.objects.data(), doc.objects.Size()});
        };
        const auto layout = read(*scene);
        Check(layout.authored && layout.poses.size() == 25, "Missing Sponza groups");
        scene->lights[0].intensity += 1;
        scene->landscape.camera[0].y += 1;
        Check(read(*scene) == layout, "Lighting or camera invalidated architecture");
        ArchitectureRanges ranges;
        auto authored = layout.Build(directory, true, 0, &ranges);
        const auto baseline = LoadSponza(directory / "sponza.bin");
        Check(ranges.size() == 25 && authored.models.size() == 25, "Missing mesh or pick range");
        for (std::size_t i = 0; i < baseline.models.size(); ++i)
        {
            const auto& a = baseline.models[i];
            const auto& b = authored.models[i];
            Check(a.id == b.id && a.indices == b.indices && a.albedo == b.albedo && a.normal == b.normal &&
                      a.vertices.size() == b.vertices.size() &&
                      !std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(Vertex)),
                  "Authored geometry changed the default Sponza mesh");
        }
        RoomPicker picker;
        picker.Adopt(std::move(authored), std::move(ranges));
        std::array<double, 3> hit{};
        Check(picker.Pick({0, 1, 0}, {0, -1, 0}, hit) == 217, "Floor not selectable");
        auto floor = std::ranges::find(scene->objects, 217, &S::Object::id);
        Check(floor != scene->objects.end(), "Missing floor object");
        floor->parent = 701;
        S::Object parent;
        parent.id = 701;
        parent.local(1, 3) = 2;
        scene->objects.PushBack(parent);
        auto saved = S::Serialize(*scene);
        Check(bool(saved), "Unable to save Sponza");
        auto reopened = S::Parse(saved->View());
        Check(bool(reopened), "Unable to reopen Sponza");
        auto edited = read(*reopened);
        Check(edited != layout, "Parent transform did not invalidate geometry");
        auto floorPose = std::ranges::find(edited.poses, 217, &ArchitecturePose::object);
        Check(floorPose != edited.poses.end(), "Missing floor pose");
        auto copy = *floorPose;
        copy.object = 702;
        copy.world(1, 3) += 1;
        copy.world(0, 0) = -1;
        edited.poses = {*floorPose, copy};
        ranges.clear();
        auto changed = edited.Build(directory, true, 0, &ranges);
        Check(changed.models.size() == 1 && ranges.size() == 2, "Duplicated floor was not batched");
        const auto& mesh = changed.models.front();
        Check(mesh.indices.at(ranges[1].firstIndex + 1) == mesh.indices[2] + mesh.vertices.size() / 2,
              "Mirroring lost the original face winding");
        const auto before = hit[1];
        picker.Adopt(std::move(changed), std::move(ranges));
        Check(picker.Pick({0, 2.5, 0}, {0, -1, 0}, hit) == 217 && std::abs(hit[1] - before - 2) < .001,
              "Saved transform or parent lost");
        Check(picker.Pick({0, 3.5, 0}, {0, -1, 0}, hit) == 702 && std::abs(hit[1] - before - 3) < .001,
              "Copied floor was not independently selectable");
        edited.poses.clear();
        Check(edited.Build(directory, true, 0).models.empty(), "Deleting all groups restored defaults");
    }

    void CheckChapel(const Path& directory)
    {
        std::ifstream file(directory / "chapel.scene.json");
        Check(file.good(), "Cannot open scene");
        auto scene = S::Parse(std::string(std::istreambuf_iterator<char>(file), {}));
        Check(bool(scene), "Unable to parse scene");
        auto parts = ReadParts(*scene);
        Check(parts.size() == 14, "Missing furnishings");

        constexpr float opened = .76f;
        ArchitectureRanges ranges;
        for (float door : {0.f, opened})
        {
            ranges.clear();
            const auto baseline = BuildChapel(directory, door);
            const auto authored = BuildChapel(directory, door, parts, &ranges);
            for (std::size_t i = 0; i < baseline.models.size(); ++i)
            {
                const auto& a = baseline.models[i];
                const auto& b = authored.models.at(i);
                Check(a.indices == b.indices && a.vertices.size() == b.vertices.size() &&
                          !std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(Vertex)),
                      "Authored geometry changed the default chapel");
            }
        }
        for (auto& part : parts)
            Check(std::ranges::find(ranges, part.object, &ArchitectureRange::object) != ranges.end(),
                  "Missing object pick range");

        auto leaf = std::ranges::find(scene->objects, 10001, &S::Object::id);
        Check(leaf != scene->objects.end(), "Missing door");
        leaf->local(0, 3) += 1;
        auto saved = S::Serialize(*scene);
        Check(bool(saved), "Unable to save scene");
        auto reopened = S::Parse(saved->View());
        Check(bool(reopened), "Unable to reopen scene");
        const auto edited = BuildChapel(directory, opened, ReadParts(*reopened));
        const auto original = BuildChapel(directory, opened);
        const auto count = CountIndices(original);
        std::size_t leafIndices{};
        for (const auto& range : ranges)
        {
            const bool moved = range.object == leaf->id;
            if (moved)
                leafIndices += range.indexCount;
            const auto model = std::ranges::find(original.models, range.model, &Model::id);
            Check(model != original.models.end(), "Missing model");
            const auto& changed = edited.models.at(model - original.models.begin());
            for (std::size_t i = range.firstIndex; i < range.firstIndex + range.indexCount; ++i)
            {
                const auto idx = model->indices.at(i);
                Check(std::abs(changed.vertices.at(idx).x - model->vertices.at(idx).x - float(moved)) < .0001f,
                      "Door transform lost or applied outside the selected object");
            }
        }
        auto duplicate = *std::ranges::find(parts, leaf->id, &ArchitecturePose::object);
        duplicate.object = 10101;
        duplicate.world(0, 3) += 2;
        parts.push_back(duplicate);
        ranges.clear();
        const auto copied = BuildChapel(directory, opened, parts, &ranges);
        Check(CountIndices(copied) == count + leafIndices, "Door duplication failed");
        const auto copy = std::ranges::find(ranges, duplicate.object, &ArchitectureRange::object);
        Check(copy != ranges.end(), "Missing duplicated door pick range");
        const auto source = std::ranges::find_if(ranges, [&](const auto& range) {
            return range.model == copy->model && range.object == leaf->id;
        });
        Check(source != ranges.end(), "Missing source door pick range");
        const auto model = std::ranges::find(copied.models, copy->model, &Model::id);
        Check(model != copied.models.end(), "Missing duplicate model");
        const auto& a = model->vertices.at(model->indices.at(source->firstIndex));
        const auto& b = model->vertices.at(model->indices.at(copy->firstIndex));
        Check(std::abs(b.x - a.x - 2) < .0001f, "Duplicate reused the source transform");
        std::erase_if(parts, [](const auto& pose) { return pose.key == 1; });
        Check(CountIndices(BuildChapel(directory, opened, parts)) == count - leafIndices, "Door deletion failed");
        const auto shell = CountIndices(BuildChapel(directory, opened, {}));
        Check(shell && shell < count - leafIndices, "Empty scene respawned deleted objects");
    }
}

int main(int, char** argv)
{
    try
    {
        const auto binary = std::filesystem::absolute(argv[0]).parent_path();
        const auto directory = binary.filename() == "bin" ? binary.parent_path() : binary;
        CheckChapel(directory);
        CheckSponza(directory);
        std::cout << "Chapel and Sponza placements passed\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
