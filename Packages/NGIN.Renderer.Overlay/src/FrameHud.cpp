#include <NGIN/Renderer/FrameHud.hpp>
#include <NGIN/Graphics/FrameIntervals.hpp>
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <string>
#include <vector>

namespace NGIN::ShaderCompiler
{
    auto OverlayShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer
{
    struct FrameHud::Impl
    {
        using Clock = std::chrono::steady_clock;
        using Color = std::array<float, 4>;
        using Mask = std::uint64_t;
        struct Quad
        {
            std::array<float, 4> rect;
            Color color;
            std::array<std::uint32_t, 4> mask;
        };
        static_assert(sizeof(Quad) == 48);

        Impl(Graphics::Device& device, StatsView mode)
            : m_device(device), m_mode(mode) {}
        ~Impl()
        {
            Release(m_pipeline);
            Release(m_index);
            Release(m_data);
            Release(m_upload);
        }

        void Cycle()
        {
            m_mode = m_mode == StatsView::Compact ? StatsView::Graph :
                     m_mode == StatsView::Graph ? StatsView::Off : StatsView::Compact;
            Reset();
        }
        void Reset()
        {
            m_previous = {};
            m_refresh = {};
            m_intervals.Reset();
        }
        [[nodiscard]] auto Expanded() const -> bool { return m_mode == StatsView::Graph; }
        [[nodiscard]] auto Refreshing() const -> bool { return m_previous >= m_refresh; }

        void Presented(Clock::time_point now = Clock::now())
        {
            if (m_mode == StatsView::Off) return;
            if (m_previous != Clock::time_point{})
                m_intervals.Record(std::chrono::duration<double, std::milli>(now - m_previous).count());
            m_previous = now;
        }

        auto Draw(const Graphics::AcquiredImage& image, std::span<const std::string> details = {})
            -> Graphics::QueuePoint
        {
            using namespace Graphics;
            if (m_mode == StatsView::Off || image.desc.width < 144 || image.desc.height < 32) return {};
            if (m_width != image.desc.width || m_height != image.desc.height)
            {
                m_width = image.desc.width;
                m_height = image.desc.height;
                Reset();
            }
            if (!m_pipeline.device || image.desc.format != m_format)
                Prepare(image.desc.format);
            auto cmd = Check(m_device.Record(Queue::Graphics, "Stats UI"));
            if (Refreshing())
            {
                Upload(cmd, details);
                m_refresh = Clock::now() + std::chrono::milliseconds(250);
            }
            Check(cmd.Barrier(image.texture, Access::Present, Access::ColorAttachment));
            Check(cmd.BeginRendering(image.texture, {.preserve = true}));
            Check(cmd.Bind(m_pipeline, std::array{Binding{m_data}}));
            Check(cmd.SetIndexBuffer(m_index));
            Check(cmd.DrawIndexed({6, unsigned(m_quads.size()), 0, 0, 0}));
            Check(cmd.EndRendering());
            Check(cmd.Barrier(image.texture, Access::ColorAttachment, Access::Present));
            return Check(m_device.Submit(Check(cmd.Close())));
        }

    private:
        template<class T> static auto Check(Graphics::Result<T> result) -> T
        {
            if (!result) throw std::runtime_error("Stats display: " + result.error().message);
            return std::move(result).value();
        }
        void Release(Graphics::ResourceHandle handle)
        {
            if (handle.device) (void)m_device.Destroy(handle);
        }
        void Prepare(Graphics::Format format)
        {
            using namespace Graphics;
            constexpr std::array layout{BindingLayout{0, BindingType::ReadBuffer, sizeof(Quad)}};
            const auto code = ShaderCompiler::FormatFor(m_device.Info().api);
            const auto shaders = ShaderCompiler::OverlayShaders();
            const PipelineDesc desc{.vertex = ShaderCompiler::FindShader("FrameHud.vs", code, shaders),
                                    .fragment = ShaderCompiler::FindShader("FrameHud.ps", code, shaders),
                                    .bindings = layout, .colorFormat = format,
                                    .premultipliedAlpha = true, .label = "Frame statistics"};
            Check(ShaderCompiler::ValidatePipeline(desc, m_device.Info().api, shaders));
            auto replacement = Check(m_device.CreatePipeline(desc));
            Release(m_pipeline);
            m_pipeline = replacement;
            m_format = format;
            m_refresh = {};
        }
        // Five seven-bit columns, top row in the low bit.
        static auto Glyph(char letter) -> Mask
        {
            constexpr std::string_view characters = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.-/ms";
            static constexpr unsigned char columns[][5] = {
                {62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{34,65,73,73,54},{24,20,18,127,16},
                {39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30},
                {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},
                {127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},{32,64,65,63,1},
                {127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,2,4,8,127},{62,65,65,65,62},
                {127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
                {63,64,64,64,63},{31,32,64,32,31},{127,32,24,32,127},{99,20,8,20,99},{3,4,120,4,3},
                {97,81,73,69,67},{0,96,96,0,0},{8,8,8,8,8},{32,16,8,4,2},{124,4,24,4,120},{72,84,84,84,36}};
            static_assert(std::size(columns) == characters.size());
            const auto n = characters.find(letter);
            if (n == characters.npos) return 0;
            Mask bits{};
            for (unsigned i = 0; i != 5; ++i) bits |= Mask(columns[n][i]) << (7 * i);
            return bits;
        }
        void Build(std::span<const std::string> details)
        {
            constexpr Color white{.96f,.97f,.99f,1}, aqua{.47f,.87f,.82f,1}, amber{1,.69f,.31f,1};
            const bool graph = Expanded() && m_width >= 210 && m_height >= 80;
            const int w = graph ? 188 : 126;
            const int scale = std::clamp(std::min(int((m_height + 320) / 610), int(m_width) / (w + 16)), 1, 4);
            const int rows = graph ? std::min(int(details.size()), std::max(0, (int(m_height) / scale - 74) / 11)) : 0;
            const int h = graph ? 58 + rows * 11 : 17;
            const int left = int(m_width) - (w + 8) * scale, top = 8 * scale;
            m_quads.clear();
            const auto rect = [&](int x, int y, int width, int height, Color color, Mask mask = ~Mask{}) {
                if (m_format == Graphics::Format::RGBA16Float)
                    for (int i = 0; i < 3; ++i) color[i] = 2.5f * std::pow(color[i], 2.2f);
                for (int i = 0; i < 3; ++i) color[i] *= color[3];
                const float sx = 2.f / float(m_width), sy = -2.f / float(m_height);
                m_quads.push_back({{float(left + x * scale) * sx - 1.f, float(top + y * scale) * sy + 1.f,
                                    float(width * scale) * sx, float(height * scale) * sy}, color,
                                   {std::uint32_t(mask), std::uint32_t(mask >> 32)}});
            };
            const auto text = [&](int x, int y, std::string_view s, Color color) {
                for (const char c : s)
                {
                    if (x + 5 > w - 4) break;
                    if (const auto bits = Glyph(c)) rect(x, y, 5, 7, color, bits);
                    x += 6;
                }
            };
            rect(0, 0, w, h, {.035f,.055f,.075f,.81f});
            const auto fps = m_intervals.Count() ? std::format("{:.0f}", m_intervals.Fps()) : "--";
            const auto ms = m_intervals.Count() ? std::format("{:.1f}", m_intervals.Milliseconds()) : "--";
            text(6, 5, fps + " FPS", white);
            text(std::max(60, w - 6 - int(ms.size() + 3) * 6), 5, ms + " ms", aqua);
            if (!graph) return;

            // Recent successful presents, right-aligned. The line is 60 Hz.
            constexpr double target = 1000. / 60.;
            const auto count = std::min<std::size_t>(m_intervals.Count(), w - 12);
            for (std::size_t i = 0; i < count; ++i)
            {
                const double t = m_intervals.At(m_intervals.Count() - count + i);
                const int bar = int(std::clamp(std::round(t * 15 / target), 1., 30.));
                rect(w - 6 - int(count - i), 47 - bar, 1, bar, t > target ? amber : aqua);
            }
            rect(6, 32, w - 12, 1, {1,1,1,.48f});
            for (int i = 0; i < rows; ++i) text(6, 53 + i * 11, details[i], white);
        }
        void Upload(Graphics::CommandRecorder& cmd, std::span<const std::string> details)
        {
            using namespace Graphics;
            Build(details);
            constexpr std::array<std::uint32_t, 6> indices{0,1,2,2,1,3};
            const auto bytes = std::as_bytes(std::span(m_quads));
            // Recycle device buffers. Retire the staging buffer by its command
            // pin, never waiting on an earlier upload in the UI update.
            Release(m_upload);
            m_upload = {};
            m_upload = Check(m_device.CreateBuffer({bytes.size() + sizeof(indices), Memory::Upload, "Stats upload"}));
            Check(m_device.Write(m_upload, 0, bytes));
            if (!m_index.device)
            {
                m_index = Check(m_device.CreateBuffer({sizeof(indices), Memory::Device, "Stats indices"}));
                Check(m_device.Write(m_upload, bytes.size(), std::as_bytes(std::span(indices))));
                Check(cmd.Barrier(m_index, Access::Undefined, Access::CopyDest));
                Check(cmd.CopyBuffer(m_upload, bytes.size(), m_index, 0, sizeof(indices)));
                Check(cmd.Barrier(m_index, Access::CopyDest, Access::IndexRead));
            }
            auto before = Access::VertexRead;
            if (bytes.size() > m_capacity)
            {
                Release(m_data);
                m_data = {};
                m_capacity = bytes.size() + sizeof(Quad) * 32;
                m_data = Check(m_device.CreateBuffer({m_capacity, Memory::Device, "Stats quads"}));
                before = Access::Undefined;
            }
            Check(cmd.Barrier(m_data, before, Access::CopyDest));
            Check(cmd.CopyBuffer(m_upload, 0, m_data, 0, bytes.size()));
            Check(cmd.Barrier(m_data, Access::CopyDest, Access::VertexRead));
        }

        Graphics::Device& m_device;
        StatsView m_mode;
        Graphics::FrameIntervals m_intervals;
        Clock::time_point m_previous{}, m_refresh{};
        Graphics::Pipeline m_pipeline{};
        Graphics::Format m_format{};
        Graphics::Buffer m_index{}, m_data{}, m_upload{};
        std::size_t m_capacity{};
        unsigned m_width{}, m_height{};
        std::vector<Quad> m_quads;
    };

    FrameHud::FrameHud(Graphics::Device& device, StatsView mode) : m_impl(std::make_unique<Impl>(device, mode)) {}
    FrameHud::~FrameHud() = default;
    void FrameHud::Cycle() { m_impl->Cycle(); }
    void FrameHud::Reset() { m_impl->Reset(); }
    auto FrameHud::Expanded() const -> bool { return m_impl->Expanded(); }
    auto FrameHud::Refreshing() const -> bool { return m_impl->Refreshing(); }
    void FrameHud::Presented(std::chrono::steady_clock::time_point now) { m_impl->Presented(now); }
    auto FrameHud::Draw(const Graphics::AcquiredImage& image, std::span<const std::string> details)
        -> Graphics::QueuePoint
    {
        return m_impl->Draw(image, details);
    }
}
