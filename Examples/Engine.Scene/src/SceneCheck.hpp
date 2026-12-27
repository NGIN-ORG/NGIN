#pragma once

#include "Draw.hpp"

namespace Player
{
    namespace Check
    {
        constexpr UInt32 Width = 320, Height = 192;
        using Pixel = std::array<UInt8, 4>;
        using Image = std::array<Pixel, Width * Height>;

        void Capture(G::Device& device, Drawing& drawing, const World::Snapshot& snapshot, bool debug, Image& image)
        {
            RG::Graph graph;
            const auto color = Require(graph.CreateTexture({Width, Height, G::Format::RGBA8, "Scene check"}));
            drawing.AddScene(graph, {color, Width, Height}, snapshot, debug);
            const auto buffer = Require(device.CreateBuffer({sizeof(image), G::Memory::Readback, "Scene pixels"}));
            Require(graph.Import(buffer, G::Access::CopyDest));
            graph.Add({"Read scene", G::Queue::Graphics,
                       {{color, G::Access::CopySource}, {buffer, G::Access::CopyDest}},
                       [=](G::CommandRecorder& cmd, const RG::Resources& resources) {
                           return cmd.CopyTexture(resources[color], buffer, Width * sizeof(Pixel), false);
                       }});
            graph.Add({"Read on host", G::Queue::Graphics, {{buffer, G::Access::HostRead}},
                       [](G::CommandRecorder&, const RG::Resources&) -> G::Result<void> { return {}; }, true});
            const auto points = Require(Require(graph.Compile()).Execute(device));
            Require(device.Wait(points.back()));
            Require(device.Read(buffer, 0, std::as_writable_bytes(std::span(image))));
            Require(device.Destroy(buffer));
        }

        // Every origin in these two fixtures is at the base of a visible mesh.
        // Look for its cross, check the surface just above it and preserve the
        // rest of the image exactly, including the other objects and background.
        auto Compare(const Image& plain, const Image& marked, UIntSize count) -> UInt64
        {
            UInt64 xSum = 0;
            UIntSize centers = 0, changed = 0;
            const auto pink = [&](UIntSize i) {
                const auto& p = marked[i];
                return p[0] == 255 && p[1] >= 30 && p[1] <= 31 && p[2] == 140 && p[3] == 255;
            };
            for (UIntSize i = 0; i < plain.size(); ++i)
            {
                if (plain[i] == marked[i]) continue;
                if (!pink(i)) throw std::runtime_error("Overlay changed the scene outside its markers");
                ++changed;
                if (i < 7 * Width || i + 7 * Width >= plain.size() || i % Width < 7 || i % Width + 7 >= Width)
                    continue;
                if (!pink(i - 7) || !pink(i + 7) || !pink(i - 7 * Width) || !pink(i + 7 * Width)) continue;
                if (plain[i - 4 * Width] == plain[0]) throw std::runtime_error("Detached origin marker");
                ++centers;
                xSum += i % Width;
            }
            if (!count || centers != count || changed != count * (2 * 15 * 3 - 3 * 3))
                throw std::runtime_error("Wrong object count or debug cross footprint");
            return xSum;
        }

        void Scene(G::Device& device, const Assets::PackView& pack, const NGIN::Scene::Document& scene)
        {
            World::World world(scene);
            Drawing drawing(device, G::Format::RGBA8, pack, scene);
            auto plain = std::make_unique<Image>();
            auto marked = std::make_unique<Image>();
            const auto checkPose = [&] {
                const auto snapshot = world.Extract();
                Capture(device, drawing, snapshot, false, *plain);
                Capture(device, drawing, snapshot, true, *marked);
                return Compare(*plain, *marked, snapshot.objects.Size());
            };
            const auto initial = checkPose();
            if (!world.SetVelocity(1, Math::Vector3D{1, 0, 0})) throw std::runtime_error("Missing scene root");
            for (int i = 0; i < 15; ++i) world.Step();
            if (checkPose() <= initial) throw std::runtime_error("Root motion did not reach the rendered scene");
            drawing.Drain();
        }
    }
}
