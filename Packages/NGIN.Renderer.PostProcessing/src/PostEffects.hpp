#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Scene/PostProcessing.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <array>
#include <cmath>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace NGIN::ShaderCompiler
{
    auto PostShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer
{
    // One instance per camera. Record in presentation order on the same
    // queue as the view. Neither histogram nor exposure needs a host read.
    class PostEffects
    {
    public:
        struct Inputs
        {
            Graphics::Texture meter, bloom;
        };

        explicit PostEffects(Graphics::Device& device) : m_device(device) {}
        PostEffects(const PostEffects&) = delete;
        auto operator=(const PostEffects&) -> PostEffects& = delete;
        ~PostEffects()
        {
            ReleaseBloom();
            for (auto upload : m_uploads) Release(upload);
            Release(m_meter);
            Release(m_settings);
            Release(m_bins);
            Release(m_clear);
            Release(m_histogram);
            Release(m_adapt);
            Release(m_downsample);
            Release(m_upsample);
        }

        // HDR enters and leaves in FragmentRead. Bind both outputs to the
        // display pass. Disabled inputs alias HDR and must be masked there.
        // The caller has waited for this frame ring slot before recording.
        // baseExposure includes the camera multiplier but excludes EV bias.
        [[nodiscard]] auto Resolve(Graphics::CommandRecorder& cmd, Graphics::Texture hdr,
                                   unsigned width, unsigned height, const Scene::PostProcessing& p,
                                   float deltaSeconds, bool reset, bool freeze, bool histogram,
                                   float baseExposure, unsigned slot) -> Inputs
        {
            using namespace Graphics;
            if (!width || !height || !p.Valid() || !std::isfinite(baseExposure) || baseExposure <= 0 ||
                !std::isfinite(deltaSeconds) || deltaSeconds < 0)
                throw std::invalid_argument("Invalid post processing settings or view");

            Inputs result{hdr, hdr};
            const bool metering = p.automatic || histogram;
            if (p.bloom == 0 && m_width) ReleaseBloom();
            if (!metering && p.bloom == 0)
            {
                m_adapting = false;
                return result;
            }

            Check(cmd.Barrier(hdr, Access::FragmentRead, Access::ComputeRead));
            if (metering)
            {
                // Reset on cuts and when returning to automatic exposure.
                // Freezing keeps the current EV while the target stays live.
                const Parameters params{{p.lowPercent * .01f, p.highPercent * .01f, p.minEV, p.maxEV},
                                        {deltaSeconds, p.speedUp, p.speedDown, p.deadband},
                                        {baseExposure, float(p.centerWeighted), float(reset || !m_adapting),
                                         !p.automatic ? 0.f : freeze ? 2.f : 1.f}};
                Meter(cmd, hdr, width, height, params, slot);
                result.meter = m_meter;
            }
            m_adapting = p.automatic;
            if (p.bloom > 0) result.bloom = Scatter(cmd, hdr, width, height);
            Check(cmd.Barrier(hdr, Access::ComputeRead, Access::FragmentRead));
            return result;
        }

    private:
        struct Parameters
        {
            std::array<float, 4> limits, motion, control;
        };
        static_assert(sizeof(Parameters) == 48);

        struct Level
        {
            Graphics::Texture texture{};
            unsigned width{}, height{};
            Graphics::Access access{Graphics::Access::Undefined};
        };

        template<class T> static auto Check(Graphics::Result<T> result) -> T
        {
            if (!result) throw std::runtime_error("Post processing: " + result.error().message);
            return std::move(result).value();
        }

        void Release(Graphics::ResourceHandle handle)
        {
            if (handle.device) (void)m_device.Destroy(handle);
        }

        auto Create(std::string_view name, std::span<const Graphics::BindingLayout> layout,
                    const char* label) -> Graphics::Pipeline
        {
            const auto code = ShaderCompiler::FormatFor(m_device.Info().api);
            const auto bundle = ShaderCompiler::PostShaders();
            const Graphics::PipelineDesc desc{.compute = ShaderCompiler::FindShader(name, code, bundle),
                                              .bindings = layout, .label = label};
            Check(ShaderCompiler::ValidatePipeline(desc, m_device.Info().api, bundle));
            return Check(m_device.CreatePipeline(desc));
        }

        void Meter(Graphics::CommandRecorder& cmd, Graphics::Texture hdr, unsigned width, unsigned height,
                   const Parameters& params, unsigned slot)
        {
            using namespace Graphics;
            constexpr BindingLayout settings{0, BindingType::ReadBuffer, 16};
            if (!m_clear.device)
                m_clear = Create("PostClear.cs", std::array{BindingLayout{0, BindingType::WriteBuffer, 4}},
                                 "Clear luminance histogram");
            if (!m_histogram.device)
                m_histogram = Create("PostHistogram.cs", std::array{settings, BindingLayout{1, BindingType::SampledTexture},
                                    BindingLayout{2, BindingType::Sampler}, BindingLayout{3, BindingType::WriteBuffer, 4}},
                                    "Measure luminance");
            if (!m_adapt.device)
                m_adapt = Create("PostAdapt.cs", std::array{settings, BindingLayout{1, BindingType::WriteBuffer, 4},
                                 BindingLayout{2, BindingType::StorageTexture, 0, 1, Format::RGBA32Float}},
                                 "Adapt exposure");
            if (!m_bins.device)
                m_bins = Check(m_device.CreateBuffer({129 * 4, Memory::Device, "Histogram and exposure EV"}));
            if (!m_settings.device)
                m_settings = Check(m_device.CreateBuffer({sizeof(params), Memory::Device, "Meter settings"}));
            if (!m_meter.device)
                m_meter = Check(m_device.CreateTexture({128, 1, Format::RGBA32Float, "Meter display", true}));
            if (slot >= m_uploads.size()) m_uploads.resize(std::size_t(slot) + 1);
            auto& upload = m_uploads[slot];
            if (!upload.device)
                upload = Check(m_device.CreateBuffer({sizeof(params), Memory::Upload, "Meter upload"}));
            Check(m_device.Write(upload, 0, std::as_bytes(std::span(&params, 1))));
            Check(cmd.Barrier(m_settings, m_measured ? Access::ComputeRead : Access::Undefined, Access::CopyDest));
            Check(cmd.CopyBuffer(upload, 0, m_settings, 0, sizeof(params)));
            Check(cmd.Barrier(m_settings, Access::CopyDest, Access::ComputeRead));

            Check(cmd.Barrier(m_bins, m_measured ? Access::ComputeWrite : Access::Undefined, Access::ComputeWrite));
            Check(cmd.Bind(m_clear, std::array{Binding{m_bins}}));
            Check(cmd.Dispatch(1));
            Check(cmd.Barrier(m_bins, Access::ComputeWrite, Access::ComputeWrite));
            Check(cmd.Bind(m_histogram, std::array{Binding{m_settings}, Binding{hdr}, Binding{.filter = Filter::Linear},
                                                   Binding{m_bins}}));
            Check(cmd.Dispatch((width + 63) / 64, (height + 31) / 32));
            Check(cmd.Barrier(m_bins, Access::ComputeWrite, Access::ComputeWrite));
            Check(cmd.Barrier(m_meter, m_measured ? Access::FragmentRead : Access::Undefined, Access::ComputeWrite));
            Check(cmd.Bind(m_adapt, std::array{Binding{m_settings}, Binding{m_bins}, Binding{m_meter}}));
            Check(cmd.Dispatch(1));
            Check(cmd.Barrier(m_meter, Access::ComputeWrite, Access::FragmentRead));
            m_measured = true;
        }

        void ReleaseBloom()
        {
            for (const auto& level : m_down) Release(level.texture);
            for (const auto& level : m_up) Release(level.texture);
            m_down = {};
            m_up = {};
            m_width = m_height = 0;
        }

        auto Scatter(Graphics::CommandRecorder& cmd, Graphics::Texture hdr, unsigned width, unsigned height)
            -> Graphics::Texture
        {
            using namespace Graphics;
            constexpr std::array layout{BindingLayout{0, BindingType::SampledTexture}, BindingLayout{1, BindingType::Sampler},
                                        BindingLayout{2, BindingType::StorageTexture, 0, 1, Format::RGBA32Float},
                                        BindingLayout{3, BindingType::SampledTexture}};
            if (!m_downsample.device)
                m_downsample = Create("PostDown.cs", std::span(layout).first(3), "Reduce scene radiance");
            if (!m_upsample.device)
                m_upsample = Create("PostUp.cs", layout, "Reconstruct lens scatter");
            if (m_width != width || m_height != height)
            {
                ReleaseBloom();
                auto w = (width + 3) / 4, h = (height + 3) / 4;
                for (std::size_t i = 0; i < m_down.size(); ++i)
                {
                    constexpr auto format = Format::RGBA32Float;
                    m_down[i] = {Check(m_device.CreateTexture({w, h, format, "Bloom down", true})), w, h};
                    if (i < m_up.size())
                        m_up[i] = {Check(m_device.CreateTexture({w, h, format, "Bloom up", true})), w, h};
                    w = (w + 1) / 2;
                    h = (h + 1) / 2;
                }
                m_width = width;
                m_height = height;
            }

            const auto filter = [&](Level& level, Texture fine, Texture coarse, Access after)
            {
                Check(cmd.Barrier(level.texture, level.access, Access::ComputeWrite));
                const std::array inputs{Binding{fine}, Binding{.filter = Filter::Linear},
                                        Binding{level.texture}, Binding{coarse}};
                Check(cmd.Bind(coarse.device ? m_upsample : m_downsample,
                               std::span(inputs).first(coarse.device ? 4 : 3)));
                Check(cmd.Dispatch((level.width + 7) / 8, (level.height + 7) / 8));
                Check(cmd.Barrier(level.texture, Access::ComputeWrite, after));
                level.access = after;
                return level.texture;
            };
            auto image = hdr;
            for (auto& level : m_down) image = filter(level, image, {}, Access::ComputeRead);
            for (std::size_t i = m_up.size(); i-- > 0;)
                image = filter(m_up[i], m_down[i].texture, image, i ? Access::ComputeRead : Access::FragmentRead);
            return image;
        }

        Graphics::Device& m_device;
        Graphics::Pipeline m_clear{}, m_histogram{}, m_adapt{}, m_downsample{}, m_upsample{};
        Graphics::Buffer m_settings{}, m_bins{};
        std::vector<Graphics::Buffer> m_uploads;
        Graphics::Texture m_meter{};
        bool m_measured{}, m_adapting{};
        unsigned m_width{}, m_height{};
        std::array<Level, 5> m_down{};
        std::array<Level, 4> m_up{};
    };
}
