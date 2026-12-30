#pragma once
#include "Scene.hpp"
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <memory>

namespace Lab
{
    template <class T> auto Check(G::Result<T> r) -> T
    {
        if (!r)
        {
            throw std::runtime_error(r.error().message);
        }
        return std::move(r).value();
    }
    using A = G::Access;
    using Format = G::Format;

    class Resources
    {
        G::Device &m_gpu;
        std::vector<G::ResourceHandle> m_handles;

      public:
        explicit Resources(G::Device &gpu) : m_gpu(gpu) {}
        Resources(const Resources &) = delete;
        ~Resources()
        {
            for (auto h : m_handles)
            {
                (void)m_gpu.Destroy(h);
            }
        }
        template <class T> auto Keep(G::Result<T> result) -> T
        {
            auto h = Check(std::move(result));
            m_handles.push_back(h);
            return h;
        }
    };

    class Canvas
    {
        struct Target
        {
            G::Texture hdr, depth;
            bool used{};
        };
        G::Device &m_gpu;
        Resources m_resources;
        std::unique_ptr<Particles::Layer> m_layer, m_detail;
        unsigned m_width, m_height;
        Target m_targets[2]{};
        G::Buffer m_info{}, m_indices{};
        G::Pipeline m_scene{}, m_finish{};
        G::QueuePoint m_last{};
        bool m_initialized{};
        unsigned m_draws{};

        auto Begin(const char *label) -> G::CommandRecorder { return Check(m_gpu.Record(G::Queue::Graphics, label)); }
        void Submit(G::CommandRecorder &cmd) { m_last = Check(m_gpu.Submit(Check(cmd.Close()))); }
        void Upload(G::CommandRecorder &cmd, const Camera &camera)
        {
            constexpr std::array<unsigned, 3> indices{0, 1, 2};
            Resources lifetime(m_gpu);
            auto upload = lifetime.Keep(
                m_gpu.CreateBuffer({sizeof(Camera) + sizeof(indices), G::Memory::Upload, "View upload"}));
            Check(m_gpu.Write(upload, 0, std::as_bytes(std::span(&camera, 1))));
            if (!m_initialized)
            {
                Check(m_gpu.Write(upload, sizeof(Camera), std::as_bytes(std::span(indices))));
            }
            Check(cmd.Barrier(m_info, m_initialized ? A::VertexRead : A::Undefined, A::CopyDest));
            Check(cmd.CopyBuffer(upload, 0, m_info, 0, sizeof(Camera)));
            Check(cmd.Barrier(m_info, A::CopyDest, A::VertexRead));
            if (!m_initialized)
            {
                Check(cmd.Barrier(m_indices, A::Undefined, A::CopyDest));
                Check(cmd.CopyBuffer(upload, sizeof(Camera), m_indices, 0, sizeof(indices)));
                Check(cmd.Barrier(m_indices, A::CopyDest, A::IndexRead));
                m_initialized = true;
            }
        }
        void View(const Fx::Program &program, const Fx::Frame &frame, const Shot &shot, unsigned index,
                  Particles::Stream extra, std::span<const Particles::Sample> additive)
        {
            auto &target = m_targets[index];
            auto camera = MakeCamera(shot, m_width, m_height, frame.tick, index != 0);
            auto cmd = Begin("Backdrop");
            if (shot.split)
            {
                camera.view.size[3] = 2;
            }
            Upload(cmd, camera);
            camera.view.size[3] = shot.coverage ? 1 : 0;
            auto before = target.used ? A::FragmentRead : A::Undefined;
            Check(cmd.Barrier(target.hdr, before, A::ColorAttachment));
            Check(cmd.Barrier(target.depth, before, A::ColorAttachment));
            Check(cmd.BeginAttachments(std::array{G::ColorAttachment{target.hdr}, G::ColorAttachment{target.depth}}));
            Check(cmd.Bind(m_scene, std::array{G::Binding{m_info}}));
            Check(cmd.SetIndexBuffer(m_indices));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            Check(cmd.Barrier(target.depth, A::ColorAttachment, A::FragmentRead));
            target.used = true;
            if (shot.off)
            {
                Check(cmd.Barrier(target.hdr, A::ColorAttachment, A::FragmentRead));
                Submit(cmd);
                return;
            }
            Submit(cmd);
            auto data = Extract(program, frame, shot, camera);
            m_draws += unsigned(data.size() + additive.size());
            auto particles = Begin("Particles");
            if (!m_layer)
            {
                m_layer = std::make_unique<Particles::Layer>(m_gpu);
            }
            m_layer->Draw(particles, camera.view, target.hdr, target.depth, data, extra);
            if (!additive.empty())
            {
                if (!m_detail)
                {
                    m_detail = std::make_unique<Particles::Layer>(m_gpu);
                }
                m_detail->Draw(particles, camera.view, target.hdr, target.depth, additive);
            }
            Check(particles.Barrier(target.hdr, A::ColorAttachment, A::FragmentRead));
            Submit(particles);
        }

