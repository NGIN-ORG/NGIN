#pragma once

#include <NGIN/Scene/Light.hpp>
#include <string>

namespace NGIN::Serialization::JSON { class ObjectView; }

namespace NGIN::Scene
{
    // Scene loading and editor patches share one field parser. Full records
    // require an id. A failed patch leaves the destination unchanged.
    [[nodiscard]] auto ReadLight(const Serialization::JSON::ObjectView& fields, Light& light) -> bool;
    [[nodiscard]] auto SerializeLight(const Light& light) -> std::string;
}
