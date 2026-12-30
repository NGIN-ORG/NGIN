#include "Software.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace NGIN::Renderer::Interior
{
    namespace
    {
        using Point = std::array<float, 3>;
        using Soup = std::span<const Point>;
        using Buffer = std::vector<SoftwareWord>;
        static_assert(sizeof(SoftwareWord) == 16);
        constexpr unsigned MaxWords = (128u << 20) / sizeof(SoftwareWord);
        constexpr unsigned Bins = 8;
        constexpr float Inf = std::numeric_limits<float>::infinity();

        auto Pack(Point p, unsigned tag = 0) -> SoftwareWord
        {
            return {std::bit_cast<unsigned>(p[0]), std::bit_cast<unsigned>(p[1]), std::bit_cast<unsigned>(p[2]), tag};
        }

        auto Edge(Point a, Point b) -> Point
        {
            return {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        }

        struct Bounds
        {
            Point lo{Inf, Inf, Inf}, hi{-Inf, -Inf, -Inf};

            void Include(const Bounds& b)
            {
                for (unsigned j = 0; j < 3; ++j)
                {
                    lo[j] = std::min(lo[j], b.lo[j]);
                    hi[j] = std::max(hi[j], b.hi[j]);
                }
            }

            auto Area() const -> float
            {
                const auto d = Edge(lo, hi);
                return d[0] * d[1] + d[1] * d[2] + d[2] * d[0];
            }
        };

        struct Primitive
        {
            Bounds bounds;
            Point center;
            unsigned index;
        };

        // A binned surface-area split keeps the long walls from making
        // every small piece of equipment a candidate for every room ray.
        auto Split(std::span<Primitive> items, const Bounds& centers) -> unsigned
        {
            struct Bin
            {
                Bounds bounds;
                unsigned count{};
            };
            const auto count = unsigned(items.size());
            float best = Inf;
            unsigned axis = 0, cut = 0;
            Point scale{};
            const auto bin = [&](const Primitive& t, unsigned j) {
                return std::min(Bins - 1, unsigned((t.center[j] - centers.lo[j]) * scale[j]));
            };
            for (unsigned j = 0; j < 3; ++j)
            {
                const float extent = centers.hi[j] - centers.lo[j];
                if (extent < 1e-8f)
                    continue;
                scale[j] = Bins / extent;
                std::array<Bin, Bins> bins{};
                for (const auto& t : items)
                {
                    auto& b = bins[bin(t, j)];
                    b.bounds.Include(t.bounds);
                    ++b.count;
                }
                // The bins at both ends are occupied by construction.
                Bounds left, right;
                std::array<float, Bins> suffix;
                for (unsigned i = Bins - 1; i > 0; --i)
                {
                    right.Include(bins[i].bounds);
                    suffix[i] = right.Area();
                }
                unsigned n = 0;
                for (unsigned i = 0; i + 1 < Bins; ++i)
                {
                    left.Include(bins[i].bounds);
                    n += bins[i].count;
                    if (n < 2 || count - n < 2)
                        continue;
                    const float cost = n * left.Area() + (count - n) * suffix[i + 1];
                    if (cost < best)
                    {
                        best = cost;
                        axis = j;
                        cut = i + 1;
                    }
                }
            }
            if (!cut)
                return count / 2;
            const auto middle = std::partition(items.begin(), items.end(),
                                               [&](const Primitive& t) { return bin(t, axis) < cut; });
            return unsigned(middle - items.begin());
        }

        struct Builder
        {
            Buffer& words;
            Soup points;
            unsigned first;

            void Emit(std::span<Primitive> items, unsigned depth)
            {
                Bounds bounds, centers;
                for (const auto& t : items)
                {
                    bounds.Include(t.bounds);
                    centers.Include({t.center, t.center});
                }
                const unsigned leaf = items.size() <= 5 ? unsigned(items.size()) : 0;
                const auto start = unsigned(words.size());
                if (start + 2 + leaf * 3 > MaxWords)
                    throw std::length_error("Workshop compute BVH exceeds 128 MiB");
                words.push_back(Pack(bounds.lo, leaf));
                words.push_back(Pack(bounds.hi));
                if (leaf)
                {
                    for (const auto& t : items)
                    {
                        const auto* p = points.data() + t.index * 3;
                        words.push_back(Pack(p[0], first + t.index));
                        words.push_back(Pack(Edge(p[0], p[1])));
                        words.push_back(Pack(Edge(p[0], p[2])));
                    }
                }
                else
                {
                    // Bound recursion even if every SAH cut is lopsided.
                    const auto mid = depth < 32 ? Split(items, centers) : unsigned(items.size() / 2);
                    Emit(items.first(mid), depth + 1);
                    Emit(items.subspan(mid), depth + 1);
                }
                // Each node skips its whole subtree on a miss. This also
                // takes a visited leaf to its next sibling without a stack.
                words[start + 1][3] = unsigned(words.size());
            }

            auto Build() -> unsigned
            {
                std::vector<Primitive> items(points.size() / 3);
                for (unsigned i = 0; i < items.size(); ++i)
                {
                    const auto* p = points.data() + 3 * i;
                    auto& t = items[i];
                    t.index = i;
                    for (unsigned j = 0; j < 3; ++j)
                    {
                        const float a = p[0][j], b = p[1][j], c = p[2][j];
                        if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c))
                            throw std::invalid_argument("Non-finite workshop triangle");
                        t.bounds.lo[j] = std::min(a, std::min(b, c));
                        t.bounds.hi[j] = std::max(a, std::max(b, c));
                        t.center[j] = std::midpoint(t.bounds.lo[j], t.bounds.hi[j]);
                    }
                }
                if (!items.empty())
                    Emit(items, 0);
                return unsigned(words.size());
            }
        };
    } // namespace

    auto BuildSoftware(Soup room, Soup cart) -> std::vector<SoftwareWord>
    {
        if (room.size() % 3 || cart.size() % 3)
            throw std::invalid_argument("Incomplete workshop triangle");
        if (room.size() > MaxWords || cart.size() > MaxWords - room.size())
            throw std::length_error("Workshop compute triangles exceed 128 MiB");
        Buffer words;
        // At least two primitives per split child, at most two singleton roots.
        words.reserve(std::min(MaxWords, 5u + unsigned((room.size() + cart.size()) / 3) * 5u));
        words.emplace_back();
        const unsigned roomEnd = Builder{words, room, 0}.Build();
        const unsigned cartEnd = Builder{words, cart, unsigned(room.size() / 3)}.Build();
        words.front() = {roomEnd, cartEnd, 0, 0};
        return words;
    }
} // namespace NGIN::Renderer::Interior
