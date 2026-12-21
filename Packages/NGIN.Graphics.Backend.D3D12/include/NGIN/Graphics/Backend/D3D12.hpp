#pragma once

#include <NGIN/Graphics/Graphics.hpp>

namespace NGIN::Graphics::D3D12
{
    /// Creates a native D3D12 device. Software adapters require explicit opt-in.
    [[nodiscard]] auto CreateDevice(const DeviceDesc& desc = {}) -> Result<std::unique_ptr<Device>>;
}
