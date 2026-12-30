#include "../src/Architecture.hpp"
#include "../src/Chapel.hpp"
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
        CheckChapel(binary.filename() == "bin" ? binary.parent_path() : binary);
        std::cout << "Chapel placements passed\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
