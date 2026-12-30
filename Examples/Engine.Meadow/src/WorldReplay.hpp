#pragma once

#include "WorldIdentity.hpp"
#include <iostream>
#include <stdexcept>

namespace Meadow
{
    // This path is also linked by Meadow.Replay. No device, editor, live
    // terrain evaluator, plant generator or external texture kit is needed.
    inline void ReplayWorld(const NGIN::Scene::Landscape& landscape, const std::filesystem::path& path)
    {
        const auto world = BakedWorld::Open(path);
        const auto revision = world.Revision();
        if (revision.world != landscape.world.id ||
            revision.inputs != Archive::Fingerprint(landscape, revision.assets, 0, 0, false))
            throw std::runtime_error("Replay inputs differ from the cooked landscape");
        if (!landscape.camera.Size())
            throw std::runtime_error("Record at least one camera key before replaying the world");
        world.Validate();

        const auto last = landscape.camera[landscape.camera.Size() - 1].tick;
        float clearance = std::numeric_limits<float>::max();
        Archive::Digest digest = revision.inputs;
        Archive::Bytes sample;
        for (NGIN::UInt64 tick = 0; tick <= last; ++tick)
        {
            const auto pose = landscape.CameraAt(double(tick));
            const float floor = world.Height(pose.x, pose.z);
            clearance = std::min(clearance, pose.y - floor);
            sample.clear();
            Archive::Append(sample, digest, tick, pose.x, pose.y, pose.z, pose.yaw, pose.pitch, pose.fov, floor);
            digest = Archive::Hash(sample);
        }
        std::cout << "World " << revision.world << " | " << last + 1 << " samples at 60 Hz | minimum ground clearance "
                  << clearance << " m | route " << std::hex << digest << std::dec << '\n';
    }
}
