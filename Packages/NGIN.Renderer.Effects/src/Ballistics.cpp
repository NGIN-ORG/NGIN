#include <NGIN/Renderer/Ballistics.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <cmath>
#include <algorithm>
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
        using A = G::Access;
        template <class T> auto Check(G::Result<T> r) -> T
        {
            if (!r)
            {
                throw std::runtime_error(r.error().message);
            }
            return std::move(r).value();
        }
        struct Heap
        {
            G::Device &gpu;
            std::vector<G::ResourceHandle> items;
            explicit Heap(G::Device &d) : gpu(d) {}
            ~Heap()
            {
                for (auto h : items)
                {
                    (void)gpu.Destroy(h);
                }
            }
            template <class T> auto Keep(G::Result<T> r) -> T
            {
                auto h = Check(std::move(r));
                items.push_back(h);
                return h;
            }
        };
    } // namespace

    struct Ballistics::Impl
    {
        G::Device &gpu;
        Heap resources;
        G::Pipeline rank{}, scan{}, scatter{};
        G::Buffer info{}, source{}, ranks{}, counts{}, offsets{};
        Stream stream{};
        unsigned requests{}, limit{}, groups{};
        bool used{};

        Impl(G::Device &device, std::span<const Birth> data, unsigned cap) : gpu(device), resources(gpu)
        {
            static_assert(sizeof(Birth) == 64 && sizeof(Sample) == 64);
            if (data.empty() || data.size() > 1048576 || !cap || !device.Info().maxDrawCount)
            {
                throw std::invalid_argument("Unsupported ballistic pool size or device");
            }
            for (const auto &b : data)
            {
                auto valid = [](const auto &v)
                {
                    return std::ranges::all_of(v,
                                               [](float a) { return std::isfinite(a) && std::abs(a) <= 16777216; });
                };
                if (!valid(b.originTick) || !valid(b.velocityLife) || !valid(b.colorSize) || b.originTick[3] < 0 ||
                    b.originTick[3] != std::floor(b.originTick[3]) || b.velocityLife[3] < 1 ||
                    b.velocityLife[3] != std::floor(b.velocityLife[3]) || !(b.peak > 0 && b.peak < 1) ||
                    !(b.gain >= 0 && b.gain <= 1) || !std::isfinite(b.variation) || !std::isfinite(b.gravity) ||
                    b.colorSize[3] <= 0)
                {
                    throw std::invalid_argument("Invalid ballistic birth");
                }
            }
            requests = unsigned(data.size());
            limit = std::min(cap, requests);
            groups = (requests + 255) / 256;
            auto buffer = [&](size_t size, const char *label)
            { return resources.Keep(gpu.CreateBuffer({size, G::Memory::Device, label})); };
            info = buffer(16, "Tick counts");
            source = buffer(data.size_bytes(), "Immutable births");
            ranks = buffer(requests * 4, "Stable ranks");
            counts = buffer(groups * 4, "Block totals");
            offsets = buffer(groups * 4, "Block offsets");
            stream = {buffer(limit * sizeof(Sample), "Compacted sparks"), buffer(20, "Spark arguments"),
                      buffer(12, "Draw count")};

            const auto code = ShaderCompiler::FormatFor(gpu.Info().api);
            auto shaders = ShaderCompiler::ParticleShaders();
            using L = G::BindingLayout;
            constexpr auto ro = G::BindingType::ReadBuffer, rw = G::BindingType::WriteBuffer;
            auto pipeline = [&](const char *name, const auto &layout)
            {
                G::PipelineDesc desc{
                    .compute = ShaderCompiler::FindShader(name, code, shaders), .bindings = layout, .label = name};
                Check(ShaderCompiler::ValidatePipeline(desc, gpu.Info().api, shaders));
                return resources.Keep(gpu.CreatePipeline(desc));
            };
            rank = pipeline("Rank.cs", std::array{L{0, ro, 16}, L{1, ro, 64}, L{2, rw, 4}, L{3, rw, 4}});
            scan =
                pipeline("Offsets.cs", std::array{L{0, ro, 16}, L{1, ro, 4}, L{2, rw, 4}, L{3, rw, 4}, L{4, rw, 4}});
            scatter = pipeline("Scatter.cs",
                               std::array{L{0, ro, 16}, L{1, ro, 64}, L{2, ro, 4}, L{3, ro, 4}, L{4, rw, 64}});
            Heap staging(gpu);
            auto upload = staging.Keep(gpu.CreateBuffer({data.size_bytes(), G::Memory::Upload, "Birth upload"}));
            Check(gpu.Write(upload, 0, std::as_bytes(data)));
            auto cmd = Check(gpu.Record(G::Queue::Graphics, "Upload births"));
            Check(cmd.Barrier(source, A::Undefined, A::CopyDest));
            Check(cmd.CopyBuffer(upload, 0, source, 0, data.size_bytes()));
            Check(cmd.Barrier(source, A::CopyDest, A::ComputeRead));
            Check(gpu.Submit(Check(cmd.Close())));
        }

        auto Evaluate(unsigned tick) -> Stream
        {
            using B = G::Binding;
            auto cmd = Check(gpu.Record(G::Queue::Graphics, "Ballistic compute"));
            Heap staging(gpu);
            auto upload = staging.Keep(gpu.CreateBuffer({16, G::Memory::Upload, "Tick upload"}));
            const std::array packet{tick, requests, limit, groups};
            Check(gpu.Write(upload, 0, std::as_bytes(std::span(packet))));
            auto before = [&](G::Buffer b, A prior, A target)
            { Check(cmd.Barrier(b, used ? prior : A::Undefined, target)); };
            before(info, A::ComputeRead, A::CopyDest);
            Check(cmd.CopyBuffer(upload, 0, info, 0, 16));
            Check(cmd.Barrier(info, A::CopyDest, A::ComputeRead));
            before(ranks, A::ComputeRead, A::ComputeWrite);
            before(counts, A::ComputeRead, A::ComputeWrite);
            Check(cmd.Bind(rank, std::array{B{info}, B{source}, B{ranks}, B{counts}}));
            Check(cmd.Dispatch(groups));
            Check(cmd.Barrier(ranks, A::ComputeWrite, A::ComputeRead));
            Check(cmd.Barrier(counts, A::ComputeWrite, A::ComputeRead));
            before(offsets, A::ComputeRead, A::ComputeWrite);
            before(stream.arguments, A::IndirectRead, A::ComputeWrite);
            before(stream.count, A::IndirectRead, A::ComputeWrite);
            Check(cmd.Bind(scan, std::array{B{info}, B{counts}, B{offsets}, B{stream.arguments}, B{stream.count}}));
            Check(cmd.Dispatch(1));
            Check(cmd.Barrier(offsets, A::ComputeWrite, A::ComputeRead));
            Check(cmd.Barrier(stream.arguments, A::ComputeWrite, A::IndirectRead));
            Check(cmd.Barrier(stream.count, A::ComputeWrite, A::IndirectRead));
            before(stream.particles, A::VertexRead, A::ComputeWrite);
            Check(cmd.Bind(scatter, std::array{B{info}, B{source}, B{ranks}, B{offsets}, B{stream.particles}}));
            Check(cmd.Dispatch(groups));
            Check(cmd.Barrier(stream.particles, A::ComputeWrite, A::VertexRead));
            Check(gpu.Submit(Check(cmd.Close())));
            used = true;
            return stream;
        }

        auto Inspect() -> Audit
        {
            if (!used)
            {
                throw std::logic_error("Evaluate before reading particle counters");
            }
            Heap scratch(gpu);
            size_t bytes = limit * sizeof(Sample);
            auto copy = scratch.Keep(gpu.CreateBuffer({bytes + 32, G::Memory::Readback, "Verification only"}));
            auto cmd = Check(gpu.Record());
            auto read = [&](G::Buffer b, A access, size_t offset, size_t size)
            {
                Check(cmd.Barrier(b, access, A::CopySource));
                Check(cmd.CopyBuffer(b, 0, copy, offset, size));
                Check(cmd.Barrier(b, A::CopySource, access));
            };
            read(stream.count, A::IndirectRead, 0, 12);
            read(stream.arguments, A::IndirectRead, 12, 20);
            read(stream.particles, A::VertexRead, 32, bytes);
            Check(cmd.Barrier(copy, A::CopyDest, A::HostRead));
            Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
            Check(gpu.Collect());
            std::array<unsigned, 8> counters{};
            Check(gpu.Read(copy, 0, std::as_writable_bytes(std::span(counters))));
            if (counters[1] > requests || counters[0] != unsigned(counters[1] > 0) || counters[3] != 24 ||
                counters[4] != std::min(counters[1], limit) || counters[2] != counters[1] - counters[4] ||
                counters[5] || counters[6] || counters[7])
            {
                throw std::runtime_error("Invalid indirect draw counters");
            }
            Audit result;
            result.samples.resize(counters[4]);
            result.active = counters[1];
            result.clipped = counters[2];
            if (!result.samples.empty())
            {
                Check(gpu.Read(copy, 32, std::as_writable_bytes(std::span(result.samples))));
            }
            return result;
        }
    };
    Ballistics::Ballistics(G::Device &d, std::span<const Birth> births, unsigned cap)
        : m_impl(std::make_unique<Impl>(d, births, cap))
    {
    }
    Ballistics::~Ballistics() = default;
    auto Ballistics::Evaluate(unsigned tick) -> Stream
    {
        return m_impl->Evaluate(tick);
    }
    auto Ballistics::Inspect() -> Audit
    {
        return m_impl->Inspect();
    }
} // namespace NGIN::Renderer::Particles