      public:
        Canvas(G::Device &gpu, unsigned w, unsigned h, Format format, bool split)
            : m_gpu(gpu), m_resources(gpu), m_width(split ? w / 2 : w), m_height(h)
        {
            for (unsigned i = 0; i < 1u + split; ++i)
            {
                m_targets[i].hdr =
                    m_resources.Keep(gpu.CreateTexture({m_width, h, Format::RGBA16Float, "Scene HDR"}));
                m_targets[i].depth =
                    m_resources.Keep(gpu.CreateTexture({m_width, h, Format::R32Float, "Linear depth"}));
            }
            m_info = m_resources.Keep(gpu.CreateBuffer({sizeof(Camera), G::Memory::Device, "Lab camera"}));
            m_indices = m_resources.Keep(gpu.CreateBuffer({12, G::Memory::Device, "Triangle"}));
            using T = G::BindingType;
            using L = G::BindingLayout;
            constexpr std::array background{L{0, T::ReadBuffer, sizeof(Camera)}};
            constexpr std::array display{background[0], L{1, T::SampledTexture}, L{2, T::Sampler},
                                         L{3, T::SampledTexture}};
            constexpr std::array extra{G::ColorTarget{Format::R32Float}};
            auto code = [&](auto name)
            { return NGIN::ShaderCompiler::FindShader(name, NGIN::ShaderCompiler::FormatFor(gpu.Info().api)); };
            auto pipeline = [&](G::PipelineDesc desc)
            {
                Check(NGIN::ShaderCompiler::ValidatePipeline(desc, gpu.Info().api));
                return m_resources.Keep(gpu.CreatePipeline(desc));
            };
            m_scene = pipeline({.vertex = code("Screen.vs"),
                                .fragment = code("Scene.ps"),
                                .bindings = background,
                                .colorFormat = Format::RGBA16Float,
                                .label = "Effects stage",
                                .additionalColors = extra});
            m_finish = pipeline({.vertex = code("Screen.vs"),
                                 .fragment = code("Finish.ps"),
                                 .bindings = display,
                                 .colorFormat = format,
                                 .label = "Display"});
        }
        auto Last() const -> G::QueuePoint { return m_last; }
        auto Draws() const -> unsigned { return m_draws; }
        void Render(const Fx::Program &program, const Fx::Frame &frame, const Shot &shot, G::Texture image, A initial,
                    bool present, G::Buffer capture = {}, unsigned pitch = 0, Particles::Stream extra = {},
                    std::span<const Particles::Sample> additive = {})
        {
            m_draws = 0;
            View(program, frame, shot, 0, extra, additive);
            if (shot.split)
            {
                View(program, frame, shot, 1, extra, additive);
            }
            auto cmd = Begin("Display");
            Check(cmd.Barrier(image, initial, A::ColorAttachment));
            Check(cmd.BeginRendering(image));
            Check(cmd.Bind(m_finish, std::array{G::Binding{m_info}, G::Binding{m_targets[0].hdr},
                                                G::Binding{{}, G::Filter::Linear},
                                                G::Binding{m_targets[shot.split ? 1 : 0].hdr}}));
            Check(cmd.SetIndexBuffer(m_indices));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            if (present)
            {
                Check(cmd.Barrier(image, A::ColorAttachment, A::Present));
            }
            if (capture.device)
            {
                Check(cmd.Barrier(image, A::ColorAttachment, A::CopySource));
                Check(cmd.CopyTexture(image, capture, pitch, false));
                Check(cmd.Barrier(capture, A::CopyDest, A::HostRead));
            }
            Submit(cmd);
        }
    };
} // namespace Lab
