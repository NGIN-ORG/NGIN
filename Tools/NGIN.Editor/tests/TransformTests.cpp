#include "../src/Transform.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace Editor;
    using namespace Math;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Near(F64 a, F64 b) -> bool
    {
        return std::abs(a - b) < 1e-10;
    }

    auto Near(const AffineMatrix3D& a, const AffineMatrix3D& b) -> bool
    {
        for (UIntSize i = 0; i < 12; ++i)
            if (!Near(a.Data()[i], b.Data()[i])) return false;
        return true;
    }

    auto Model(F64 x, F64 y, F64 z) -> AffineMatrix3D
    {
        constexpr auto k = std::numbers::pi / 180.0;
        const auto cx = std::cos(k * x), sx = std::sin(k * x);
        const auto cy = std::cos(k * y), sy = std::sin(k * y);
        const auto cz = std::cos(k * z), sz = std::sin(k * z);
        const Matrix3D rx{1,0,0, 0,cx,-sx, 0,sx,cx};
        const Matrix3D ry{cy,0,sy, 0,1,0, -sy,0,cy};
        const Matrix3D rz{cz,-sz,0, sz,cz,0, 0,0,1};
        const Matrix3D scale{-2,0,0, 0,3,0, 0,0,4};
        return {rz * ry * rx * scale, Vector3D{1e12 + 0.125, -13.5, 28}};
    }

    void Components()
    {
        const auto local = Model(25, -40, 135);
        const auto fields = Inspect(local);
        const auto& v = fields.values;
        Check(!fields.matrix && v[0] == local(0, 3) && v[1] == -13.5 && v[2] == 28, "Position");
        Check(Near(v[3], 25) && Near(v[4], -40) && Near(v[5], 135), "Euler angles");
        Check(Near(v[6], -2) && Near(v[7], 3) && Near(v[8], 4), "Signed scales");
        Check(Near(*Replace(local, fields, 3, 60), Model(60, -40, 135)), "X rotation");
        Check(Near(*Replace(local, fields, 4, 33), Model(25, 33, 135)), "Y rotation");
        Check(Near(*Replace(local, fields, 5, -79), Model(25, -40, -79)), "Z rotation");
        Check(*Replace(local, fields, 4, v[4]) == local, "No-op lost matrix precision");
        Check(Replace(local, fields, 0, 1)->Linear() == local.Linear(), "Translation changed basis");
        const auto scaled = *Replace(local, fields, 6, 8);
        for (UIntSize row = 0; row < 3; ++row)
            Check(Near(scaled(row, 0), -4 * local(row, 0)) && scaled(row, 1) == local(row, 1) &&
                  scaled(row, 2) == local(row, 2), "Scale changed another axis");
        Check(Inspect(*Replace(local, fields, 7, 0)).matrix, "Zero scale requires matrix mode");
        Check(!Replace(local, fields, 9, 0) && !Replace(local, fields, 1, std::numeric_limits<F64>::infinity()),
              "Invalid field accepted");
        for (F64 y : {-90., 90.})
        {
            const auto pole = Model(20, y, -30);
            const auto angles = Inspect(pole);
            Check(!angles.matrix && Near(angles.values[4], y) && angles.values[5] == 0, "Euler pole");
            Check(Near(*Replace(pole, angles, 3, angles.values[3] + 8), Model(28, y, -30)), "Pole rotation");
        }
    }

    void MatrixMode()
    {
        auto local = Model(35, 18, -67);
        Check(Inspect(local, true).matrix, "Explicit matrix mode");
        local(1, 0) += 1e-8;
        const auto fields = Inspect(local);
        Check(fields.matrix, "Shear was discarded");
        for (UIntSize index = 0; index < 12; ++index)
        {
            const auto row = index < 3 ? index : (index - 3) / 3;
            const auto col = index < 3 ? 3 : (index - 3) % 3;
            Check(fields.values[index] == local(row, col), "Matrix read order");
            auto expected = local;
            expected(row, col) = 123.5;
            Check(*Replace(local, fields, index, 123.5) == expected, "Matrix edit touched another element");
        }
        Check(!Replace(local, fields, 12, 0), "Out-of-bounds matrix edit");
    }
}

int main()
try
{
    Components();
    MatrixMode();
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
