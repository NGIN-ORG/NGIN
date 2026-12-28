#pragma once

#include "Controller.hpp"
#include "Previews.hpp"
#include <NGIN/UI/Components.hpp>

namespace NGIN::Editor
{
    [[nodiscard]] auto Panels(Controller& app, std::string_view api, Previews& previews) -> UI::Views::View;
}
