#include "Checks.hpp"

#include <NGIN/Math/Projection.hpp>
#include <algorithm>
#include <chrono>
#include <iostream>

namespace Moss
{
    namespace
    {
        void Check(bool success, const char* message)
        {
            if (!success) throw std::runtime_error(message);
        }

        auto Sprite(UInt64 id, int pose, float x, float y, float scale = 16) -> R::Instance
        {
            return {id, {7401 + UInt64(pose)}, Math::AffineMatrix3F{
                scale, 0, 0, x, 0, scale, 0, -y, 0, 0, 1, -2}};
        }

        auto Page(G::Device& device, const Assets::PackView& pack) -> std::unique_ptr<R::Pipeline>
        {
            auto cmd = Require(device.Record());
            const std::array ids{Assets::AssetId{7401}, Assets::AssetId{7409}, Assets::AssetId{7410}};
            auto pipeline = Require(R::Create2D(device, cmd, G::Format::RGBA8, pack, ids));
            Require(device.Wait(Require(device.Submit(Require(cmd.Close())))));
            return pipeline;
        }

        // Order probes deliberately drop the atlas owner before recording.
        // Submitted command lists and the graph must retain the page through readback.
        using Probe = std::array<UInt32, 64 * 64>;
        auto Render(G::Device& device, std::unique_ptr<R::Pipeline>& page, std::span<const R::Instance> items,
                    Probe* pixels = nullptr) -> double
        {
            const unsigned size = pixels ? 64 : 1024;
            RG::Graph graph;
            const auto color = Require(graph.CreateTexture({size, size, G::Format::RGBA8, "Sprite workload"}));
            const auto ortho = Math::Orthographic(0.f, float(size), -float(size), 0.f, .1f, 10.f,
                                                  Math::Handedness::Right, Math::ClipDepthRange::OneToZero);
            Require(page->AddPasses(graph, {color, size, size}, ortho, items));
            const auto finish = [](G::CommandRecorder&, const RG::Resources&) -> G::Result<void> { return {}; };
            G::Buffer buffer{};
            if (pixels)
            {
                page.reset();
                buffer = Require(device.CreateBuffer({sizeof(Probe), G::Memory::Readback, "Overlap pixels"}));
                Require(graph.Import(buffer, G::Access::CopyDest));
                graph.Add({"Copy", G::Queue::Graphics, {{color, G::Access::CopySource}, {buffer, G::Access::CopyDest}},
                           [=](G::CommandRecorder& cmd, const RG::Resources& resources) {
                               return cmd.CopyTexture(resources[color], buffer, size * 4, false);
                           }});
                graph.Add({"Read", G::Queue::Graphics, {{buffer, G::Access::HostRead}}, finish, true});
            }
            else graph.Add({"Finish", G::Queue::Graphics, {{color, G::Access::CopySource}}, finish, true});
            const auto plan = Require(graph.Compile());
            const auto points = Require(plan.Execute(device));
            Require(device.Wait(points.back()));
            if (pixels)
            {
                Require(device.Read(buffer, 0, std::as_writable_bytes(std::span(*pixels))));
                Require(device.Destroy(buffer));
                return 0;
            }
            const auto times = Require(plan.PassTimings(points, Require(device.DrainGpuTimings())));
            for (std::size_t i = 0; i < times.size(); ++i)
                if (plan.Passes()[i].name == "NGIN.Renderer.2D" && times[i]) return *times[i] / 1e6;
            throw std::runtime_error("Missing GPU sprite pass timing");
        }

        void Order(G::Device& device, const Assets::PackView& pack)
        {
            const auto wing = Sprite(1, 8, 32, 25), fox = Sprite(2, 0, 32, 37);
            auto wing2 = wing;
            wing2.id = 3;
            const auto sample = [&](const auto& items) {
                auto page = Page(device, pack);
                Probe output{};
                Render(device, page, items, &output);
                return output;
            };
            const auto ordered = sample(std::array{wing, fox, wing2});
            const auto grouped = sample(std::array{wing, wing2, fox});
            const auto single = sample(std::array{fox});
            // This wing texel has alpha 175. It covers the fox's opaque cheek.
            constexpr int index = 24 * 64 + 36;
            Check((single[index] & 255) == (grouped[index] & 255), "Opaque sprite lost painter order");
            constexpr unsigned tint[]{255, 242, 171};
            for (int c = 0; c < 3; ++c)
            {
                const int before = (single[index] >> (8 * c)) & 255;
                const int after = (ordered[index] >> (8 * c)) & 255;
                const int expected = (int(tint[c]) * 175 + before * 80 + 127) / 255;
                Check(std::abs(after - expected) <= 1, "Overlapping alpha across mesh changes");
            }
            Check(ordered != grouped, "Transparent meshes were reordered");
        }
    }

