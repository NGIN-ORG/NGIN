#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Text/String.hpp>
#include <NGIN/Utilities/Expected.hpp>

#include <span>

namespace NGIN::Reflection
{
    class Type;
}

namespace NGIN::Editor
{
    // Own strings so panels can discard registry handles after building the layout.
    struct PropertyInfo
    {
        Text::String key, label, group, unit, type;
        F64 step{};
        bool readOnly{}, property{};
    };

    [[nodiscard]] auto DescribeProperties(const Reflection::Type& type)
        -> Utilities::Expected<Containers::Vector<PropertyInfo>, Text::String>;
    [[nodiscard]] auto ObjectProperties() -> std::span<const PropertyInfo>;
    [[nodiscard]] auto TransformProperties(bool matrix) -> std::span<const PropertyInfo>;
}
