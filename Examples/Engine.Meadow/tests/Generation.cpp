// CPU fixture for the four-leaf world authoring study. No scene codec,
// rendering device or editor process is needed.
#include <NGIN/Scene/Site.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
    using namespace NGIN::Scene;
    using Cell = std::pair<int, int>;
    using Page = std::map<SiteAddress, SiteCandidate>;
    using Result = std::map<Cell, Page>;

    void Check(bool ok, const char* message)
    {
        if (!ok) throw std::runtime_error(message);
    }

    // Two changed spans with a fixed tangent at either end. The synthetic
    // footprint intentionally stays inside the four central pages.
    auto Generate(Cell page, float bend) -> Page
    {
        constexpr unsigned Seed = 41;
        auto eligible = [bend](SiteAddress, SiteCandidate site) {
            const float t = std::min(1.f, std::abs(site.x) / 14);
            const float road = std::lerp(bend, site.x < 0 ? -8.f : -7.f, t * t * (3 - 2 * t));
            return std::abs(road - site.z) > 3 && site.chance < .82f;
        };
        Page result;
        for (int j = 0; j < 8; ++j)
            for (int i = 0; i < 8; ++i)
            {
                const auto key = SiteAddress::Canopy(62, page.first * 8 + i, page.second * 8 + j);
                const auto site = CanopySite(key, Seed);
                Check(HomeCell(site.x) == key.x && HomeCell(site.z) == key.z, "Site crossed home boundary");
                if (eligible(key, site) && WinsSpacing(key, Seed, site, 3, eligible))
                    Check(result.emplace(key, site).second, "Duplicate owner");
            }
        return result;
    }

    auto Run(unsigned workers, unsigned order, float bend, bool local = false) -> Result
    {
        std::vector<Cell> pages;
        const int radius = local ? 1 : 4;
        for (int j = -radius; j < radius; ++j)
            for (int i = -radius; i < radius; ++i)
                pages.emplace_back(i, j);
        std::shuffle(pages.begin(), pages.end(), std::mt19937(order));
        std::vector<Page> results(pages.size());
        std::atomic_size_t next = 0;
        std::vector<std::jthread> pool;
        for (unsigned i = 0; i < workers; ++i)
            pool.emplace_back([&] {
                for (auto k = next++; k < pages.size(); k = next++)
                    results[k] = Generate(pages[k], bend);
            });
        pool.clear();
        Result out;
        for (size_t i = 0; i < pages.size(); ++i)
            out.emplace(pages[i], std::move(results[i]));
        return out;
    }
}

int main()
try
{
    Check(HomeCell(-.01, 32) == -1 && HomeCell(0, 32) == 0 && HomeCell(32, 32) == 1, "Boundary ownership");
    const auto a = SiteAddress::Canopy(1, -1, -1), b = SiteAddress::Canopy(1, 1, 1);
    auto legacy = [](SiteAddress s) { return unsigned(s.x) * 0x5bc80b93u ^ unsigned(s.z) * 0x79a653d1u ^ 0x75fb677eu; };
    Check(legacy(a) == legacy(b) && a != b, "Expected equal legacy seeds with independent addresses");
    Page keep{{a, CanopySite(a, 42)}, {b, CanopySite(b, 42)}};
    keep.erase(a);
    Check(keep.size() == 1 && keep.at(b) == CanopySite(b, 42), "Suppression affected another site");
    const auto north = Run(1, 0, -9), south = Run(1, 0, 9);
    Check(north != south, "Empty control");
    for (auto workers : {1u, 2u, 8u})
        for (auto order : {17u, 41u, 59u})
        {
            auto result = Run(workers, order, -9);
            Check(result == north, "Generation depends on schedule");
            for (auto& [cell, page] : Run(workers, order, 9, true))
                result[cell] = std::move(page);
            Check(result == south && Run(workers, order, 9) == south, "Local differs from clean");
            for (auto& [cell, page] : Run(workers, order, -9, true))
                result[cell] = std::move(page);
            Check(result == north, "Undo differs from original");
        }
    std::cout << "64 pages, 4 local replacements, 3 shuffled schedules at 1/2/8 workers matched both clean builds and undo\n";
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
