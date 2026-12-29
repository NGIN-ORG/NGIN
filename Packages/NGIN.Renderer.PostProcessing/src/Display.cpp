#include <NGIN/Renderer/Display.hpp>
#include "PostEffects.hpp"
#include <NGIN/Scene/PostProcessingFields.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace NGIN::Renderer
{
    namespace
    {
        namespace G = Graphics;
        using Tone = Scene::ToneMapper;
        using Row = std::array<float, 4>;
        using Packet = std::array<Row, 3>;
        static_assert(sizeof(Packet) == DisplayBindings::layout.front().stride);
        constexpr auto& Tones = Scene::ToneNames;

        template <class T> auto Checked(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error("Display: " + result.error().message);
            return std::move(result).value();
        }

        // Approximate the white point on the Planckian locus with CIE xy
        // chromaticities. Normalize the RGB gains at the neutral slider value.
        auto Illuminant(double kelvin) -> std::array<double, 3>
        {
            const double n = 1000 / kelvin;
            const double x = kelvin < 4000 ? ((-.2661239 * n - .2343589) * n + .8776956) * n + .17991
                                           : ((-3.0258469 * n + 2.1070379) * n + .2226347) * n + .24039;
            const double y = kelvin < 2222 ? ((-1.1063814 * x - 1.34811020) * x + 2.18555832) * x - .20219683
                           : kelvin < 4000 ? ((-.9549476 * x - 1.37418593) * x + 2.09137015) * x - .16748867
                                           : ((3.081758 * x - 5.8733867) * x + 3.75112997) * x - .37001483;
            const double a = x / y, b = (1 - x - y) / y;
            return {3.24045 * a - 1.53714 - .49853 * b, -.96927 * a + 1.87601 + .04156 * b,
                    .05564 * a - .20403 + 1.05723 * b};
        }

        auto WhiteBalance(const Scene::PostProcessing& p) -> Row
        {
            if (p.temperature == 6500 && p.tint == 0)
                return {1, 1, 1, 0};
            const auto neutral = Illuminant(6500);
            const auto white = Illuminant(p.temperature);
            const auto r = neutral[0] / white[0];
            const auto g = neutral[1] / white[1] * std::exp2(-p.tint);
            const auto b = neutral[2] / std::max(.08, white[2]);
            const auto y = .2126 * r + .7152 * g + .0722 * b;
            return {float(r / y), float(g / y), float(b / y), 1};
        }
    }

    auto ToneName(Scene::ToneMapper tone) -> std::string_view
    {
        return Tones.at(unsigned(tone));
    }

    auto DisplaySettings::Option(std::string_view flag, std::string_view value) -> bool
    {
        const auto invalid = [&] { return std::runtime_error("Invalid " + std::string(flag) + " " + std::string(value)); };
        const auto number = [&] {
            auto s = value;
            if (s.starts_with('+') && !s.starts_with("+-"))
                s.remove_prefix(1);
            float result{};
            const auto end = s.data() + s.size();
            const auto parsed = std::from_chars(s.data(), end, result);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(result))
                throw invalid();
            return result;
        };
        const auto toggle = [&] {
            if (value != "on" && value != "off")
                throw invalid();
            return value == "on";
        };
        if (flag == "--tone")
        {
            const auto it = std::ranges::find(Tones, value);
            if (it == Tones.end())
                throw invalid();
            post.tone = Tone(it - Tones.begin());
        }
        else if (flag == "--post-view")
        {
            constexpr std::array<std::string_view, 4> names{"scene", "histogram", "false-color", "calibration"};
            const auto it = std::ranges::find(names, value);
            if (it == names.end())
                throw invalid();
            view = PostView(it - names.begin());
        }
        else if (flag == "--auto-exposure") post.automatic = toggle();
        else if (flag == "--freeze-exposure") freeze = toggle();
        else if (flag == "--center-weighted") post.centerWeighted = toggle();
        else if (flag == "--ev") post.ev = number();
        else if (flag == "--min-ev") post.minEV = number();
        else if (flag == "--max-ev") post.maxEV = number();
        else if (flag == "--speed-up") post.speedUp = number();
        else if (flag == "--speed-down") post.speedDown = number();
        else if (flag == "--low-percent") post.lowPercent = number();
        else if (flag == "--high-percent") post.highPercent = number();
        else if (flag == "--deadband") post.deadband = number();
        else if (flag == "--temperature") post.temperature = number();
        else if (flag == "--tint") post.tint = number();
        else if (flag == "--contrast") post.contrast = number();
        else if (flag == "--saturation") post.saturation = number();
        else if (flag == "--bloom") post.bloom = number();
        else if (flag == "--vignette") post.vignette = number();
        else return false;
        return true;
    }

    struct Display::Impl
    {
        G::Device& gpu;
        std::filesystem::path directory;
        struct Slot
        {
            G::Buffer upload{}, gpu{};
            bool ready{};
        };
        std::array<Slot, 3> slots{};
        std::array<G::Texture, 2> tables{};
        std::unique_ptr<PostEffects> effects;

        explicit Impl(G::Device& device) : gpu(device) {}
        ~Impl()
        {
            for (auto& slot : slots)
            {
                if (slot.gpu.device) (void)gpu.Destroy(slot.gpu);
                if (slot.upload.device) (void)gpu.Destroy(slot.upload);
            }
            for (auto table : tables)
                if (table.device) (void)gpu.Destroy(table);
        }

        auto Table(G::CommandRecorder& cmd, Tone tone, G::Texture unused) -> G::Texture
        {
            if (tone != Tone::AgX && tone != Tone::ACES2)
                return unused;
            auto& out = tables[tone == Tone::AgX ? 0 : 1];
            if (out.device)
                return out;
            constexpr unsigned side = 64, pitch = side * side * 8;
            const auto path = directory / (std::string(ToneName(tone)) + ".rgba16f");
            std::vector<std::byte> bytes(side * pitch);
            std::ifstream file(path, std::ios::binary);
            if (directory.empty() || !file.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) || file.peek() != EOF)
                throw std::runtime_error("Missing or invalid SDR view table " + path.string());
            auto upload = Checked(gpu.CreateBuffer({bytes.size(), G::Memory::Upload, "View table upload"}));
            try
            {
                Checked(gpu.Write(upload, 0, bytes));
                out = Checked(gpu.CreateTexture({side * side, side, G::Format::RGBA16Float, "SDR view table"}));
                Checked(cmd.Barrier(out, G::Access::Undefined, G::Access::CopyDest));
                Checked(cmd.CopyTexture(out, upload, pitch, true));
                Checked(cmd.Barrier(out, G::Access::CopyDest, G::Access::FragmentRead));
            }
            catch (...)
            {
                (void)gpu.Destroy(upload);
                if (out.device) (void)gpu.Destroy(out);
                out = {};
                throw;
            }
            (void)gpu.Destroy(upload);
            return out;
        }
    };

    Display::Display(G::Device& device) : m_impl(std::make_unique<Impl>(device)) {}
    Display::~Display() = default;
    void Display::SetDirectory(std::filesystem::path directory)
    {
        m_impl->directory = std::move(directory);
    }

    auto Display::Prepare(G::CommandRecorder& cmd, G::Texture hdr, unsigned width, unsigned height,
                          const DisplaySettings& settings, float baseExposure, unsigned slot) -> DisplayBindings
    {
        auto& self = *m_impl;
        auto& gpu = self.gpu;
        auto& frame = self.slots.at(slot);
        auto p = settings.post;
        if (!p.Valid() || settings.view > PostView::Calibration)
            throw std::runtime_error("Invalid scene post processing settings");
        if (settings.view == PostView::Calibration)
        {
            p.automatic = false;
            p.bloom = p.vignette = 0;
        }
        DisplayBindings bindings{};
        bindings.lut = self.Table(cmd, p.tone, hdr);
        bindings.meter = bindings.bloom = hdr;
        const bool histogram = settings.view == PostView::Histogram;
        if (p.automatic || histogram || p.bloom > 0)
        {
            if (!self.effects) self.effects = std::make_unique<PostEffects>(gpu);
            auto textures = self.effects->Resolve(cmd, hdr, width, height, p, settings.elapsed, settings.cut,
                                                  settings.freeze, histogram, baseExposure, slot);
            bindings.meter = textures.meter;
            bindings.bloom = textures.bloom;
        }
        else if (settings.view != PostView::Calibration || !settings.post.automatic)
            self.effects.reset();
        const Packet data{{{float(p.tone), std::exp2(p.ev), float(p.automatic), float(settings.view)},
                           WhiteBalance(p), {p.contrast, p.saturation, p.bloom, p.vignette}}};
        if (!frame.upload.device)
            frame.upload = Checked(gpu.CreateBuffer({sizeof(data), G::Memory::Upload, "Display upload"}));
        if (!frame.gpu.device)
            frame.gpu = Checked(gpu.CreateBuffer({sizeof(data), G::Memory::Device, "Display parameters"}));
        Checked(gpu.Write(frame.upload, 0, std::as_bytes(std::span(&data, 1))));
        Checked(cmd.Barrier(frame.gpu, frame.ready ? G::Access::VertexRead : G::Access::Undefined, G::Access::CopyDest));
        Checked(cmd.CopyBuffer(frame.upload, 0, frame.gpu, 0, sizeof(data)));
        Checked(cmd.Barrier(frame.gpu, G::Access::CopyDest, G::Access::VertexRead));
        frame.ready = true;
        bindings.parameters = frame.gpu;
        return bindings;
    }
}
