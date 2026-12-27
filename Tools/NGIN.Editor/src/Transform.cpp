#include "Transform.hpp"

#include <NGIN/Math/Decomposition.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace NGIN::Editor
{
    namespace
    {
        constexpr F64 RadiansPerDegree = std::numbers::pi / 180.0;
        constexpr F64 Tolerance = 1e-12;

        auto Finite(const Math::AffineMatrix3D& local) -> bool
        {
            return std::all_of(local.Data(), local.Data() + 12, [](F64 value) { return std::isfinite(value); });
        }

        auto Rotation(F64 x, F64 y, F64 z) -> Math::QuaternionD
        {
            const auto rx = Math::QuaternionFromAxisAngle(Math::Vector3D{1, 0, 0}, x * RadiansPerDegree);
            const auto ry = Math::QuaternionFromAxisAngle(Math::Vector3D{0, 1, 0}, y * RadiansPerDegree);
            const auto rz = Math::QuaternionFromAxisAngle(Math::Vector3D{0, 0, 1}, z * RadiansPerDegree);
            return Math::Normalize(rz * ry * rx);
        }
    }

    auto Inspect(const Math::AffineMatrix3D& local, bool matrix) -> Fields
    {
        Fields result;
        auto& values = result.values;
        for (UIntSize i = 0; i < 3; ++i) values[i] = local(i, 3);

        if (!matrix && Finite(local))
        {
            if (const auto trs = Math::TryDecompose(local, Tolerance))
            {
                // Foundation assigns reflection to X. Use its signed scales to
                // recover the original rotation columns without a quaternion round trip.
                const auto& scale = trs->Scale();
                const auto r = [&](UIntSize i, UIntSize j) { return local(i, j) / scale[j]; };
                const auto cosY = std::hypot(r(0, 0), r(1, 0));
                const auto y = std::atan2(-r(2, 0), cosY);
                // At either Euler pole, choose Z = 0 and keep the coupled angle on X.
                const auto x = cosY > Tolerance ? std::atan2(r(2, 1), r(2, 2)) : std::atan2(-r(1, 2), r(1, 1));
                const auto z = cosY > Tolerance ? std::atan2(r(1, 0), r(0, 0)) : 0.0;
                const auto degrees = [](F64 angle) { return angle == 0 ? 0.0 : angle / RadiansPerDegree; };
                values[3] = degrees(x);
                values[4] = degrees(y);
                values[5] = degrees(z);
                for (UIntSize i = 0; i < 3; ++i) values[6 + i] = scale[i];
                return result;
            }
        }
        result.matrix = true;
        for (UIntSize i = 0; i < 9; ++i) values[3 + i] = local(i / 3, i % 3);
        return result;
    }

    auto Replace(const Math::AffineMatrix3D& original, const Fields& fields, UIntSize index, F64 value)
        -> Utilities::Expected<Math::AffineMatrix3D, Text::String>
    {
        using Error = Utilities::Unexpected<Text::String>;
        if (index >= (fields.matrix ? 12u : 9u)) return Error("Unknown transform field");
        if (!std::isfinite(value) || !Finite(original)) return Error("Transform values must be finite");
        auto result = original;
        if (index < 3)
            result(index, 3) = value;
        else if (fields.matrix)
            result((index - 3) / 3, (index - 3) % 3) = value;
        else if (value != fields.values[index])
        {
            if (index >= 6)
            {
                const auto axis = index - 6;
                const auto scale = fields.values[index];
                if (!std::isfinite(scale) || scale == 0) return Error("Use matrix mode for a singular transform");
                for (UIntSize row = 0; row < 3; ++row)
                    result(row, axis) = original(row, axis) / scale * value;
            }
            else
            {
                auto v = fields.values;
                v[index] = value;
                const auto rotation = Rotation(v[3], v[4], v[5]);
                result = Math::ToAffineMatrix3(Math::Transform3D{
                    original.Translation(), rotation, Math::Vector3D{v[6], v[7], v[8]}});
            }
        }
        if (!Finite(result)) return Error("Transform exceeds the numeric range");
        return result;
    }
}
