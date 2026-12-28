// Offline Windows cook, run before the BC7 surface encoder.
// clang-cl /std:c++latest /O2 /EHsc SprayCook.cpp /link windowscodecs.lib ole32.lib
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using Microsoft::WRL::ComPtr;
    constexpr int Scan = 4096;
    constexpr int Cell = 1024;
    constexpr int Atlas = 2 * Cell;
    constexpr int Samples = 2;
    constexpr int Side = Cell * Samples;

    struct Pixel
    {
        std::uint8_t b, g, r, a;
    };
    static_assert(sizeof(Pixel) == 4);
    using Image = std::vector<Pixel>;

    void Check(HRESULT hr)
    {
        if (FAILED(hr))
            throw std::runtime_error("Windows Imaging Component failed with HRESULT " + std::to_string(hr));
    }

    auto Read(IWICImagingFactory& factory, const wchar_t* path) -> Image
    {
        ComPtr<IWICBitmapDecoder> decoder;
        Check(factory.CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder));
        ComPtr<IWICBitmapFrameDecode> frame;
        Check(decoder->GetFrame(0, &frame));
        unsigned width{}, height{};
        Check(frame->GetSize(&width, &height));
        if (width != Scan || height != Scan)
            throw std::runtime_error("Expected a 4096x4096 LeafSet016 scan");
        ComPtr<IWICFormatConverter> convert;
        Check(factory.CreateFormatConverter(&convert));
        Check(convert->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                  WICBitmapPaletteTypeCustom));
        Image pixels(Scan * Scan);
        Check(convert->CopyPixels(nullptr, Scan * 4, Scan * Scan * 4, reinterpret_cast<BYTE*>(pixels.data())));
        return pixels;
    }

    void Write(IWICImagingFactory& factory, const wchar_t* path, Image& image)
    {
        ComPtr<IWICStream> output;
        Check(factory.CreateStream(&output));
        Check(output->InitializeFromFilename(path, GENERIC_WRITE));
        ComPtr<IWICBitmapEncoder> encoder;
        Check(factory.CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
        Check(encoder->Initialize(output.Get(), WICBitmapEncoderNoCache));
        ComPtr<IWICBitmapFrameEncode> frame;
        Check(encoder->CreateNewFrame(&frame, nullptr));
        Check(frame->Initialize(nullptr));
        Check(frame->SetSize(Atlas, Atlas));
        auto format = GUID_WICPixelFormat32bppBGRA;
        Check(frame->SetPixelFormat(&format));
        if (format != GUID_WICPixelFormat32bppBGRA)
            throw std::runtime_error("PNG encoder requires straight alpha");
        Check(frame->WritePixels(Atlas, Atlas * 4, Atlas * Atlas * 4, reinterpret_cast<BYTE*>(image.data())));
        Check(frame->Commit());
        Check(encoder->Commit());
    }

    struct Point
    {
        float x, y;
        auto operator+(Point b) const -> Point { return {x + b.x, y + b.y}; }
        auto operator-(Point b) const -> Point { return {x - b.x, y - b.y}; }
        auto operator*(float s) const -> Point { return {x * s, y * s}; }
        auto Perpendicular() const -> Point { return {-y, x}; }
        auto Dot(Point b) const -> float { return x * b.x + y * b.y; }
    };

    auto Byte(float value) -> std::uint8_t
    {
        return std::uint8_t(std::clamp(value + .5f, 0.f, 255.f));
    }

    struct Leaves
    {
        Image scan;
        std::array<Point, 6> stem{};

        Leaves(IWICImagingFactory& factory, const wchar_t* color, const wchar_t* opacity) : scan(Read(factory, color))
        {
            const auto mask = Read(factory, opacity);
            for (unsigned i = 0; i < scan.size(); ++i)
                scan[i].a = mask[i].r;
            // Actual petioles lie off the centre of their 3 by 2 cells.
            // Register each on its lowest opaque scanline.
            for (int i = 0; i < 6; ++i)
            {
                for (int y = (i / 3 + 1) * Scan / 2 - 1; y > i / 3 * Scan / 2; --y)
                {
                    int sum = 0, count = 0;
                    for (int x = i % 3 * Scan / 3; x < (i % 3 + 1) * Scan / 3; ++x)
                        if (scan[y * Scan + x].a >= 128)
                        {
                            sum += x;
                            ++count;
                        }
                    if (count >= 4)
                    {
                        stem[i] = {float(sum) / count, float(y)};
                        break;
                    }
                }
                if (stem[i].y < (i / 3 + .7f) * Scan / 2)
                    throw std::runtime_error("Missing or misaligned oak leaf");
            }
        }
    };

    struct Spray
    {
        const Leaves& leaves;
        unsigned seed;
        Image pixels = Image(Side * Side);

        auto Roll(float lo, float hi) -> float
        {
            seed = seed * 1664525u + 1013904223u;
            return lo + (hi - lo) * float(seed >> 8) * (1.f / 16777216.f);
        }

        // Points use output texels. Paint at higher resolution, resolve
        // coverage once, then leave premultiplication and mips to SurfaceCook.
        template <class Paint> void Patch(Point a, Point b, float radius, Paint paint)
        {
            const int x0 = std::max(0, int((std::min(a.x, b.x) - radius) * Samples));
            const int y0 = std::max(0, int((std::min(a.y, b.y) - radius) * Samples));
            const int x1 = std::min(Side, int((std::max(a.x, b.x) + radius) * Samples) + 1);
            const int y1 = std::min(Side, int((std::max(a.y, b.y) + radius) * Samples) + 1);
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                    paint(Point{(x + .5f) / Samples, (y + .5f) / Samples}, pixels[y * Side + x]);
        }

        void Wood(Point a, Point b, float radius, float tip)
        {
            const Point axis = b - a;
            const float length2 = axis.Dot(axis);
            if (length2 < .001f)
                return;
            Patch(a, b, radius, [&](Point p, Pixel& pixel) {
                const float t = std::clamp((p - a).Dot(axis) / length2, 0.f, 1.f);
                const auto offset = p - (a + axis * t);
                const float r = std::lerp(radius, tip, t);
                if (offset.Dot(offset) > r * r)
                    return;
                const float ridge = offset.Dot(axis.Perpendicular()) / (r * std::sqrt(length2));
                const float grain =
                    .92f + .18f * ridge - .23f * ridge * ridge + .09f * std::sin(ridge * 16.f + t * 2.f);
                pixel = {Byte(52 * grain), Byte(78 * grain), Byte(98 * grain), 255};
            });
        }

        void Leaf(Point start, float angle, float length)
        {
            const int slot = int(Roll(0, 6));
            const Point along{std::cos(angle), std::sin(angle)}, across = along.Perpendicular();
            const auto end = start + along * length;
            const float roll = Roll(-1.26f, 1.26f), side = std::cos(roll), curve = Roll(-.13f, .13f);
            const float light = Roll(.76f, 1.09f), warm = Roll(.89f, 1.12f);
            const float scale = (Scan * .5f) / length;
            Wood(start, start + along * (length * .12f), .95f, .53f);
            // Project a curled blade onto the bough. Foreshortening and
            // the two sides of the raised vein vary with its local roll.
            Patch(start, end, length * .59f, [&](Point p, Pixel& pixel) {
                const auto offset = p - start;
                const float h = offset.Dot(along) / length;
                if (h < 0 || h > 1)
                    return;
                const float x = offset.Dot(across) - length * curve * h * h;
                const float width = side + (x > 0 ? .15f : -.15f) * roll;
                const int u = int(leaves.stem[slot].x + x * scale / width);
                const int v = int(leaves.stem[slot].y - h * Scan * .5f);
                if (u < slot % 3 * Scan / 3 || u >= (slot % 3 + 1) * Scan / 3 || v < slot / 3 * Scan / 2)
                    return;
                const auto leaf = leaves.scan[v * Scan + u];
                if (leaf.a < 128)
                    return;
                const float value = light * (.88f + .22f * h) * (x > 0 ? 1.f + .14f * roll : 1.f - .14f * roll);
                pixel = {Byte(leaf.b * .88f * value), Byte(leaf.g * .72f * value), Byte(leaf.r * .64f * value * warm),
                         255};
            });
        }

        void Twig(Point origin, Point tip, int count)
        {
            // Tertiary shoots carry alternating leaves and a terminal bud.
            const Point axis = tip - origin;
            const float turn = std::atan2(axis.y, axis.x);
            Wood(origin, tip, 1.79f, .54f);
            for (int j = 0; j < count; ++j)
            {
                const bool bud = j == count - 1;
                const float s = bud ? 1.f : (j + Roll(.32f, .92f)) / count;
                const float angle = turn + (bud ? Roll(-.31f, .31f) : (j % 2 ? 1.f : -1.f) * Roll(.51f, 1.36f));
                const auto start = origin + axis * s;
                const float margin = std::min({start.x, start.y, Cell - start.x, Cell - start.y}) - 18.f;
                Leaf(start, angle, std::min(Roll(71, 108), margin));
            }
        }

        void Grow(int slot)
        {
            const float drift = Roll(-121, 121), bend = Roll(-71, 71);
            const int count = 9 + slot % 2;
            const auto leader = [&](float t) {
                return Point{512 + drift * t + bend * std::sin(t * 5.f), 1013 - 860 * t};
            };
            for (int i = 0; i < 20; ++i)
                Wood(leader(i * .05f), leader((i + 1) * .05f), 9.f - .37f * i, 9.f - .37f * (i + 1));
            for (int i = 0; i < count; ++i)
            {
                const float t = .125f + (i + Roll(-.19f, .19f)) * .75f / (count - 1);
                const float sign = (i + slot) % 2 ? 1.f : -1.f;
                const Point base = leader(t);
                const auto width = Roll(241, 366) * std::sqrt(1.f - t * t);
                const float lift = Roll(125, 302) * (1 - .58f * t);
                const Point end{std::clamp(base.x + sign * width, 127.f, 897.f), std::max(132.f, base.y - lift)};
                const float arch = Roll(-32, 68);
                const auto limb = [&](float u) { return base + (end - base) * u + Point{0, 4 * u * (1 - u) * arch}; };
                for (int j = 0; j < 8; ++j)
                    Wood(limb(j * .125f), limb((j + 1) * .125f), 4.7f - .42f * j, 4.7f - .42f * (j + 1));
                const float turn = std::atan2(end.y - base.y, end.x - base.x);
                for (int j = 0; j < 4; ++j)
                {
                    const float u = (j + Roll(.39f, .89f)) * .25f;
                    const auto origin = limb(u);
                    const float angle = turn + (j % 2 ? 1.f : -1.f) * Roll(.48f, 1.16f);
                    Point tip = origin + Point{std::cos(angle), std::sin(angle)} * Roll(72, 144);
                    tip.x = std::clamp(tip.x, 100.f, 924.f);
                    tip.y = std::clamp(tip.y, 107.f, 922.f);
                    Twig(origin, tip, 4 + (i + j) % 2);
                }
                Twig(limb(.78f), end, 4);
            }
            Twig(leader(.83f), leader(1), 5);
        }

        void Resolve(Image& atlas, int slot) const
        {
            int count = 0;
            for (int y = 0; y < Cell; ++y)
                for (int x = 0; x < Cell; ++x)
                {
                    unsigned b = 0, g = 0, r = 0, n = 0;
                    for (int v = 0; v < Samples; ++v)
                        for (int u = 0; u < Samples; ++u)
                        {
                            const auto p = pixels[(y * Samples + v) * Side + x * Samples + u];
                            b += p.b;
                            g += p.g;
                            r += p.r;
                            n += p.a != 0;
                        }
                    if (!n)
                        continue;
                    if (x < 5 || y < 5 || x >= Cell - 5 || y >= Cell - 2)
                        throw std::runtime_error("Spray breached its atlas gutter");
                    auto& p = atlas[(slot / 2 * Cell + y) * Atlas + slot % 2 * Cell + x];
                    p = {Byte(float(b) / n), Byte(float(g) / n), Byte(float(r) / n),
                         Byte(255.f * n / (Samples * Samples))};
                    count += p.a >= 110;
                }
            const float coverage = float(count) / (Cell * Cell);
            std::cout << "Spray " << slot << " coverage " << coverage << '\n';
            if (coverage < .15f || coverage > .35f)
                throw std::runtime_error("Unexpected spray coverage");
        }
    };

    void Cook(wchar_t** argv)
    {
        ComPtr<IWICImagingFactory> factory;
        Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        const Leaves leaves(*factory.Get(), argv[2], argv[3]);
        Image atlas(Atlas * Atlas);
        for (int i = 0; i < 4; ++i)
        {
            Spray spray{leaves, 0x195ac64bu + unsigned(i) * 0xd12a349fu};
            spray.Grow(i);
            spray.Resolve(atlas, i);
        }
        Write(*factory.Get(), argv[1], atlas);
    }
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try
    {
        if (argc != 4)
            throw std::runtime_error(
                "Expected SprayCook out.png LeafSet016_4K-JPG_Color.jpg LeafSet016_4K-JPG_Opacity.jpg");
        Check(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        struct Apartment
        {
            ~Apartment() { CoUninitialize(); }
        } apartment;
        Cook(argv);
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "SprayCook: " << e.what() << '\n';
        return 1;
    }
}
