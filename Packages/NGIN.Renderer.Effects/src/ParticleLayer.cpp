#include <NGIN/Renderer/ParticleLayer.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <algorithm>
#include <numeric>
#include <bit>
#include <stdexcept>

namespace NGIN::ShaderCompiler
{
    auto ParticleShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer::Particles
{
    namespace G = Graphics;
    namespace
    {
        template <class T> auto Check(G::Result<T> result) -> T
        {
            if (!result)
            {
                throw std::runtime_error(result.error().message);
            }
            return std::move(result).value();
        }
    } // namespace

    struct Layer::Impl
    {
        G::Device &gpu;
        G::Buffer camera{}, samples{}, indices{}, upload{};
        G::Pipeline pipeline{};
        size_t capacity{};

        explicit Impl(G::Device &device) : gpu(device)
        {
            static_assert(sizeof(Sample) == 64 && sizeof(View) == 128);
            using Type = G::BindingType;
            const auto code = ShaderCompiler::FormatFor(gpu.Info().api);
            const auto shaders = ShaderCompiler::ParticleShaders();
            constexpr std::array layout{G::BindingLayout{0, Type::ReadBuffer, sizeof(View)},
                                        G::BindingLayout{1, Type::ReadBuffer, sizeof(Sample)},
                                        G::BindingLayout{2, Type::SampledTexture}};
            const G::PipelineDesc desc{.vertex = ShaderCompiler::FindShader("Particle.vs", code, shaders),
                                       .fragment = ShaderCompiler::FindShader("Particle.ps", code, shaders),
                                       .bindings = layout,
                                       .colorFormat = G::Format::RGBA16Float,
                                       .premultipliedAlpha = true,
                                       .label = "Translucent particles"};
            Check(ShaderCompiler::ValidatePipeline(desc, gpu.Info().api, shaders));
            pipeline = Check(gpu.CreatePipeline(desc));
        }
        void Release(G::ResourceHandle handle)
        {
            if (handle.device)
            {
                (void)gpu.Destroy(handle);
            }
        }
        ~Impl()
        {
            Release(camera);
            Release(samples);
            Release(upload);
            Release(indices);
            Release(pipeline);
        }
        void Draw(G::CommandRecorder &cmd, const View &view, G::Texture color, G::Texture depth,
                  std::span<const Sample> data, Stream extra, bool preserve)
        {
            using A = G::Access;
            if (data.size() > 1048576 || view.size[0] < 1 || view.size[1] < 1 || view.size[2] < 1)
            {
                throw std::invalid_argument("Invalid particle count or target extent");
            }
            const auto bytes = data.size_bytes();
            std::array<unsigned, 24> order{};
            std::iota(order.begin(), order.end(), 0u);
            Release(upload);
            upload = {};
            upload =
                Check(gpu.CreateBuffer({sizeof(View) + bytes + sizeof(order), G::Memory::Upload, "Particle upload"}));
            Check(gpu.Write(upload, 0, std::as_bytes(std::span(&view, 1))));
            if (bytes)
            {
                Check(gpu.Write(upload, sizeof(View), std::as_bytes(data)));
            }
            if (!indices.device)
            {
                Check(gpu.Write(upload, sizeof(View) + bytes, std::as_bytes(std::span(order))));
            }
            const auto copy = [&](G::Buffer &buffer, size_t offset, size_t size, A final, const char *label)
            {
                const auto before = buffer.device ? final : A::Undefined;
                if (!buffer.device)
                {
                    buffer =
                        Check(gpu.CreateBuffer({&buffer == &samples ? capacity : size, G::Memory::Device, label}));
                }
                Check(cmd.Barrier(buffer, before, A::CopyDest));
                Check(cmd.CopyBuffer(upload, offset, buffer, 0, size));
                Check(cmd.Barrier(buffer, A::CopyDest, final));
            };
            copy(camera, 0, sizeof(View), A::VertexRead, "Particle view");
            if (!indices.device)
            {
                copy(indices, sizeof(View) + bytes, sizeof(order), A::IndexRead, "Particle indices");
            }
            if (bytes)
            {
                if (bytes > capacity)
                {
                    Release(samples);
                    samples = {};
                    capacity = std::bit_ceil(bytes);
                }
                copy(samples, sizeof(View), bytes, A::VertexRead, "Particle samples");
            }
            Check(cmd.BeginRendering(color, {.preserve = preserve}));
            const auto bind = [&](G::Buffer buffer)
            {
                Check(cmd.Bind(pipeline, std::array{G::Binding{camera}, G::Binding{buffer}, G::Binding{depth}}));
                Check(cmd.SetIndexBuffer(indices));
            };
            if (bytes)
            {
                bind(samples);
                Check(cmd.DrawIndexed({24, unsigned(data.size()), 0, 0, 0}));
            }
            if (extra.particles.device)
            {
                bind(extra.particles);
                Check(cmd.DrawIndexedIndirectCount(extra.arguments, extra.count, 1));
            }
            Check(cmd.EndRendering());
        }
    };
    Layer::Layer(G::Device &device) : m_impl(std::make_unique<Impl>(device))
    {
    }
    Layer::~Layer() = default;
    void Layer::Draw(G::CommandRecorder &cmd, const View &view, G::Texture color, G::Texture depth,
                     std::span<const Sample> data, Stream extra, bool preserve)
    {
        m_impl->Draw(cmd, view, color, depth, data, extra, preserve);
    }
} // namespace NGIN::Renderer::Particles
