#include "../src/Shop.hpp"
#include <NGIN/Renderer/Interior/Reference.hpp>

#include <atomic>
#include <bit>
#include <charconv>
#include <fstream>
#include <iostream>
#include <thread>

namespace
{
    namespace S = NGIN::Scene;
    using namespace NGIN::Renderer::Interior;

    void Check(bool ok, const char *message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }

    void Verify()
    {
        Geometry geometry;
        const auto plane = [&](float y, bool red) {
            Material m{1, 1};
            const auto v = static_cast<unsigned char>(red ? 0 : 255);
            m.maps[0] = {255, v, v, 255};
            m.maps[2] = {255, 255, 0, 0};
            geometry.opaque.push_back({unsigned(geometry.indices.size()), 3, unsigned(geometry.materials.size())});
            geometry.materials.push_back(std::move(m));
            for (const Vec position : {Vec{-10, y, -10}, Vec{10, y, -10}, Vec{0, y, 10}})
            {
                geometry.indices.push_back(unsigned(geometry.vertices.size()));
                geometry.vertices.push_back({position, {0, 1, 0}});
            }
        };
        plane(0, false);
        S::Light light{.position = {0, 1, 0}, .range = 2, .radius = .1f};
        Frame frame{.eye = {0, .5f, 0}, .forward = {0, -1, 0}, .lights = {&light, 1}};
        const auto sample = [&] { return Reference::Integrator(geometry, frame).PixelAt(frame, 0, 0, 1, 1, 2048, 42); };
        const auto floor = sample();
        const float d = .9995f;
        const float fade = 1 - std::pow(d / 2, 4.f);
        const float expected = .96f * fade * fade / (std::numbers::pi_v<float> * (d * d + .01f));
        Check(std::abs(floor.direct[0] - expected) < .00001f && floor.first == Vec{} && floor.second == Vec{},
              "Unexpected point light or energy from an empty hemisphere");
        light.spot = true;
        light.direction = {0, 1, 0};
        Check(sample().direct == Vec{}, "Spot cone illuminated the wrong side");
        light.spot = false;
        plane(1.5f, true);
        const auto red = sample();
        Check(red.first[0] > .01f && red.second[0] > .001f && red.first[1] == 0 && red.second[2] == 0,
              "Diffuse paths failed to carry red light");
        light.intensity = 100;
        const auto bright = sample();
        Check(bright.firstLimited[0] < bright.first[0], "Per-channel control did not limit high energy");
        light.intensity = 1;
        Check(red.second == sample().second, "Non-reproducible sample sequence");
        plane(.75f, false);
        Check(sample().direct == Vec{}, "Opaque blocker leaked light");
        light.enabled = false;
        const auto dark = sample();
        Check(dark.direct == Vec{} && dark.first == Vec{} && dark.second == Vec{}, "Energy with no sources");
        std::cout << "CPU diffuse reference checks passed\n";
    }

    auto Number(std::string_view text, unsigned limit, unsigned minimum = 0) -> unsigned
    {
        unsigned n{};
        auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
        Check(ec == std::errc{} && end == text.data() + text.size() && n >= minimum && n <= limit,
              "Invalid reference capture parameter");
        return n;
    }

    void Capture(char **argv)
    {
        const auto width = Number(argv[4], 8192, 1), height = Number(argv[5], 8192, 1);
        const auto left = Number(argv[6], width - 1), top = Number(argv[7], height - 1);
        const auto w = Number(argv[8], width - left, 1), h = Number(argv[9], height - top, 1);
        const auto samples = Number(argv[10], 65536, 1), seed = Number(argv[11], 0xffffffffu);
        std::ifstream input(argv[2], std::ios::binary);
        Check(input.good(), "Cannot read reference scene");
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        auto doc = S::Parse(bytes);
        if (!doc)
            throw std::runtime_error(doc.error().CStr());
        Check(doc->landscape.camera.Size() != 0, "A camera key is required");
        const auto camera = doc->landscape.CameraAt(0);
        const auto c = std::cos(camera.pitch);
        Frame frame;
        frame.eye = {camera.x, camera.y, camera.z};
        frame.forward = {c * std::sin(camera.yaw), std::sin(camera.pitch), -c * std::cos(camera.yaw)};
        frame.tanHalfFov = std::tan(.5f * camera.fov);
        frame.lights = {doc->lights.data(), doc->lights.Size()};
        Settings settings;
        settings.lab = doc->authoring.Annotation("afterHoursLab") == "true";
        // Skip generation of GPU proxy data. The reference samples the
        // original indexed triangles and UVs from each opaque material batch.
        settings.indirect = NGIN::Renderer::IndirectMode::Off;
        settings.reflections = false;
        Vec displacement{};
        if (!settings.lab)
        {
            frame.shutter = 2.45f;
            for (const auto &node : doc->objects)
                if (node.id == 9001)
                    frame.shutter = std::clamp(float(node.local(1, 3)), 0.f, 2.45f);
            for (const auto &light : frame.lights)
                if (light.id == 5)
                    displacement = {light.position[0] - 2.19f, light.position[1] - 1.14f, light.position[2] + 5.24f};
        }
        const AfterHours::Shop shop(argv[1], settings, {doc->objects.data(), doc->objects.Size()});
        const Reference::Integrator solver(shop, frame, displacement);
        std::vector<Reference::Pixel> pixels(std::size_t(w) * h);
        std::atomic<unsigned> next{};
        {
            std::vector<std::jthread> workers;
            const auto threads = std::clamp(std::thread::hardware_concurrency(), 1u, std::min(8u, h));
            for (unsigned i = 0; i < threads; ++i)
                workers.emplace_back([&] {
                    for (auto y = next++; y < h; y = next++)
                        for (unsigned x = 0; x < w; ++x)
                            pixels[y * w + x] = solver.PixelAt(frame, left + x, top + y, width, height, samples, seed);
                });
        }
        static_assert(std::endian::native == std::endian::little && sizeof(Reference::Pixel) == 48);
        std::ofstream output;
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output.open(argv[3], std::ios::binary);
        output.write(reinterpret_cast<const char *>(pixels.data()), std::streamsize(pixels.size() * sizeof(pixels[0])));
        output.close();
        std::cout << w << "x" << h << " diffuse reference, " << samples << " samples per pixel\n";
    }
} // namespace

int main(int argc, char **argv)
{
    try
    {
        if (argc == 2 && std::string_view(argv[1]) == "--verify")
            Verify();
        else if (argc == 12)
            Capture(argv);
        else
            throw std::runtime_error("Expected --verify or STAGE SCENE OUTPUT WIDTH HEIGHT X Y W H SAMPLES SEED");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
