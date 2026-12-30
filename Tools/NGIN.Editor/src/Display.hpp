#pragma once

#include "Controller.hpp"
#include "CommandHost.hpp"
#include <NGIN/Graphics/Graphics.hpp>

namespace NGIN::Editor
{
    struct Options
    {
        Graphics::DeviceDesc device{.presentation = true};
        bool d3d12{}, postPanel{}, lightsPanel{}, verify{}, verifyDocking{}, verifyPlay{}, verifyEdit{};
        static constexpr UInt32 WarmupCycles = 8, TestCycles = 100;
        UInt32 frames{};
        UInt32 captureFrame{};
        CommandOptions commands;
        std::string paletteQuery;
        std::optional<Math::Vector2D> planDrag;
        std::string assetPage;
        std::filesystem::path capture, layout, previewLibrary, previewScene, shaderPath;
    };

    void Run(Controller& app, const Options& options);
}
