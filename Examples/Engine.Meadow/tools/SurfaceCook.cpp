// Windows offline texture cooker. Build in an x64 developer shell with
// clang-cl /std:c++latest /O2 /EHsc SurfaceCook.cpp /link windowscodecs.lib ole32.lib
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
    using Microsoft::WRL::ComPtr;
    using Pixel = std::array<unsigned char, 4>;
    using Vector = std::array<float, 4>;
    using Surface = std::vector<Vector>;
    using Block = std::array<std::uint64_t, 2>;
    using Patch = std::array<Pixel, 16>;
    constexpr int Cutoff = 110; // First UNORM8 value at or above 0.43.

    void Check(HRESULT result)
    {
        if (FAILED(result))
            throw std::runtime_error("Image decode failed, HRESULT " + std::to_string(result));
    }

    struct Image
    {
        unsigned width{}, height{};
        std::vector<Pixel> pixels;
    };

    auto Read(IWICImagingFactory& factory, const wchar_t* path) -> Image
    {
        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(factory.CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                     &decoder)))
        {
            std::wcerr << L"Cannot open " << path << L'\n';
            throw std::runtime_error("Expected a readable image");
        }
        ComPtr<IWICBitmapFrameDecode> frame;
        Check(decoder->GetFrame(0, &frame));
        ComPtr<IWICFormatConverter> converter;
        Check(factory.CreateFormatConverter(&converter));
        Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                    nullptr, 0, WICBitmapPaletteTypeCustom));
        Image image;
        Check(converter->GetSize(&image.width, &image.height));
        const auto count = std::uint64_t(image.width) * image.height;
        if (!count || count > 16384ull * 16384)
            throw std::runtime_error("Unsupported image size");
        image.pixels.resize(count);
        Check(converter->CopyPixels(nullptr, image.width * 4, unsigned(count * 4),
                                    reinterpret_cast<BYTE*>(image.pixels.data())));
        return image;
    }

    template<class Work>
    void Rows(unsigned count, Work work)
    {
        const unsigned threads = std::min({count / 8, 24u, std::thread::hardware_concurrency()});
        if (threads < 2)
        {
            for (unsigned y = 0; y < count; ++y) work(y);
            return;
        }
        std::vector<std::jthread> workers;
        for (unsigned i = 0; i < threads; ++i)
            workers.emplace_back([&, i] {
                for (unsigned y = i; y < count; y += threads) work(y);
            });
    }

    struct Tap
    {
        unsigned pixel;
        float weight;
    };

    // Area filter on shrinking axes. Bilinear reconstruction at texel centres
    // on growing axes. Handle the two dimensions independently for atlases.
    auto Kernel(unsigned src, unsigned dst)
    {
        std::vector<std::vector<Tap>> taps(dst);
        const double step = double(src) / dst;
        for (unsigned i = 0; i < dst; ++i)
        {
            const double a = i * step, b = (i + 1) * step;
            if (src >= dst)
            {
                for (unsigned j = unsigned(a); j < b && j < src; ++j)
                    taps[i].push_back({j, float((std::min(b, j + 1.) - std::max(a, double(j))) / step)});
            }
            else
            {
                const double position = (i + .5) * step - .5;
                const auto j = int(std::floor(position));
                const float f = float(position - j);
                taps[i].push_back({unsigned(std::max(j, 0)), 1 - f});
                taps[i].push_back({std::min(unsigned(j + 1), src - 1), f});
            }
        }
        return taps;
    }

    template<class Sample, class Store>
    void Resize(const Image& image, unsigned width, unsigned height, Sample sample, Store store)
    {
        if (image.width == width && image.height == height)
        {
            Rows(height, [&](unsigned y) {
                for (unsigned i = y * width; i < (y + 1) * width; ++i)
                    store(i, sample(image.pixels[i]));
            });
            return;
        }
        const auto horizontal = Kernel(image.width, width), vertical = Kernel(image.height, height);
        Rows(height, [&](unsigned y) {
            for (unsigned x = 0; x < width; ++x)
            {
                Vector sum{};
                for (auto v : vertical[y])
                    for (auto u : horizontal[x])
                    {
                        const auto pixel = sample(image.pixels[v.pixel * image.width + u.pixel]);
                        for (unsigned c = 0; c < 4; ++c) sum[c] += pixel[c] * (u.weight * v.weight);
                    }
                store(y * width + x, sum);
            }
        });
    }

    auto Byte(float x) -> unsigned char
    {
        return static_cast<unsigned char>(std::clamp(x + .5f, 0.f, 255.f));
    }

    auto Unit(Vector n) -> Vector
    {
        const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length < 1.e-6f) return {0, 0, 1, 1};
        return {n[0] / length, n[1] / length, n[2] / length, 1};
    }

    enum class Kind { Color, Normal, Scalar };

    auto Load(IWICImagingFactory& factory, unsigned size, Kind kind, bool arm, wchar_t** inputs) -> Surface
    {
        const auto missing = [](const wchar_t* path) { return !path || std::wstring_view(path) == L"-"; };
        Surface result(size * size);
        auto put = [&](unsigned i, Vector v) { result[i] = v; };
        if (kind == Kind::Normal)
        {
            if (missing(inputs[0])) std::ranges::fill(result, Vector{0, 0, 1, 1});
            else
                Resize(Read(factory, inputs[0]), size, size, [](Pixel p) {
                    return Unit({p[0] - 127.5f, p[1] - 127.5f, p[2] - 127.5f, 1});
                }, put);
        }
        else if (kind == Kind::Color)
        {
            Image image = missing(inputs[0]) ? Image{size, size, std::vector<Pixel>(size * size, {255,255,255,255})}
                                             : Read(factory, inputs[0]);
            if (!missing(inputs[1]))
                Resize(Read(factory, inputs[1]), image.width, image.height,
                       [](Pixel p) { return Vector{float(p[0])}; },
                       [&](unsigned i, Vector v) { image.pixels[i][3] = Byte(v[0]); });
            std::array<float, 256> linear{};
            for (unsigned i = 0; i < 256; ++i)
            {
                const float x = i / 255.f;
                linear[i] = x <= .04045f ? x / 12.92f : std::pow((x + .055f) / 1.055f, 2.4f);
            }
            Resize(image, size, size, [&](Pixel p) {
                const float a = p[3] / 255.f;
                return Vector{linear[p[0]] * a, linear[p[1]] * a, linear[p[2]] * a, a};
            }, put);
        }
        else
        {
            std::ranges::fill(result, Vector{255, 179, 128, 255});
            for (unsigned channel = 0; channel < 3; channel += arm && !channel ? 2 : 1)
            {
                const auto* path = inputs[arm && channel == 2 ? 1 : channel];
                if (missing(path)) continue;
                Resize(Read(factory, path), size, size,
                       [](Pixel p) { return Vector{float(p[0]), float(p[1])}; },
                       [&](unsigned i, Vector v) {
                           result[i][channel] = v[0];
                           if (arm && channel == 0) result[i][1] = v[1];
                       });
            }
        }
        return result;
    }

    // Filter the original linear premultiplied colours and averaged normal
    // vectors throughout the pyramid. Coverage adjustment, renormalization
    // and quantization only affect the copy sent to the block encoder.
    auto Reduce(const Surface& src, unsigned size) -> Surface
    {
        const unsigned half = size / 2;
        Surface out(half * half);
        Rows(half, [&](unsigned y) {
            for (unsigned x = 0; x < half; ++x)
            {
                const auto i = 2 * (y * size + x);
                for (unsigned c = 0; c < 4; ++c)
                    out[y * half + x][c] = .25f * (src[i][c] + src[i + 1][c] + src[i + size][c] + src[i + size + 1][c]);
            }
        });
        return out;
    }

    // Use the alpha quantile that covers the same area as mip zero. Resolve
    // ties evenly at the cutoff so even binary masks retain their silhouette.
    void Preserve(std::vector<Pixel>& pixels, const Surface& surface, double coverage)
    {
        const auto target = unsigned(std::round(coverage * pixels.size()));
        if (std::ranges::count_if(pixels, [](Pixel p) { return p[3] >= Cutoff; }) == target) return;
        auto bin = [](float a) { return unsigned(std::clamp(a, 0.f, 1.f) * 65535 + .5f); };
        std::vector<unsigned> histogram(65536);
        for (const auto& v : surface) ++histogram[bin(v[3])];
        unsigned remaining = target, threshold = 65535;
        while (threshold && histogram[threshold] < remaining)
            remaining -= histogram[threshold--];
        const float scale = (Cutoff - .5f) * 65535 / std::max(1u, threshold);
        unsigned carry{};
        for (unsigned i = 0; i < pixels.size(); ++i)
        {
            const auto alpha = bin(surface[i][3]);
            bool pass = alpha > threshold;
            if (alpha == threshold)
            {
                carry += remaining;
                if (carry >= histogram[threshold])
                {
                    carry -= histogram[threshold];
                    pass = true;
                }
            }
            const int adjusted = Byte(surface[i][3] * scale);
            pixels[i][3] = static_cast<unsigned char>(pass ? std::max(adjusted, Cutoff) : std::min(adjusted, Cutoff - 1));
        }
    }

    void Dilate(std::vector<Pixel>& pixels, unsigned size)
    {
        // Spread colour into clear texels for the width of one BC block.
        // Use the original alpha to keep the parallel search order independent.
        Rows(size, [&](unsigned y) {
            for (unsigned x = 0; x < size; ++x)
            {
                auto& p = pixels[y * size + x];
                if (p[3]) continue;
                for (unsigned r = 1; r <= 4; ++r)
                {
                    unsigned count{}, red{}, green{}, blue{};
                    for (int dy : {-1, 0, 1})
                        for (int dx : {-1, 0, 1})
                        {
                            const auto& q = pixels[((y + dy * r) & (size - 1)) * size + ((x + dx * r) & (size - 1))];
                            if (!q[3]) continue;
                            red += q[0]; green += q[1]; blue += q[2]; ++count;
                        }
                    if (!count) continue;
                    p[0] = red / count; p[1] = green / count; p[2] = blue / count;
                    break;
                }
            }
        });
    }

    auto Quantize(const Surface& surface, Kind kind, unsigned size, double& coverage) -> std::vector<Pixel>
    {
        static const auto srgb = [] {
            std::array<unsigned char, 65536> table{};
            for (unsigned i = 0; i < table.size(); ++i)
            {
                const float x = i / 65535.f;
                table[i] = Byte(255 * (x <= .0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.f / 2.4f) - .055f));
            }
            return table;
        }();
        std::vector<Pixel> pixels(surface.size());
        Rows(size, [&](unsigned y) {
            for (unsigned i = y * size; i < (y + 1) * size; ++i)
            {
                const auto& v = surface[i];
                auto& p = pixels[i];
                if (kind == Kind::Color)
                {
                    p[3] = Byte(v[3] * 255);
                    if (p[3])
                        for (unsigned c = 0; c < 3; ++c)
                            p[c] = srgb[unsigned(65535 * std::clamp(v[c] / v[3], 0.f, 1.f) + .5f)];
                }
                else if (kind == Kind::Normal)
                {
                    const auto n = Unit(v);
                    p = {Byte((n[0] + 1) * 127.5f), Byte((n[1] + 1) * 127.5f), 0, 255};
                }
                else p = {Byte(v[0]), Byte(v[1]), Byte(v[2]), 255};
            }
        });
        if (kind == Kind::Color)
        {
            if (coverage < 0)
                coverage = double(std::ranges::count_if(pixels, [](Pixel p) { return p[3] >= Cutoff; })) / pixels.size();
            else Preserve(pixels, surface, coverage);
            if (coverage < 1) Dilate(pixels, size);
        }
        return pixels;
    }

    // Fit endpoints to the assigned interpolation weights by least squares.
    // Both codecs use the same two-column linear system.
    template<unsigned Channels>
    auto Fit(const Patch& block, const std::array<unsigned, 16>& weights, unsigned denominator,
             Vector& a, Vector& b, unsigned first = 0) -> bool
    {
        int aa{}, ab{}, bb{};
        std::array<int, Channels> ax{}, bx{};
        for (unsigned i = 0; i < 16; ++i)
        {
            const int v = weights[i], u = denominator - v;
            aa += u * u;
            ab += u * v;
            bb += v * v;
            for (unsigned j = 0; j < Channels; ++j)
            {
                ax[j] += u * block[i][first + j];
                bx[j] += v * block[i][first + j];
            }
        }
        const auto det = aa * bb - ab * ab;
        if (!det) return false;
        const float scale = float(denominator) / det;
        for (unsigned j = 0; j < Channels; ++j)
        {
            a[j] = (float(ax[j]) * bb - float(bx[j]) * ab) * scale;
            b[j] = (float(bx[j]) * aa - float(ax[j]) * ab) * scale;
        }
        return true;
    }

    auto BC4(const Patch& block, unsigned channel) -> std::uint64_t
    {
        unsigned low = 255, high = 0;
        for (auto p : block)
        {
            low = std::min(low, unsigned(p[channel]));
            high = std::max(high, unsigned(p[channel]));
        }
        if (low == high) return high;
        unsigned best = UINT_MAX;
        std::uint64_t output{};
        for (unsigned pass = 0; pass < 4; ++pass)
        {
            unsigned error{};
            std::uint64_t codes = high | (low << 8);
            std::array<unsigned, 16> weights{};
            const unsigned span = high - low;
            for (unsigned i = 0; i < 16; ++i)
            {
                const int target = 7 * (block[i][channel] - int(low));
                const unsigned w = std::min(7u, (unsigned(std::max(0, target)) + span / 2) / span);
                const int delta = target - int(w * span);
                error += delta * delta;
                weights[i] = w;
                codes |= std::uint64_t(w == 7 ? 0 : w == 0 ? 1 : 8 - w) << (16 + 3 * i);
            }
            if (error >= best) break;
            best = error;
            output = codes;
            Vector a{}, b{};
            if (!error || !Fit<1>(block, weights, 7, a, b, channel)) break;
            if ((low == Byte(a[0]) && high == Byte(b[0])) || Byte(b[0]) <= Byte(a[0])) break;
            low = Byte(a[0]);
            high = Byte(b[0]);
        }
        return output;
    }

    // BC7 mode 6 shares one axis between all four components. Seed it with
    // the dominant direction of the 4x4 patch in alpha-weighted colour space.
    constexpr int Importance[4]{1, 1, 1, 2};
    constexpr unsigned Weights[16]{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

    void PrincipalAxis(const Patch& block, Vector& a, Vector& b)
    {
        Vector mean{};
        for (auto p : block)
            for (unsigned c = 0; c < 4; ++c) mean[c] += p[c] * (1.f / 16);
        std::array<Vector, 4> covariance{};
        for (auto p : block)
            for (unsigned c = 0; c < 4; ++c)
                for (unsigned j = 0; j < 4; ++j)
                    covariance[c][j] += (p[c] - mean[c]) * (p[j] - mean[j]) * Importance[j];
        unsigned seed = 0;
        for (unsigned c = 1; c < 4; ++c)
            if (covariance[c][c] > covariance[seed][seed]) seed = c;
        a = b = mean;
        if (!covariance[seed][seed]) return;
        Vector axis{};
        axis[seed] = 1;
        for (unsigned iteration = 0; iteration < 4; ++iteration)
        {
            Vector next{};
            for (unsigned c = 0; c < 4; ++c)
                for (unsigned j = 0; j < 4; ++j) next[c] += covariance[c][j] * axis[j];
            float norm{};
            for (unsigned c = 0; c < 4; ++c) norm += next[c] * next[c] * Importance[c];
            const float scale = 1.f / std::sqrt(norm);
            for (unsigned c = 0; c < 4; ++c) axis[c] = next[c] * scale;
        }
        float low{}, high{};
        for (auto p : block)
        {
            float t{};
            for (unsigned c = 0; c < 4; ++c) t += axis[c] * (p[c] - mean[c]) * Importance[c];
            low = std::min(low, t);
            high = std::max(high, t);
        }
        for (unsigned c = 0; c < 4; ++c)
        {
            a[c] += low * axis[c];
            b[c] += high * axis[c];
        }
    }

    auto Endpoint(Vector target, bool opaque) -> Pixel
    {
        // The extra low bit is shared by all components of one endpoint.
        Pixel result{};
        float best = 1.e30f;
        for (int bit = opaque ? 1 : 0; bit <= 1; ++bit)
        {
            Pixel q{};
            float error{};
            for (unsigned c = 0; c < 4; ++c)
            {
                q[c] = static_cast<unsigned char>(std::clamp(int(target[c] + 1 - bit) / 2, 0, 127) * 2 + bit);
                const float delta = q[c] - target[c];
                error += delta * delta * Importance[c];
            }
            if (error < best) { result = q; best = error; }
        }
        return result;
    }

    auto Pack(Pixel a, Pixel b, std::uint64_t codes) -> Block
    {
        if (codes & 8)
        {
            // Index zero is the three-bit anchor. Complementing the symmetric
            // palette and exchanging the endpoints preserves every sample.
            std::swap(a, b);
            codes = ~codes;
        }
        std::uint64_t header = 0x40 | (std::uint64_t(a[0] & 1) << 63);
        for (unsigned c = 0; c < 4; ++c)
        {
            header |= std::uint64_t(a[c] >> 1) << (7 + c * 14);
            header |= std::uint64_t(b[c] >> 1) << (14 + c * 14);
        }
        return {header, (codes & ~15ull) | ((codes & 7) << 1) | (b[0] & 1)};
    }

    auto BC7(const Patch& block) -> Block
    {
        unsigned lo = 255, hi = 0;
        for (auto p : block)
        {
            lo = std::min(lo, unsigned(p[3]));
            hi = std::max(hi, unsigned(p[3]));
        }
        Vector a{}, b{};
        PrincipalAxis(block, a, b);
        unsigned best = UINT_MAX;
        Block result{};
        for (unsigned pass = 0; pass < 4; ++pass)
        {
            if (lo == 255) a[3] = b[3] = 255;
            else if (hi == 0) a[3] = b[3] = 0;
            else
            {
                if (a[3] > b[3]) std::swap(a, b);
                // Ensure each needed side of the alpha test survives P-bit
                // quantization, even for faint green-on-green edges.
                if (lo < Cutoff) a[3] = std::min(a[3], 108.5f);
                if (hi >= Cutoff) b[3] = std::max(b[3], 110.5f);
            }
            auto left = Endpoint(a, lo == 255), right = Endpoint(b, lo == 255);
            if (!hi) left[3] = right[3] = 0; // Matched below by even RGB endpoints.
            if (!hi)
                for (unsigned c = 0; c < 3; ++c) { left[c] &= 254; right[c] &= 254; }
            std::array<Pixel, 16> palette{};
            for (unsigned k = 0; k < 16; ++k)
                for (unsigned c = 0; c < 4; ++c)
                    palette[k][c] = static_cast<unsigned char>(((64 - Weights[k]) * left[c] + Weights[k] * right[c] + 32) >> 6);
            unsigned error{};
            std::uint64_t codes{};
            std::array<unsigned, 16> weights{};
            for (unsigned i = 0; i < 16; ++i)
            {
                unsigned distance = UINT_MAX, index{};
                for (unsigned k = 0; k < 16; ++k)
                {
                    if ((block[i][3] >= Cutoff) != (palette[k][3] >= Cutoff)) continue;
                    unsigned cost{};
                    for (unsigned c = 0; c < 4; ++c)
                    {
                        const int delta = block[i][c] - palette[k][c];
                        cost += delta * delta * Importance[c];
                    }
                    if (cost < distance) { distance = cost; index = k; }
                }
                error += distance;
                weights[i] = Weights[index];
                codes |= std::uint64_t(index) << (i * 4);
            }
            if (error >= best) break;
            best = error;
            result = Pack(left, right, codes);
            if (!error || !Fit<4>(block, weights, 64, a, b)) break;
        }
        return result;
    }

    auto Encode(const std::vector<Pixel>& pixels, unsigned size, Kind kind) -> std::vector<Block>
    {
        const unsigned width = (size + 3) / 4;
        std::vector<Block> blocks(width * width);
        Rows(width, [&](unsigned y) {
            for (unsigned x = 0; x < width; ++x)
            {
                Patch patch;
                for (unsigned j = 0; j < 4; ++j)
                    for (unsigned i = 0; i < 4; ++i)
                        patch[j * 4 + i] = pixels[std::min(size - 1, 4 * y + j) * size + std::min(size - 1, 4 * x + i)];
                blocks[y * width + x] = kind == Kind::Normal ? Block{BC4(patch, 0), BC4(patch, 1)} : BC7(patch);
            }
        });
        return blocks;
    }

    void Cook(int argc, wchar_t** argv)
    {
        const auto usage = "SurfaceCook out.bin size {color color.jpg [opacity.jpg] | normal gl.png | "
                           "scalar ao.jpg rough.jpg height.png | arm arm.jpg height.png}";
        if (argc < 5) throw std::runtime_error(usage);
        const std::wstring_view mode(argv[3]);
        Kind kind;
        if (mode == L"color" && argc <= 6) kind = Kind::Color;
        else if (mode == L"normal" && argc == 5) kind = Kind::Normal;
        else if ((mode == L"scalar" && argc == 7) || (mode == L"arm" && argc == 6)) kind = Kind::Scalar;
        else throw std::runtime_error(usage);
        wchar_t* end{};
        const auto n = std::wcstoul(argv[2], &end, 10);
        if (*end || n < 256 || n > 4096 || !std::has_single_bit(n))
            throw std::runtime_error("Expected a power of two from 256 to 4096");
        ComPtr<IWICImagingFactory> factory;
        Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        auto surface = Load(*factory.Get(), n, kind, mode == L"arm", argv + 4);
        std::ofstream output;
        output.exceptions(std::ios::badbit | std::ios::failbit);
        output.open(std::filesystem::path(argv[1]), std::ios::binary);
        double coverage = -1;
        for (unsigned size = n; size; size >>= 1)
        {
            const auto blocks = Encode(Quantize(surface, kind, size, coverage), size, kind);
            output.write(reinterpret_cast<const char*>(blocks.data()), blocks.size() * sizeof(Block));
            if (size > 1) surface = Reduce(surface, size);
        }
        output.close();
    }
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        Check(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
        Cook(argc, argv);
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "SurfaceCook: " << e.what() << '\n';
        return 1;
    }
}
