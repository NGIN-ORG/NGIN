#pragma once

#include <NGIN/Math/AffineMatrix.hpp>
#include <NGIN/Text/String.hpp>
#include <NGIN/Utilities/Expected.hpp>

#include <array>

namespace NGIN::Editor
{
    struct Fields
    {
        // XYZ translation followed by XYZ Euler degrees and scale, or nine row-major basis entries.
        std::array<F64, 12> values{};
        bool matrix{};
    };

    [[nodiscard]] auto Inspect(const Math::AffineMatrix3D& local, bool matrix = false) -> Fields;

    // Keep the original transform and its fields fixed throughout a scrub.
    [[nodiscard]] auto Replace(const Math::AffineMatrix3D& original, const Fields& fields, UIntSize index, F64 value)
        -> Utilities::Expected<Math::AffineMatrix3D, Text::String>;
}
