#pragma once

#include "Controller.hpp"
#include <NGIN/Graphics/Graphics.hpp>

namespace NGIN::Editor
{
    struct Options
    {
        Graphics::DeviceDesc device{.presentation = true};
        bool d3d12{}, verify{};
        UInt32 frames{};
        std::filesystem::path capture;
    };

    void Run(Controller& app, const Options& options);
}
