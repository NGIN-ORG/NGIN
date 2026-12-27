#pragma once

#include "Controller.hpp"
#include <NGIN/UI/Components.hpp>

namespace NGIN::Editor
{
    [[nodiscard]] auto Panels(const Controller& app, std::string_view api) -> UI::Views::View;
}
