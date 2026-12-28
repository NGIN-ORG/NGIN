// Exercise real worker generation, upload admission and retirement with
// a stand-in for GPU storage. Verify the fade seen by every 32 m leaf.
#include "../src/TileStream.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace Meadow;
    constexpr unsigned Roots = 15, Nodes = 1365;
    constexpr float Delta = 1.f / 60;

    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

    struct Coverage
    {
        std::vector<TileView> views;
        std::vector<float> prior;
        unsigned frames{}, visited{};

        explicit Coverage(unsigned capacity) : views(capacity), prior(capacity) {}

        // Children must each own exactly the interval left by the parent.
        // At depth N, this interval is a product of N split weights. A
        // change of d in each factor moves the boundary by at most N*d.
        void Visit(unsigned root, unsigned index, unsigned level, float edge)
        {
            const unsigned id = root + index;
            if (const auto& part = views[id]; part.storage)
            {
                Check(part.level == level && part.lower == edge, "Invalid parent/child partition");
                edge = part.upper;
                ++visited;
            }
            if (frames)
                Check(std::abs(prior[id] - edge) <= (6 - level) * Delta * 3.5f + .0001f, "Fade jumped in one tick");
            prior[id] = edge;
            if (!level)
            {
                Check(edge == 1, "Uncovered leaf");
                return;
            }
            for (unsigned k = 1; k <= 4; ++k)
                Visit(root, 4 * index + k, level - 1, edge);
        }

        void Inspect(std::span<const TileView> parts)
        {
            std::ranges::fill(views, TileView{});
            visited = 0;
            for (const auto& part : parts)
            {
                Check(part.index && part.index < views.size() && !views[part.index].storage,
                      "Duplicate or invalid tile");
                Check(part.storage && part.lower >= 0 && part.upper <= 1 && part.lower < part.upper, "Invalid range");
                views[part.index] = part;
            }
            for (unsigned i = 0; i < Roots; ++i)
                Visit(1 + i * Nodes, 0, 5, 0);
            for (unsigned i = 1 + Roots * Nodes; i < views.size(); ++i)
            {
                Check(views[i].storage && views[i].lower == 0 && views[i].upper == 1, "Missing horizon");
                ++visited;
            }
            Check(visited == parts.size(), "Unreachable page");
            ++frames;
        }
    };

    void Run(unsigned budget)
    {
        TileStream stream({.size = LandscapeSize::Reach, .budgetMiB = budget});
        Coverage coverage(stream.Capacity());
        std::array<StreamEye, 2> cameras{{{{0, 19, 16}, 1210}, {{-791, 238, 93}, 1210}}};
        unsigned blends = 0, misses = 0;
        for (unsigned i = 0; i < 600; ++i)
        {
            if (i == 130 || i == 420)
                std::swap(cameras[0], cameras[1]);
            if (i == 265)
                cameras[0].eye = {783, 228, -936};
            if (i == 360)
                cameras[0].eye = {0, 19, 16};
            const unsigned count = (i >= 200 && i < 395) ? 2 : 1;
            stream.Step(
                std::span(cameras).first(count), Delta,
                [](const TilePayload& page) {
                    Check(!page.vertices.empty() && !page.indices.empty(), "Empty payload");
                    return std::make_unique<TileStorage>();
                },
                false);
            if (!stream.Draws().empty() || coverage.frames)
                coverage.Inspect(stream.Draws());
            const auto stats = stream.Stats();
            Check(stats.resident <= std::uint64_t(budget) * 1024 * 1024 && stats.pending <= 12, "Budget exceeded");
            blends += stats.transitions > 0;
            misses += stats.fallback > 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        const auto stats = stream.Stats();
        Check(coverage.frames && blends && misses && stats.logical == 474244, "Skipped a streaming state");
        std::cout << budget << " MiB, " << coverage.frames << " covered frames, " << blends << " blending, " << misses
                  << " fallback, " << stats.evictions << " evictions\n";
    }
} // namespace

int main()
{
    Run(128);
    Run(768);
}
