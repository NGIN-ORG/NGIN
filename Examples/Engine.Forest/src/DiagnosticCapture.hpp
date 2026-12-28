#pragma once

#include "DiagnosticFormat.hpp"
#include "Renderer.hpp"

#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>

namespace Forest::Diagnostics
{
    namespace FS = std::filesystem;
    static_assert(std::endian::native == std::endian::little);

    struct Camera
    {
        Vec3 eye, direction;
        float halfFovTangent, daylight, speed;
    };

    inline auto Cameras() -> std::array<Camera, Shots.size()>
    {
        // Anchor to the unedited landscape. A sculpting change in a candidate
        // scene must move the ground, never the reference eye.
        const auto raised = [](float x, float z, float offset) {
            return Vec3{x, Height(x, z, {}) + offset, z};
        };
        const auto maple = raised(Trail(-3.f) + 3.3f, -3.f, 1.52f);
        return {{
            {maple + Vec3{-1.14f,-.2f,-1.15f}, {.87f,.095f,1}, .43f, .8f, .14f},
            {maple + Vec3{-.42f,.08f,2.38f}, {-.37f,.54f,-.82f}, .48f, .3f, .28f},
            {raised(144,-109,1.65f), {1,-.07f,0}, .59f, .81f, .84f},
            {{-.46f,2.33f,-16.4f}, {.15f,1.56f,-1}, .65f, .62f, .24f},
            {raised(-291,74,15.8f), {.965f,-.21f,-.257f}, .55f, .85f, 2.4f}
        }};
    }

    inline auto Pose(Frame scene, const Camera& camera, int tick) -> Frame
    {
        const auto time = float(tick - int(Poster)) / float(Frames);
        scene.forward = Unit(camera.direction);
        scene.eye = camera.eye + Unit(Cross(scene.forward, {0,1,0})) * (time * camera.speed);
        scene.seconds = 8.375f + time;
        scene.sunlight = camera.daylight;
        scene.fov = camera.halfFovTangent;
        scene.wind = 1;
        scene.shadows = scene.culling = true;
        scene.debug = 0;
        scene.sprites = {};
        scene.hud = {};
        scene.amber = {};
        return scene;
    }

    inline auto Output(const FS::path& path) -> std::ofstream
    {
        std::ofstream out;
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.open(path, std::ios::binary | std::ios::noreplace);
        return out;
    }

    template<class T>
    void Write(std::ofstream& file, const std::vector<T>& data)
    {
        file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size() * sizeof(T)));
    }

    inline void Display(const FS::path& path, const Image& image)
    {
        auto file = Output(path);
        file << Header(image.width, image.height, "P6");
        std::vector<unsigned char> row(3 * image.width);
        for (unsigned y = 0; y < image.height; ++y)
        {
            for (unsigned x = 0; x < image.width; ++x)
                for (unsigned c = 0; c < 3; ++c)
                    row[x * 3 + c] = image.rgba[(y * image.width + x) * 4 + c];
            Write(file, row);
        }
        file.close();
    }

    // Decode finite IEEE binary16 exactly, including signed subnormals.
    inline auto Half(std::uint16_t bits) -> float
    {
        const int exponent = (bits >> 10) & 31;
        if (exponent == 31) throw std::runtime_error("Non-finite diagnostic channel");
        const auto significand = float((bits & 1023) + (exponent ? 1024 : 0));
        return std::ldexp(bits & 32768 ? -significand : significand, exponent ? exponent - 25 : -24);
    }

    inline void Layers(const FS::path& shot, G::Device& device, G::Buffer readback,
                       unsigned width, unsigned height, unsigned pitch,
                       std::span<const NGIN::UInt64> owners, NGIN::UInt64 woodland)
    {
        auto scene = Output(shot / "linear.pfm");
        auto motion = Output(shot / "motion.pfm");
        auto depth = Output(shot / "depth.pfm");
        auto ids = Output(shot / "objects.u64le");
        scene << Header(width, height, "PF");
        motion << Header(width, height, "PF");
        depth << Header(width, height, "Pf");
        const auto plane = std::uint64_t(height) * pitch;
        std::vector<std::uint16_t> lighting(width * 4), history(width * 4);
        std::vector<float> hits(width * 4), linear(width * 3), vectors(width * 3), z(width);
        std::vector<NGIN::UInt64> objects(std::size_t(width) * height);
        bool hasSurface = false, hasMotion = false, hasLight = false;
        // PFM stores scanlines bottom first. The object buffer and PPM start at the top.
        for (unsigned row = 0; row < height; ++row)
        {
            const auto y = height - 1 - row;
            const auto offset = std::uint64_t(y) * pitch;
            Require(device.Read(readback, offset, std::as_writable_bytes(std::span(lighting))));
            Require(device.Read(readback, plane + offset, std::as_writable_bytes(std::span(history))));
            Require(device.Read(readback, 2 * (plane + offset), std::as_writable_bytes(std::span(hits))));
            for (unsigned x = 0; x < width; ++x)
            {
                const auto i = x * 4;
                for (unsigned c = 0; c < 3; ++c)
                {
                    linear[x * 3 + c] = Half(lighting[i + c]);
                    vectors[x * 3 + c] = Half(history[i + c]);
                    hasLight |= linear[x * 3 + c] > 0;
                }
                z[x] = hits[i + 2];
                if (!(z[x] >= 0 && z[x] <= 1)) throw std::runtime_error("Invalid reversed depth");
                const auto word = [](float value) {
                    if (!(value >= 0 && value <= 65535 && value == std::floor(value)))
                        throw std::runtime_error("Corrupt triangle ordinal");
                    return unsigned(value);
                };
                const auto ordinal = word(hits[i]) | (word(hits[i + 1]) << 16);
                if (!ordinal)
                {
                    if (z[x] != 0) throw std::runtime_error("Unowned geometry in diagnostic depth");
                    continue;
                }
                const auto object = ordinal <= owners.size() ? owners[ordinal - 1] : woodland;
                if (!object) throw std::runtime_error("Geometry without an owning scene object");
                objects[std::size_t(y) * width + x] = object;
                hasSurface = true;
                hasMotion |= vectors[x * 3] != 0 || vectors[x * 3 + 1] != 0;
            }
            Write(scene, linear);
            Write(motion, vectors);
            Write(depth, z);
        }
        if (!hasSurface || !hasMotion || !hasLight)
            throw std::runtime_error("Empty diagnostic plane for " + shot.string());
        Write(ids, objects);
        scene.close();
        motion.close();
        depth.close();
        ids.close();
    }
}
