#pragma once

#include "Controller.hpp"
#include "Previews.hpp"
#include <NGIN/UI/Components.hpp>

namespace NGIN::Editor
{
    [[nodiscard]] auto Panels(const Controller& app, std::string_view api, Previews& previews) -> UI::Views::View;
}
