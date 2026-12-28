#include <NGIN/Assets/Mip.hpp>

#include <algorithm>
#include <cmath>

namespace NGIN::Assets
{
    namespace
    {
        // Boundaries are in units of 1/outputSize source texels. Adjacent
        // footprints split rather than discard the middle pixel of odd sizes.
        struct Footprint
        {
            UInt64 begin, end, unit;

            Footprint(UInt32 pos, UInt32 inputSize, UInt32 outputSize)
                : begin(UInt64(pos) * inputSize), end(begin + inputSize), unit(outputSize) {}

            auto First() const -> UInt64 { return begin / unit; }
            auto Last() const -> UInt64 { return (end - 1) / unit; }
            auto Weight(UInt64 texel) const -> UInt64
            {
                return std::min(end, (texel + 1) * unit) - std::max(begin, texel * unit);
            }
        };

        auto Encode(double x) -> Byte
        {
            return Byte(std::lround(std::clamp(x, 0., 255.)));
        }
    }

    auto Downsample(TextureView source, TextureRole role) -> Utilities::Expected<Mip, std::string_view>
    {
        using Error = Utilities::Unexpected<std::string_view>;
        if (!source.width || !source.height || source.rgba8.size() % 4 ||
            UInt64(source.width) * source.height != source.rgba8.size() / 4)
            return Error("Invalid mip source dimensions");
        if (source.width == 1 && source.height == 1) return Error("Already at the last mip");
        if (role != TextureRole::BaseColor && role != TextureRole::Normal && role != TextureRole::Orm)
            return Error("Invalid texture role");

        Mip out{std::max(1u, source.width / 2), std::max(1u, source.height / 2)};
        out.rgba8.resize(UIntSize(out.width) * out.height * 4);
        const auto area = double(source.width) * source.height;
        for (UInt32 y = 0; y < out.height; ++y)
        {
            const Footprint rows(y, source.height, out.height);
            for (UInt32 x = 0; x < out.width; ++x)
            {
                const Footprint cols(x, source.width, out.width);
                double rgb[3]{}, alpha{};
                for (auto row = rows.First(); row <= rows.Last(); ++row)
                    for (auto col = cols.First(); col <= cols.Last(); ++col)
                    {
                        const auto* pixel = source.rgba8.data() + (row * source.width + col) * 4;
                        auto weight = double(rows.Weight(row) * cols.Weight(col));
                        alpha += weight * std::to_integer<unsigned>(pixel[3]);
                        if (role == TextureRole::BaseColor) weight *= std::to_integer<unsigned>(pixel[3]);
                        for (unsigned i = 0; i < 3; ++i) rgb[i] += weight * std::to_integer<unsigned>(pixel[i]);
                    }

                auto* pixel = out.rgba8.data() + (UIntSize(y) * out.width + x) * 4;
                pixel[3] = Encode(alpha / area);
                if (role == TextureRole::Normal)
                {
                    for (auto& v : rgb) v = v / area - 127.5;
                    const auto length = std::sqrt(rgb[0]*rgb[0] + rgb[1]*rgb[1] + rgb[2]*rgb[2]);
                    // Opposing normals can cancel. Use flat +Z in that case.
                    for (unsigned i = 0; i < 3; ++i)
                        pixel[i] = Encode(127.5 * (1 + (length > .001 ? rgb[i] / length : double(i == 2))));
                }
                else
                {
                    const auto divisor = role == TextureRole::BaseColor ? std::max(1., alpha) : area;
                    for (unsigned i = 0; i < 3; ++i) pixel[i] = Encode(rgb[i] / divisor);
                }
            }
        }
        return out;
    }
}
