#include "Camera.hpp"
#include "Streaming.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace
{
    namespace fs = std::filesystem;
    using namespace Harbor;

    void Check(bool condition, const char* message)
    {
        if (!condition) throw std::runtime_error(message);
    }

    auto Dot(Vec3 a, Vec3 b) -> float { return a.x * b.x + a.y * b.y + a.z * b.z; }

    void CheckCamera()
    {
        auto previous = Flythrough(0);
        for (int i = 1; i <= 40 * 60; ++i)
        {
            const float time = float(i) / 60;
            const auto shot = Flythrough(time);
            const auto travel = shot.eye - previous.eye;
            Check(Dot(travel, travel) < 0.02f && shot.eye.y > 1, "Camera jump or underwater eye");
            const auto view = MakeView(shot, time, true, 16.f / 9, 1280, 720, 1);
            const auto right = view.rightAspect.xyz, up = view.upGroups.xyz, forward = view.forwardTan.xyz;
            Check(std::abs(Dot(right, up)) < 1.e-5f && std::abs(Dot(forward, right)) < 1.e-5f &&
                  std::abs(Dot(Cross(right, forward), up) - 1) < 1.e-5f, "Invalid camera basis");
            previous = shot;
        }
        const auto start = Flythrough(0);
        const auto end = previous.eye - start.eye, aim = previous.target - start.target;
        Check(Dot(end, end) + Dot(aim, aim) < 1.e-8f, "Camera loop does not close");
        Check(Flythrough(0, 0, -0.5f, 35).eye.y >= 1.3f, "Orbit left the camera below sea level");
    }

    void CheckMesh()
    {
        const auto scene = BuildScene();
        Check(scene.indices.size() % 3 == 0 && scene.shadowIndexCount % 3 == 0 &&
              scene.shadowIndexCount > 0 && scene.shadowIndexCount < scene.indices.size(), "Invalid draw ranges");
        std::array<bool, MapCount> used{};
        bool boat = false, gull = false;
        for (std::size_t i = 0; i < scene.indices.size(); ++i)
        {
            const auto& vertex = scene.vertices.at(scene.indices[i]);
            const auto material = static_cast<std::size_t>(vertex.surface);
            if (material < MapCount) used[material] = true;
            const auto sea = vertex.surface == Surface::Water || vertex.surface == Surface::Foam;
            Check(sea == (i >= scene.shadowIndexCount), "Unexpected caster in the sea range");
            Check(std::isfinite(Dot(vertex.position, vertex.position)) && std::isfinite(vertex.u) &&
                  std::isfinite(vertex.v) && std::abs(Dot(vertex.normal, vertex.normal) - 1) < 0.001f,
                  "Non-finite vertex or non-unit normal");
            const auto& first = scene.vertices.at(scene.indices[i - i % 3]);
            Check(first.surface == vertex.surface && first.boatPhase == vertex.boatPhase,
                  "Mixed material or animation in triangle");
            boat |= vertex.boatPhase > 0;
            gull |= vertex.surface == Surface::Gull;
        }
        Check(boat && gull && std::ranges::all_of(used, [](bool value) { return value; }),
              "Missing animated geometry or unused streamed material");
    }

    auto Read(const fs::path& path) -> std::string
    {
        std::ifstream input(path, std::ios::binary);
        Check(input.good(), "Cannot open material pack");
        return {std::istreambuf_iterator<char>(input), {}};
    }

    void CheckCache()
    {
        const auto directory = fs::current_path() /
            ("harbor-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Check(fs::create_directory(directory), "Cannot create isolated test directory");
        struct Cleanup
        {
            fs::path path;
            ~Cleanup()
            {
                std::error_code ignored;
                fs::remove_all(path, ignored);
            }
        } cleanup{directory};

        Streaming::Cook(directory);
        const auto roof = directory / "roof.hmap", stone = directory / "stone.hmap", wood = directory / "wood.hmap";
        const auto original = Read(roof);
        const auto reference = Read(stone);
        Check(!original.empty() && original != reference, "Material packs missing or identical");
        const auto stamp = fs::last_write_time(wood);
        {
            std::fstream file(roof, std::ios::binary | std::ios::in | std::ios::out);
            file.seekp(-1, std::ios::end);
            file.put(static_cast<char>(original.back() ^ 1));
            Check(file.good(), "Unable to corrupt the high resolution level");
        }
        fs::resize_file(stone, 8);
        Streaming::Cook(directory);
        Check(Read(roof) == original && Read(stone) == reference, "Damaged material packs were not repaired");
        Check(fs::last_write_time(wood) == stamp, "Valid material pack was rewritten");
        std::size_t count = 0;
        for (const auto& file : fs::directory_iterator(directory))
        {
            Check(file.path().extension() == ".hmap", "Leftover temporary file");
            ++count;
        }
        Check(count == MapCount, "Unexpected number of material packs");
    }
}

int main()
{
    try
    {
        CheckCamera();
        CheckMesh();
        CheckCache();
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