    void Verify(G::Device& device, const Assets::PackView& pack, const Level& level)
    {
        Order(device, pack);
        Game game(level);
        Drawing drawing(device, G::Format::RGBA8, pack, level);
        Screen screen;
        screen.hidden = true;
        const auto capture = [&] { return drawing.Capture(game, screen, 512, 288); };
        const auto same = [](const Image& a, const Image& b) { return std::ranges::equal(a.pixels, b.pixels); };
        const auto start = capture();
        screen.camera.Follow(.49, 0, false);
        Check(same(start, capture()), "Fractional camera moved pixel edges");
        screen.camera.Follow(.51, 0, false);
        const auto shifted = capture();
        screen.camera.Follow(1, 0, false);
        Check(!same(start, shifted) && same(shifted, capture()), "Pixel snapping failed at a camera edge");
        screen.camera.Follow(0, 0, false);
        drawing.Load(pack);
        Check(same(start, capture()), "Atlas replacement changed the frame");
        auto edited = level;
        edited.Set(Chunk, 6, '#');
        edited.Set(Chunk - 1, 6, '#');
        drawing.Paint(edited);
        const auto changed = capture();
        Check(!same(start, changed), "Tile edits did not reach GPU");
        for (int x = 15 * Tile; x < 17 * Tile; ++x)
        {
            const int pos = 512 * (6 * Tile + 4) + x;
            Check(changed.pixels[pos] != start.pixels[pos], "Gap in edited tile strip");
        }
        drawing.Paint(level);
        Check(same(start, capture()), "Chunk undo left visible seams");
        for (int i = 0; i < 156; ++i) game.Step({1, i >= 122});
        screen.camera.Follow(86, 0, false);
        Check(!same(start, capture()), "Simulation or parallax did not move");
        std::cout << "Verified sprite ordering, atlas replacement, tile seams and motion\n";
    }

    void Benchmark(G::Device& device, const Assets::PackView& pack, unsigned samples)
    {
        using Clock = std::chrono::steady_clock;
        constexpr unsigned count = 100000;
        auto page = Page(device, pack);
        Require(device.SetGpuTiming(true));
        Containers::Vector<R::Instance> items;
        items.Reserve(count);
        for (const unsigned batch : {count / 2, 256u})
        {
            double sort{}, draw{}, clipped{};
            unsigned draws{};
            for (unsigned frame = 0; frame <= samples; ++frame)
            {
                items.Clear();
                for (unsigned i = 0; i < count; ++i)
                {
                    const unsigned rank = (i * 7919 + frame) % count;
                    const float x = float((rank * 73 + frame * 3) % 1024);
                    const float y = float((rank * 17 + rank / 32 + frame) % 1024);
                    items.PushBack(Sprite(rank + 1, 8 + int(rank / batch % 2), x, y, 8));
                }
                const auto before = Clock::now();
                std::ranges::sort(items, {}, &R::Instance::id);
                const auto sorted = Clock::now();
                draws = 1;
                for (unsigned i = 1; i < count; ++i) draws += items[i-1].mesh != items[i].mesh;
                const auto measure = [&] { return Render(device, page, {items.data(), items.Size()}); };
                const auto visible = measure();
                for (auto& item : items) item.transform.Data()[3] = -64;
                const auto hidden = measure();
                if (frame)
                {
                    sort += std::chrono::duration<double, std::milli>(sorted - before).count();
                    draw += visible;
                    clipped += hidden;
                }
            }
            std::cout << count << " moving sprites, " << samples << " measured frames, " << draws
                      << " draws, " << (count + draws) * sizeof(Math::Matrix4F) << " transform upload bytes, sort "
                      << sort / samples << " ms, GPU sprites " << draw / samples << " ms, clipped "
                      << clipped / samples << " ms, raster + blend delta " << (draw - clipped) / samples << " ms\n";
        }
    }
}
