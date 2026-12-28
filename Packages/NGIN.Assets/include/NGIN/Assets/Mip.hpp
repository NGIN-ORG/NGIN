#pragma once

#include <NGIN/Assets/Pack.hpp>

#include <vector>

namespace NGIN::Assets
{
    enum class TextureRole { BaseColor, Normal, Orm };

    struct Mip
    {
        UInt32 width{}, height{};
        std::vector<Byte> rgba8;

        [[nodiscard]] auto View() const & noexcept -> TextureView { return {0, width, height, rgba8}; }
        auto View() const && -> TextureView = delete;
    };

    /// Reduce each dimension by half, rounding down to at least one.
    /// Input is linear RGBA8. Call once per additional level.
    [[nodiscard]] auto Downsample(TextureView source, TextureRole role) -> Utilities::Expected<Mip, std::string_view>;
}
