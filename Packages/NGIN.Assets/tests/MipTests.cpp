#include <NGIN/Assets/Mip.hpp>

#include <array>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Assets;

    template<UIntSize N>
    auto Source(UInt32 width, UInt32 height, const std::array<UInt8, N>& bytes) -> TextureView
    {
        return {0, width, height, std::as_bytes(std::span(bytes))};
    }

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }
}

int main()
{
    using enum TextureRole;
    constexpr std::array<UInt8, 8> edge{255,0,0,0, 0,0,255,255};
    const auto color = Downsample(Source(2, 1, edge), BaseColor);
    Check(color && color->width == 1 && color->height == 1 && color->rgba8[0] == Byte{} &&
          color->rgba8[2] == Byte{255} && color->rgba8[3] == Byte{128}, "Transparent fringe contaminated colour");
    Check(!Downsample(color->View(), BaseColor), "A 1x1 image cannot shrink");
    Check(!Downsample(Source(1, 3, edge), Orm), "Out of bounds source accepted");

    constexpr std::array<UInt8, 20> odd{0,0,0,0, 0,0,0,0, 255,0,0,0, 0,0,0,0, 0,255,0,0};
    const auto maps = Downsample(Source(1, 5, odd), Orm);
    Check(maps && maps->width == 1 && maps->height == 2 && maps->rgba8[0] == Byte{51} &&
          maps->rgba8[4] == Byte{51} && maps->rgba8[5] == Byte{102}, "Incorrect odd footprint");
    const auto last = Downsample(maps->View(), Orm);
    Check(last && last->rgba8[0] == Byte{51} && last->rgba8[1] == Byte{51}, "Incorrect mip tail");

    constexpr std::array<UInt8, 8> pair{255,127,128,255, 127,255,127,255};
    const auto normal = Downsample(Source(2, 1, pair), Normal);
    Check(normal && normal->rgba8[0] == Byte{218} && normal->rgba8[1] == Byte{218} &&
          normal->rgba8[2] == Byte{128}, "Tangent normal was not renormalized");
    constexpr std::array<UInt8, 8> opposite{255,127,128,255, 0,128,127,255};
    const auto flat = Downsample(Source(2, 1, opposite), Normal);
    Check(flat && flat->rgba8[0] == Byte{128} && flat->rgba8[1] == Byte{128} &&
          flat->rgba8[2] == Byte{255}, "Degenerate normal fallback failed");
}
