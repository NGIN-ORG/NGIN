#include "../src/Layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace Harbor;

    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

    auto Read(const NGIN::Scene::Document& doc) -> Placements
    {
        Check(IsHarbor(doc), "Missing scene marker");
        return ReadLayout({doc.objects.data(), doc.objects.Size()});
    }

    void Test(const char* path)
    {
        std::ifstream input(path);
        Check(input.good(), "Cannot open harbor scene");
        auto doc = NGIN::Scene::Parse(std::string(std::istreambuf_iterator<char>(input), {}));
        Check(bool(doc), "Unable to parse harbor scene");
        auto parts = Read(*doc);
        Ranges ranges;
        const auto original = BuildScene();
        const auto authored = BuildScene(parts, &ranges);
        Check(original.indices == authored.indices && original.shadowIndexCount == authored.shadowIndexCount &&
                  original.vertices.size() == authored.vertices.size() &&
                  !std::memcmp(original.vertices.data(), authored.vertices.data(), original.vertices.size() * sizeof(Vertex)),
              "Default layout changed the generated harbor");
        Check(parts.size() == 28 && parts.size() == ranges.size(), "Missing editable parts");
        for (const auto& range : ranges)
            Check(range.indexCount && range.firstIndex + range.indexCount <= authored.shadowIndexCount,
                  "Invalid pick or shadow range");

        auto boat = std::ranges::find(doc->objects, 10011, &NGIN::Scene::Object::id);
        Check(boat != doc->objects.end(), "Missing blue sloop");
        const auto it = std::ranges::find(ranges, boat->id, &Range::object);
        Check(it != ranges.end(), "Missing blue sloop range");
        boat->local(0, 3) += 2;
        auto saved = NGIN::Scene::Serialize(*doc);
        Check(bool(saved), "Unable to save edited harbor");
        auto reopened = NGIN::Scene::Parse(saved->View());
        Check(bool(reopened), "Unable to reopen edited harbor");
        const auto edited = BuildScene(Read(*reopened));
        for (auto i = it->firstIndex; i < it->firstIndex + it->indexCount; ++i)
        {
            const auto idx = authored.indices.at(i);
            const auto& a = authored.vertices.at(idx);
            const auto& b = edited.vertices.at(idx);
            Check(std::abs(b.position.x - a.position.x - 2) < .0001f &&
                      std::abs(b.boatPivot.x - a.boatPivot.x - 2) < .0001f && b.boatPhase == a.boatPhase,
                  "Boat position, animation pivot or phase lost after save");
        }

        const auto lighthouse = std::ranges::find(parts, 1, &Placement::key);
        Check(lighthouse != parts.end(), "Missing lighthouse");
        auto copy = *lighthouse;
        parts.erase(lighthouse);
        const auto smaller = BuildScene(parts);
        Check(smaller.shadowIndexCount < authored.shadowIndexCount, "Deleted lighthouse still casts shadows");
        parts.push_back(copy);
        copy.object = 20001;
        copy.world(2, 3) += 3;
        parts.push_back(copy);
        const auto larger = BuildScene(parts);
        Check(larger.shadowIndexCount - authored.shadowIndexCount == authored.shadowIndexCount - smaller.shadowIndexCount,
              "Duplicate geometry missing from shadows");
        for (auto index : larger.indices)
            Check(index < larger.vertices.size(), "Duplicate has invalid indices");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 2, "Expected a harbor scene path");
    Test(argv[1]);
    std::cout << "Harbor layout passed\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
