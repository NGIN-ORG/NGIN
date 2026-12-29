#include "LightGrid.hpp"
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace NGIN::ShaderCompiler
{
    auto LightShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer
{
    namespace
    {
        namespace G = Graphics;
        namespace SC = ShaderCompiler;
        using A = G::Access;
        using Detail::Face;
        using Detail::Point;

        template<class T> auto Checked(G::Result<T> result) -> T
        {
            if (!result) throw std::runtime_error("Lighting: " + result.error().message);
            return std::move(result).value();
        }

        auto Batches(std::span<const Point> vertices, unsigned first, unsigned end) -> std::vector<Detail::Bounds>
        {
            std::vector<Detail::Bounds> batches;
            while (first < end)
            {
                const auto count = std::min(end - first, 3u * 384);
                Point lo = vertices[first], hi = lo;
                for (const auto& p : vertices.subspan(first, count))
                    for (unsigned k = 0; k < 3; ++k)
                    {
                        if (!std::isfinite(p[k])) throw std::invalid_argument("Non-finite local shadow caster");
                        lo[k] = std::min(lo[k], p[k]);
                        hi[k] = std::max(hi[k], p[k]);
                    }
                Point center, extent;
                for (unsigned k = 0; k < 3; ++k)
                {
                    center[k] = std::midpoint(hi[k], lo[k]);
                    extent[k] = std::max(hi[k] - center[k], center[k] - lo[k]) + .0001f;
                }
                batches.push_back({center, extent, first, count});
                first += count;
            }
            return batches;
        }
    }

    struct Lighting::Impl
    {
        G::Device& gpu;
        G::Texture table{}, atlas{};
        G::Buffer vertices{}, indices{};
        G::Pipeline draw{}, clear{};
        std::array<G::Buffer, Detail::MaxFaces> faceBuffers{};
        std::array<G::Buffer, 3> uploads{};
        std::vector<Detail::Bounds> fixed;
        std::array<std::vector<Detail::Bounds>, 2> moving;
        unsigned atlasBytes{};
        bool tableReady{}, atlasReady{};
        Detail::LightGrid grid;
        std::vector<Face> previous;

        explicit Impl(G::Device& device) : gpu(device) {}
        ~Impl()
        {
            for (auto buffer : faceBuffers) Release(buffer);
            for (auto buffer : uploads) Release(buffer);
            Release(clear);
            Release(draw);
            Release(vertices);
            Release(indices);
            Release(atlas);
            Release(table);
        }

        void Release(G::ResourceHandle handle)
        {
            if (handle.device) (void)gpu.Destroy(handle);
        }

        void Geometry(std::span<const Point> positions, unsigned firstShutter, unsigned firstTranslated)
        {
            static_assert(sizeof(Point) == 12);
            if (firstTranslated == ~0u) firstTranslated = unsigned(positions.size());
            if (firstShutter == ~0u) firstShutter = firstTranslated;
            if (positions.size() > std::numeric_limits<unsigned>::max() || positions.size() % 3 ||
                firstTranslated > positions.size() || firstShutter > firstTranslated ||
                firstShutter % 3 || firstTranslated % 3)
                throw std::invalid_argument("Expected complete triangles in ordered local shadow ranges");

            auto stationary = Batches(positions, 0, firstShutter);
            std::array ranges{Batches(positions, firstShutter, firstTranslated),
                              Batches(positions, firstTranslated, unsigned(positions.size()))};
            G::Buffer points{}, sequential{}, upload{};
            if (!positions.empty())
            {
                std::vector<unsigned> linear(positions.size());
                std::iota(linear.begin(), linear.end(), 0u);
                const auto bytes = std::as_bytes(positions);
                const auto ids = std::as_bytes(std::span(linear));
                try
                {
                    upload = Checked(gpu.CreateBuffer({bytes.size() + ids.size(), G::Memory::Upload, "Casters upload"}));
                    Checked(gpu.Write(upload, 0, bytes));
                    Checked(gpu.Write(upload, bytes.size(), ids));
                    auto cmd = Checked(gpu.Record(G::Queue::Graphics, "Local shadow geometry"));
                    auto copy = [&](G::Buffer& buffer, std::size_t offset, std::size_t size, A access) {
                        buffer = Checked(gpu.CreateBuffer({size, G::Memory::Device, "Local shadow geometry"}));
                        Checked(cmd.Barrier(buffer, A::Undefined, A::CopyDest));
                        Checked(cmd.CopyBuffer(upload, offset, buffer, 0, size));
                        Checked(cmd.Barrier(buffer, A::CopyDest, access));
                    };
                    copy(points, 0, bytes.size(), A::VertexRead);
                    copy(sequential, bytes.size(), ids.size(), A::IndexRead);
                    Checked(gpu.Submit(Checked(cmd.Close())));
                }
                catch (...)
                {
                    Release(points);
                    Release(sequential);
                    Release(upload);
                    throw;
                }
                Release(upload);
            }
            Release(std::exchange(vertices, points));
            Release(std::exchange(indices, sequential));
            fixed = std::move(stationary);
            moving = std::move(ranges);
            previous.clear();
        }

        auto Pipeline(bool reset) -> G::Pipeline
        {
            constexpr std::array layout{
                G::BindingLayout{0, G::BindingType::ReadBuffer, sizeof(float)},
                G::BindingLayout{1, G::BindingType::ReadBuffer, sizeof(Face)}};
            const auto code = SC::FormatFor(gpu.Info().api);
            const auto shaders = SC::LightShaders();
            G::PipelineDesc desc{.vertex = SC::FindShader(reset ? "LocalClear.vs" : "LocalShadow.vs", code, shaders),
                                 .colorFormat = G::Format::NoColor,
                                 .label = reset ? "Local shadow reset" : "Local shadows",
                                 .depth = reset ? G::DepthMode::LessEqual : G::DepthMode::GreaterEqual};
            if (!reset) desc.bindings = layout;
            Checked(SC::ValidatePipeline(desc, gpu.Info().api, shaders));
            return Checked(gpu.CreatePipeline(desc));
        }

        void DrawFace(G::CommandRecorder& cmd, unsigned i)
        {
            const auto& face = grid.faces[i];
            Checked(cmd.Bind(draw, std::array{G::Binding{vertices}, G::Binding{faceBuffers[i]}}));
            Checked(cmd.SetIndexBuffer(indices));
            Checked(cmd.Scissor(face.Rect()));
            // Submit runs of intersecting batches. A mesh can span batches
            // without turning every 384 triangles into a separate draw.
            unsigned start = 0, count = 0;
            const auto flush = [&] {
                if (!count) return;
                Checked(cmd.DrawIndexed({count, 1, start, 0, 0}));
                ++grid.stats.draws;
                grid.stats.triangles += count / 3;
                count = 0;
            };
            const auto submit = [&](const auto& batches, Point offset) {
                for (const auto& batch : batches)
                {
                    if (!batch.Visible(face, offset))
                    {
                        flush();
                        continue;
                    }
                    if (!count) start = batch.start;
                    count += batch.count;
                }
            };
            submit(fixed, {});
            for (unsigned j = 0; j < moving.size(); ++j)
                if (face.motion[j].first != ~0u)
                    submit(moving[j], face.motion[j].offset);
                else if (!moving[j].empty())
                    flush();
            flush();
        }

        void Shadows(G::CommandRecorder& cmd, G::Buffer upload, unsigned budget, float shutterY, Point translation)
        {
            const unsigned width = grid.faces.empty() ? 1 : 6 * Detail::TileSide;
            const unsigned height = grid.faces.empty() ? 1 : (budget + 1) / 2 * 2 * Detail::TileSide;
            grid.stats.atlasBytes = width * height * 4;
            if (grid.stats.atlasBytes != atlasBytes)
            {
                auto fresh = Checked(gpu.CreateTexture({width, height, G::Format::D32Float, "Local shadow atlas"}));
                Release(std::exchange(atlas, fresh));
                atlasBytes = grid.stats.atlasBytes;
                atlasReady = false;
                previous.clear();
            }

            const std::array offsets{Point{0, shutterY, 0}, translation};
            std::vector<unsigned> dirty;
            for (unsigned i = 0; i < grid.faces.size(); ++i)
            {
                auto& face = grid.faces[i];
                // Include a group's translation only while it can cast into this face.
                // An absent group's sentinel also invalidates the face it just vacated.
                for (unsigned j = 0; j < moving.size(); ++j)
                {
                    const auto visible = [&](const auto& batch) { return batch.Visible(face, offsets[j]); };
                    if (std::ranges::any_of(moving[j], visible))
                        face.motion[j] = {offsets[j], moving[j].front().start};
                }
                if (i < previous.size() && face == previous[i]) continue;
                dirty.push_back(i);
            }
            grid.stats.redrawn = unsigned(dirty.size());
            if (atlasReady && dirty.empty())
            {
                previous = grid.faces;
                return;
            }

            const bool partial = atlasReady && dirty.size() < grid.faces.size();
            if (!dirty.empty())
                Checked(gpu.Write(upload, grid.data.size() * sizeof(Detail::Row), std::as_bytes(std::span(grid.faces))));
            if (!dirty.empty() && !draw.device) draw = Pipeline(false);
            if (partial && !clear.device) clear = Pipeline(true);
            for (const auto i : dirty)
            {
                auto& buffer = faceBuffers[i];
                const auto before = buffer.device ? A::VertexRead : A::Undefined;
                if (!buffer.device)
                    buffer = Checked(gpu.CreateBuffer({sizeof(Face), G::Memory::Device, "Local shadow face"}));
                const auto at = grid.data.size() * sizeof(Detail::Row) + i * sizeof(Face);
                Checked(cmd.Barrier(buffer, before, A::CopyDest));
                Checked(cmd.CopyBuffer(upload, at, buffer, 0, sizeof(Face)));
                Checked(cmd.Barrier(buffer, A::CopyDest, A::VertexRead));
            }

            Checked(cmd.Barrier(atlas, atlasReady ? A::FragmentRead : A::Undefined, A::DepthWrite));
            Checked(cmd.BeginAttachments({}, G::DepthAttachment{.target = atlas, .clearDepth = 0, .preserve = partial}));
            if (partial)
            {
                Checked(cmd.Bind(clear, {}));
                Checked(cmd.SetIndexBuffer(indices));
                for (const auto i : dirty)
                {
                    Checked(cmd.Scissor(grid.faces[i].Rect()));
                    Checked(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                }
            }
            for (const auto i : dirty) DrawFace(cmd, i);
            Checked(cmd.EndRendering());
            Checked(cmd.Barrier(atlas, A::DepthWrite, A::FragmentRead));
            previous = grid.faces;
            atlasReady = true;
        }

        auto Record(G::CommandRecorder& cmd, std::span<const Scene::Light> lights, const LightView& view,
                    unsigned slot, unsigned budget, float offset, bool brute, Point translation) -> LightBindings
        {
            if (slot >= uploads.size() || budget > Detail::ShadowLimit || !std::isfinite(offset) ||
                !std::ranges::all_of(translation, [](float x) { return std::isfinite(x); }))
                throw std::invalid_argument("Invalid lighting slot, shadow budget or caster offset");
            grid.Build(lights, view, vertices.device ? budget : 0, brute);
            constexpr auto pitch = Detail::Width * sizeof(Detail::Row);
            constexpr auto capacity = pitch * Detail::Height + Detail::MaxFaces * sizeof(Face);
            auto& upload = uploads[slot];
            if (!upload.device) upload = Checked(gpu.CreateBuffer({capacity, G::Memory::Upload, "Lighting upload"}));
            if (!table.device)
                table = Checked(gpu.CreateTexture({Detail::Width, Detail::Height, G::Format::RGBA32Float, "Light grid"}));

            // D3D12 requires the initial write to cover an entire RT-capable
            // resource. Subsequent updates send only occupied mask groups.
            if (!tableReady) grid.data.resize(Detail::Width * Detail::Height);
            const auto data = std::as_bytes(std::span(grid.data));
            Checked(gpu.Write(upload, 0, data));
            Shadows(cmd, upload, budget, offset, translation);
            const G::Rect region{0, 0, Detail::Width, unsigned(data.size() / pitch)};
            Checked(cmd.Barrier(table, tableReady ? A::FragmentRead : A::Undefined, A::CopyDest));
            Checked(cmd.CopyTexture(table, upload, pitch, true, region));
            Checked(cmd.Barrier(table, A::CopyDest, A::FragmentRead));
            tableReady = true;
            grid.stats.bytes = unsigned(data.size() + grid.stats.redrawn * sizeof(Face));
            return {table, atlas, grid.stats};
        }
    };

    Lighting::Lighting(Graphics::Device& device) : m_impl(std::make_unique<Impl>(device)) {}
    Lighting::~Lighting() = default;

    void Lighting::SetGeometry(std::span<const std::array<float, 3>> positions, unsigned firstShutterVertex,
                               unsigned firstTranslatedVertex)
    {
        m_impl->Geometry(positions, firstShutterVertex, firstTranslatedVertex);
    }

    auto Lighting::Prepare(Graphics::CommandRecorder& cmd, std::span<const Scene::Light> lights,
                           const LightView& view, unsigned slot, unsigned budget,
                           float shutterYOffset, bool bruteForce, Point translation) -> LightBindings
    {
        return m_impl->Record(cmd, lights, view, slot, budget, shutterYOffset, bruteForce, translation);
    }
}
