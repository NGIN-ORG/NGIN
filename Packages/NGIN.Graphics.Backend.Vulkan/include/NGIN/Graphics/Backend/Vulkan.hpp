#pragma once

#include <NGIN/Graphics/Graphics.hpp>

namespace NGIN::Graphics::Vulkan
{
    /// Creates a native Vulkan 1.3 device without requiring a window or display.
    [[nodiscard]] auto CreateDevice(const DeviceDesc& desc = {}) -> Result<std::unique_ptr<Device>>;
}
