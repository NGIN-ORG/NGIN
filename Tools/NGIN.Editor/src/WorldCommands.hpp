#pragma once

#include "Commands.hpp"
#include <NGIN/Scene/Landscape.hpp>

namespace NGIN::Editor
{
    namespace LandscapeEdits
    {
        auto Input() -> Parameter;
        auto Inspect(const Controller& app, const Arguments& args) -> std::string;
        auto Explain(const Controller& app, const Arguments& args) -> std::string;
        auto Stage(const Controller& app, const Arguments& args, Scene::Landscape& next) -> std::string;
        void Remove(Scene::Landscape& next, const Arguments& args);
    }
}
