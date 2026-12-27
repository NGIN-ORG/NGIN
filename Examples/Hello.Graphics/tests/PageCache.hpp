#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace Paging
{
    constexpr unsigned Page = 128, Side = 2048, Grid = Side / Page, Pages = Grid * Grid;
    constexpr unsigned Slots = 16, Screen = 256, Missing = ~0u;
    using Table = std::array<std::uint32_t, Pages + 3>; // slot lookup, view origin XY, sample stride

    struct View
    {
        int tick;
        double x, z;
        unsigned step = 1, wind = 0;
    };

    // The ten Briar camera key positions on the ground, plus a warm repeat, a
    // wind-only change, an oversubscribed flight, a camera cut and a return.
    constexpr View Route[] = {
        {0, 2.26, 10.1}, {0, 2.26, 10.1}, {67, 3.18, 6.7}, {144, 2.51, 2.77},
        {216, .28, -1.02}, {277, -1.34, -4.01}, {277, -1.34, -4.01, 1, 1},
        {345, -2.29, -7.34, 1, 1}, {414, -1.81, -10.7, 1, 1}, {495, -.77, -14.1, 1, 1},
        {576, -.46, -16.4, 1, 1}, {630, -.22, -16.9, 1, 1},
        {690, 20., -12., 3, 1}, {750, -44., 31., 1, 1}, {810, 2.26, 10.1}
    };

    struct Frame
    {
        Table table;
        std::array<unsigned, Slots> ids;
        std::vector<unsigned> uploads, dirty;
        unsigned requests{}, evictions{};
    };

    class Cache
    {
    public:
        auto Update(View view) -> Frame
        {
            const auto origin = [&](double meters) {
                const int start = int(std::floor((meters + 64.) * 16)) - int(Screen * view.step / 2);
                if (start < 0 || start + (Screen - 1) * view.step + 1 >= Side)
                    throw std::runtime_error("Sampling outside the virtual extent");
                return unsigned(start);
            };
            const unsigned x = origin(view.x), y = origin(view.z);
            Frame frame{};
            frame.ids.fill(Missing);
            frame.table.fill(Missing);
            frame.table[Pages] = x;
            frame.table[Pages + 1] = y;
            frame.table[Pages + 2] = view.step;

            // Include the second bilinear tap, then prefer pages nearest the
            // receiver center when the physical cache cannot hold every page.
            const unsigned last = (Screen - 1) * view.step + 1;
            std::vector<unsigned> wanted;
            for (unsigned j = y / Page; j <= (y + last) / Page; ++j)
                for (unsigned i = x / Page; i <= (x + last) / Page; ++i)
                    wanted.push_back(j * Grid + i);
            frame.requests = unsigned(wanted.size());
            const auto distance = [&](unsigned id) {
                const int dx = int((id % Grid * 2 + 1) * Page) - int(2 * x + last);
                const int dy = int((id / Grid * 2 + 1) * Page) - int(2 * y + last);
                return dx * dx + dy * dy;
            };
            std::stable_sort(wanted.begin(), wanted.end(), [&](auto a, auto b) { return distance(a) < distance(b); });
            if (wanted.size() > Slots) wanted.resize(Slots);

            // Pin all hits before replacing any miss. An off-screen cached
            // shadow is not mapped again until its wind revision is current.
            ++m_clock;
            for (auto id : wanted)
                for (auto& entry : m_slots)
                    if (entry.id == id) entry.last = m_clock;
            for (auto id : wanted)
            {
                auto slot = std::ranges::find(m_slots, id, &Entry::id);
                const bool missing = slot == m_slots.end();
                if (missing)
                {
                    slot = std::ranges::min_element(m_slots, {}, &Entry::last);
                    if (slot->last == m_clock) throw std::runtime_error("Evicted a pinned page");
                    if (slot->id != Missing) ++frame.evictions;
                }
                const auto index = unsigned(slot - m_slots.begin());
                if (missing) frame.uploads.push_back(index);
                if (missing || slot->wind != view.wind) frame.dirty.push_back(index);
                *slot = {id, m_clock, view.wind};
                frame.table[id] = index;
                frame.ids[index] = id;
            }
            return frame;
        }

    private:
        struct Entry { unsigned id = Missing, last = 0, wind = Missing; };
        std::array<Entry, Slots> m_slots{};
        unsigned m_clock = 0;
    };
}
