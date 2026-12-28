#pragma once

#include <NGIN/Primitives.hpp>
#include <array>
#include <cstddef>
#include <type_traits>

namespace NGIN::Assets
{
    // Three 16-byte rows. Colour and emission are linear. The layout is
    // shared by the cooked representation and HLSL structured buffers.
    struct MaterialParameters
    {
        std::array<F32, 4> baseColor{1,1,1,1};
        std::array<F32, 3> emission{};
        F32 roughness{.72f};
        F32 metallic{}, normalScale{1}, occlusion{1}, cutoff{};

        [[nodiscard]] constexpr auto Valid() const noexcept -> bool
        {
            const auto unit = [](F32 x) { return x >= 0 && x <= 1; };
            for (auto v : baseColor) if (!unit(v)) return false;
            for (auto v : emission) if (!(v >= 0 && v <= 65504)) return false;
            return unit(roughness) && unit(metallic) && normalScale >= 0 && normalScale <= 8 &&
                   unit(occlusion) && unit(cutoff);
        }
        auto operator==(const MaterialParameters&) const -> bool = default;
    };
    static_assert(sizeof(MaterialParameters) == 48 && offsetof(MaterialParameters, roughness) == 28 &&
                  offsetof(MaterialParameters, metallic) == 32 && std::is_trivially_copyable_v<MaterialParameters>);

    enum class MaterialTemplate : UInt32 { Palette, Standard, Unlit, Foliage };
}
