#pragma once

// Optional bridge for consumers already linked to NGIN::World. Authoritative
// state flows into cosmetic instances only, after each completed simulation tick.
#include <NGIN/Effects/Runtime.hpp>
#include <NGIN/World/World.hpp>

namespace NGIN::Effects
{
    inline void AdvanceWorld(Instance& effect, const World::World& world,
                             std::span<const Event> events = {}, Fields fields = {})
    {
        static_assert(World::World::FixedSeconds == 1.0 / Hz);
        Detail::Require(world.Tick() <= UINT32_MAX, "World tick exceeds effects clock");
        effect.Advance({static_cast<std::uint32_t>(world.Tick()), events, fields});
    }
}
