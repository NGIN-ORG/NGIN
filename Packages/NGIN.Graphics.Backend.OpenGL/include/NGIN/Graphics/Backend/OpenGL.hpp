#pragma once

#include <NGIN/Graphics/Graphics.hpp>

namespace NGIN::Graphics::OpenGL
{
    /// Requires an X display even for offscreen rendering. Keep device operations
    /// and final object releases on the creating thread. Recording is CPU-only.
    [[nodiscard]] auto CreateDevice(const DeviceDesc& desc = {}) -> Result<std::unique_ptr<Device>>;
}
