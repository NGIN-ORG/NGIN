#include "LightGrid.hpp"
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
#include <bit>
#include <bitset>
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

        constexpr unsigned VerticesPerInstance = 3 * 32;
        struct DrawFace
        {
            Face face;
            unsigned firstBatch, instancesPerBatch, instances, padding{};
        };
        static_assert(sizeof(DrawFace) == 128);

        auto Box(Point lo, Point hi, unsigned first, unsigned count) -> Detail::Bounds
        {
            Point center, extent;
            for (unsigned k = 0; k < 3; ++k)
            {
                center[k] = std::midpoint(hi[k], lo[k]);
                extent[k] = std::max(hi[k] - center[k], center[k] - lo[k]) + .0001f;
            }
            return {center, extent, first, count};
        }

        struct Casters
        {
            unsigned first{};
            std::vector<Detail::Bounds> nodes;

            // Preorder. Interior nodes have zero vertices, and start points
            // past their entire subtree. Leaf start is a vertex address.
            void Build(std::span<Detail::Bounds> batches)
            {
                if (batches.size() <= 4)
                {
                    nodes.insert(nodes.end(), batches.begin(), batches.end());
                    return;
                }
                Point lo = batches.front().center, hi = lo;
                for (const auto& b : batches)
                    for (unsigned k = 0; k < 3; ++k)
                    {
                        lo[k] = std::min(lo[k], b.center[k] - b.extent[k]);
                        hi[k] = std::max(hi[k], b.center[k] + b.extent[k]);
                    }
                const auto index = nodes.size();
                const auto parent = Box(lo, hi, 0, 0);
                nodes.push_back(parent);
                const auto axis = std::ranges::max_element(parent.extent) - parent.extent.begin();
                const auto split = batches.size() / 2;
                std::ranges::nth_element(batches, batches.begin() + split, {},
                                         [axis](const auto& b) { return b.center[axis]; });
                Build(batches.first(split));
                Build(batches.subspan(split));
                nodes[index].start = unsigned(nodes.size());
            }

            auto Visit(const Face& face, Point offset, unsigned& tests, auto visit) const -> bool
            {
                for (unsigned i = 0; i < nodes.size();)
                {
                    const auto& node = nodes[i++];
                    ++tests;
                    if (!node.Visible(face, offset))
                    {
                        if (!node.count) i = node.start;
                    }
                    else if (node.count && visit(node)) return true;
                }
                return false;
            }
        };

        auto Batches(std::span<const Point> vertices, unsigned first, unsigned end, unsigned size) -> Casters
        {
            Casters result{first, {}};
            std::vector<Detail::Bounds> batches;
            while (first < end)
            {
                const auto count = std::min(end - first, size);
                Point lo = vertices[first], hi = lo;
                for (const auto& p : vertices.subspan(first, count))
                    for (unsigned k = 0; k < 3; ++k)
                    {
                        if (!std::isfinite(p[k])) throw std::invalid_argument("Non-finite local shadow caster");
                        lo[k] = std::min(lo[k], p[k]);
                        hi[k] = std::max(hi[k], p[k]);
                    }
                batches.push_back(Box(lo, hi, first, count));
                first += count;
            }
            result.Build(batches);
            return result;
        }
    }

    struct Lighting::Impl
    {
        G::Device& gpu;
        G::Texture table{}, atlas{};
        G::Buffer vertices{}, indices{};
        G::Pipeline draw{}, clear{};
        struct Storage
        {
            G::Buffer handle{};
            std::size_t size{};
        };
        Storage faceBuffer, batchBuffer;
        std::array<Storage, 3> shadowUploads{};
        unsigned instancesPerBatch{};
        std::array<G::Buffer, 3> uploads{};
        Casters fixed;
        std::array<Casters, 2> moving;
        unsigned atlasWidth{}, atlasHeight{};
        bool tableReady{}, atlasReady{};
        Detail::LightGrid grid;
        std::array<Face, Detail::MaxFaces> previous{};
        std::bitset<Detail::MaxFaces> valid;

        explicit Impl(G::Device& device) : gpu(device) {}
        ~Impl()
        {
            Release(faceBuffer.handle);
            Release(batchBuffer.handle);
            for (auto upload : shadowUploads) Release(upload.handle);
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

            // Bound visibility storage even for large scenes with many
            // intersecting lights. Each of the three ranges may end early.
            constexpr unsigned target = VerticesPerInstance * 2048;
            const auto instances = std::max(12u, unsigned((positions.size() + target - 1) / target));
            const auto size = instances * VerticesPerInstance;
            auto stationary = Batches(positions, 0, firstShutter, size);
            std::array ranges{Batches(positions, firstShutter, firstTranslated, size),
                              Batches(positions, firstTranslated, unsigned(positions.size()), size)};
            G::Buffer points{}, sequential{}, upload{};
            if (!positions.empty())
            {
                std::vector<unsigned> linear(VerticesPerInstance * Detail::MaxFaces);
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
            instancesPerBatch = instances;
            valid.reset();
        }

        auto Pipeline(bool reset) -> G::Pipeline
        {
            constexpr std::array layout{
                G::BindingLayout{0, G::BindingType::ReadBuffer, sizeof(float)},
                G::BindingLayout{1, G::BindingType::ReadBuffer, sizeof(DrawFace)},
                G::BindingLayout{2, G::BindingType::ReadBuffer, sizeof(Batch)}};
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

        struct Batch
        {
            unsigned start, count;
        };

        // One list of visible caster batches and one face table per update.
        // No per-face resources, descriptor binds or copy commands.
        std::vector<DrawFace> commands;
        std::vector<Batch> visible;

        void Append(const Face& face)
        {
            const auto first = unsigned(visible.size());
            const auto submit = [&](const Casters& casters, Point offset) {
                casters.Visit(face, offset, grid.stats.casterTests, [&](const auto& batch) {
                    visible.push_back({batch.start, batch.count});
                    grid.stats.triangles += batch.count / 3;
                    return false;
                });
            };
            submit(fixed, {});
            for (unsigned j = 0; j < moving.size(); ++j)
                if (face.motion[j].first != ~0u)
                    submit(moving[j], face.motion[j].offset);
            if (first == visible.size()) return;
            const unsigned last = (visible.back().count + VerticesPerInstance - 1) / VerticesPerInstance;
            const unsigned count = (unsigned(visible.size()) - first - 1) * instancesPerBatch + last;
            commands.push_back({face, first, instancesPerBatch, count});
        }

        void UploadDraws(G::CommandRecorder& cmd, unsigned slot)
        {
            const auto faces = std::as_bytes(std::span(commands));
            const auto batches = std::as_bytes(std::span(visible));
            const auto ensure = [&](Storage& storage, std::size_t required, G::Memory memory) {
                if (storage.size >= required) return A::VertexRead;
                const auto size = std::bit_ceil(required);
                auto fresh = Checked(gpu.CreateBuffer({size, memory, "Local shadow work"}));
                Release(std::exchange(storage.handle, fresh));
                storage.size = size;
                return A::Undefined;
            };
            auto& upload = shadowUploads[slot];
            ensure(upload, faces.size() + batches.size(), G::Memory::Upload);
            // Recording the first copy pins the whole upload allocation.
            Checked(gpu.Write(upload.handle, 0, faces));
            Checked(gpu.Write(upload.handle, faces.size(), batches));
            const auto copy = [&](Storage& target, std::size_t offset, std::span<const std::byte> bytes) {
                const auto before = ensure(target, bytes.size(), G::Memory::Device);
                Checked(cmd.Barrier(target.handle, before, A::CopyDest));
                Checked(cmd.CopyBuffer(upload.handle, offset, target.handle, 0, bytes.size()));
                Checked(cmd.Barrier(target.handle, A::CopyDest, A::VertexRead));
                grid.stats.bytes += unsigned(bytes.size());
            };
            copy(faceBuffer, 0, faces);
            copy(batchBuffer, faces.size(), batches);
        }

        void Shadows(G::CommandRecorder& cmd, unsigned slot, float shutterY, Point translation)
        {
            const unsigned width = grid.atlasWidth, height = grid.atlasHeight;
            grid.stats.atlasBytes = width * height * 4;
            if (width != atlasWidth || height != atlasHeight)
            {
                auto fresh = Checked(gpu.CreateTexture({width, height, G::Format::D32Float, "Local shadow atlas"}));
                Release(std::exchange(atlas, fresh));
                atlasWidth = width;
                atlasHeight = height;
                atlasReady = false;
                valid.reset();
            }

            const std::array offsets{Point{0, shutterY, 0}, translation};
            std::vector<unsigned> dirty;
            std::bitset<Detail::MaxFaces> occupied;
            for (unsigned i = 0; i < grid.faces.size(); ++i)
            {
                auto& face = grid.faces[i];
                // Include a group's translation only while it can cast into this face.
                // An absent group's sentinel also invalidates the face it just vacated.
                for (unsigned j = 0; j < moving.size(); ++j)
                {
                    if (moving[j].Visit(face, offsets[j], grid.stats.casterTests, [](const auto&) { return true; }))
                        face.motion[j] = {offsets[j], moving[j].first};
                }
                const auto physical = grid.faceSlots[i];
                occupied.set(physical);
                if (valid[physical] && face == previous[physical]) continue;
                dirty.push_back(i);
            }
            grid.stats.redrawn = unsigned(dirty.size());
            if (atlasReady && dirty.empty())
            {
                valid = occupied;
                return;
            }

            const bool partial = atlasReady && dirty.size() < grid.faces.size();
            visible.clear();
            commands.clear();
            for (const auto i : dirty) Append(grid.faces[i]);
            if (!commands.empty())
            {
                if (!draw.device) draw = Pipeline(false);
                UploadDraws(cmd, slot);
            }
            if (partial && !clear.device) clear = Pipeline(true);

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
            if (!commands.empty())
            {
                Checked(cmd.Bind(draw, std::array{G::Binding{vertices}, G::Binding{faceBuffer.handle},
                                                 G::Binding{batchBuffer.handle}}));
                Checked(cmd.SetIndexBuffer(indices));
                for (unsigned i = 0; i < commands.size(); ++i)
                {
                    Checked(cmd.Scissor(commands[i].face.Rect()));
                    Checked(cmd.DrawIndexed({VerticesPerInstance, commands[i].instances, i * VerticesPerInstance, 0, 0}));
                    ++grid.stats.draws;
                }
            }
            Checked(cmd.EndRendering());
            Checked(cmd.Barrier(atlas, A::DepthWrite, A::FragmentRead));
            for (const auto i : dirty) previous[grid.faceSlots[i]] = grid.faces[i];
            valid = occupied;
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
            constexpr auto capacity = pitch * Detail::Height;
            auto& upload = uploads[slot];
            if (!upload.device) upload = Checked(gpu.CreateBuffer({capacity, G::Memory::Upload, "Lighting upload"}));
            if (!table.device)
                table = Checked(gpu.CreateTexture({Detail::Width, Detail::Height, G::Format::RGBA32Float, "Light grid"}));

            // D3D12 requires the initial write to cover an entire RT-capable
            // resource. Subsequent updates send only occupied mask groups.
            if (!tableReady) grid.data.resize(Detail::Width * Detail::Height);
            const auto data = std::as_bytes(std::span(grid.data));
            Checked(gpu.Write(upload, 0, data));
            Shadows(cmd, slot, offset, translation);
            const G::Rect region{0, 0, Detail::Width, unsigned(data.size() / pitch)};
            Checked(cmd.Barrier(table, tableReady ? A::FragmentRead : A::Undefined, A::CopyDest));
            Checked(cmd.CopyTexture(table, upload, pitch, true, region));
            Checked(cmd.Barrier(table, A::CopyDest, A::FragmentRead));
            tableReady = true;
            grid.stats.bytes += unsigned(data.size());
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
