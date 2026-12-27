#include <NGIN/Renderer/Detail/Cooked.hpp>
#include <NGIN/Containers/FlatHashMap.hpp>
#include <NGIN/Containers/Vector.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace NGIN::Renderer::Detail
{
    namespace
    {
        namespace G = Graphics;
        namespace RG = RenderGraph;
        using G::Access;
        using G::Result;

        static_assert(sizeof(Math::Matrix4F) == 64 && std::is_trivially_copyable_v<Math::Matrix4F>);

        auto Invalid(std::string message)
        {
            return std::unexpected(G::Error{G::ErrorCode::InvalidArgument, std::move(message)});
        }

        // Graph callbacks share the resident and frame handles. After recording,
        // command lists pin native resources independently until GPU retirement.
        class Handles
        {
        public:
            explicit Handles(G::Device& device) : m_device(device) {}
            Handles(const Handles&) = delete;
            auto operator=(const Handles&) -> Handles& = delete;
            ~Handles()
            {
                for (auto handle : m_handles) static_cast<void>(m_device.Destroy(handle));
            }

            template<class T>
            auto Own(Result<T> result) -> Result<T>
            {
                if (result)
                {
                    try { m_handles.PushBack(*result); }
                    catch (...)
                    {
                        static_cast<void>(m_device.Destroy(*result));
                        throw;
                    }
                }
                return result;
            }

            auto Upload(std::span<const std::byte> bytes) -> Result<G::Buffer>
            {
                auto src = Own(m_device.CreateBuffer({bytes.size(), G::Memory::Upload, "Renderer upload"}));
                if (!src) return std::unexpected(src.error());
                if (auto result = m_device.Write(*src, 0, bytes); !result) return std::unexpected(result.error());
                return src;
            }

        private:
            G::Device& m_device;
            Containers::Vector<G::ResourceHandle> m_handles;
        };

        struct Mesh
        {
            G::Buffer vertices, indices;
            G::Texture texture;
            UInt32 indexCount;
        };

        struct Resident
        {
            explicit Resident(G::Device& owner) : device(owner), handles(owner) {}
            G::Device& device;
            Handles handles;
            Containers::FlatHashMap<UInt64, Mesh> meshes;
            G::Pipeline pipeline;
            std::string label;
            G::Rendering rendering;
            G::Format format;
            bool depth{};
        };

        auto Geometry(Resident& assets, G::CommandRecorder& cmd, std::span<const Byte> bytes, Access access)
            -> Result<G::Buffer>
        {
            Handles staging(assets.device);
            auto src = staging.Upload(std::as_bytes(bytes));
            if (!src) return std::unexpected(src.error());
            auto dst = assets.handles.Own(assets.device.CreateBuffer({bytes.size(), G::Memory::Device, "Cooked geometry"}));
            if (!dst) return std::unexpected(dst.error());
            if (auto r = cmd.Barrier(*dst, Access::Undefined, Access::CopyDest); !r) return std::unexpected(r.error());
            if (auto r = cmd.CopyBuffer(*src, 0, *dst, 0, bytes.size()); !r) return std::unexpected(r.error());
            if (auto r = cmd.Barrier(*dst, Access::CopyDest, access); !r) return std::unexpected(r.error());
            return dst;
        }

        auto Texture(Resident& assets, G::CommandRecorder& cmd, const Assets::TextureView& view) -> Result<G::Texture>
        {
            const UInt64 row = UInt64(view.width) * 4;
            const UInt64 pitch = (row + 255) & ~UInt64{255};
            if (pitch > UINT32_MAX || pitch * view.height > SIZE_MAX)
                return Invalid("Cooked texture exceeds upload limits");

            auto dst = assets.handles.Own(assets.device.CreateTexture(
                {view.width, view.height, G::Format::RGBA8, "Cooked texture"}));
            if (!dst) return std::unexpected(dst.error());
            auto pixels = view.rgba8;
            std::vector<std::byte> padded;
            if (pitch != row)
            {
                padded.resize(pitch * view.height);
                for (UInt32 y = 0; y < view.height; ++y)
                    std::memcpy(padded.data() + pitch * y, view.rgba8.data() + row * y, row);
                pixels = padded;
            }
            Handles staging(assets.device);
            auto src = staging.Upload(pixels);
            if (!src) return std::unexpected(src.error());
            if (auto r = cmd.Barrier(*dst, Access::Undefined, Access::CopyDest); !r) return std::unexpected(r.error());
            if (auto r = cmd.CopyTexture(*dst, *src, UInt32(pitch), true); !r) return std::unexpected(r.error());
            if (auto r = cmd.Barrier(*dst, Access::CopyDest, Access::FragmentRead); !r) return std::unexpected(r.error());
            return dst;
        }

        struct Batch
        {
            Mesh mesh;
            G::Buffer transforms;
            UInt32 count;
        };

        struct Frame
        {
            explicit Frame(G::Device& device) : handles(device) {}
            Handles handles;
            G::Buffer upload;
            Containers::Vector<Batch> batches;

            auto Copy(G::CommandRecorder& cmd) const -> Result<void>
            {
                UInt64 offset = 0;
                for (const auto& batch : batches)
                {
                    const auto size = (UInt64(batch.count) + 1) * sizeof(Math::Matrix4F);
                    if (auto r = cmd.CopyBuffer(upload, offset, batch.transforms, 0, size); !r) return r;
                    offset += size;
                }
                return {};
            }

            auto Draw(G::CommandRecorder& cmd, const Resident& assets, G::Texture color, G::Texture depth,
                      bool preserve) const
                -> Result<void>
            {
                auto rendering = assets.rendering;
                rendering.preserve = preserve;
                if (auto r = cmd.BeginRendering(color, rendering, depth); !r) return r;
                for (const auto& [mesh, transforms, count] : batches)
                {
                    const G::Binding bindings[] = {{mesh.vertices}, {transforms}, {mesh.texture}, {}};
                    if (auto r = cmd.Bind(assets.pipeline, bindings); !r) return r;
                    if (auto r = cmd.SetIndexBuffer(mesh.indices); !r) return r;
                    if (auto r = cmd.DrawIndexed({mesh.indexCount, count, 0, 0, 0}); !r) return r;
                }
                return cmd.EndRendering();
            }
        };

        auto Finite(const Math::Matrix4F& matrix) -> bool
        {
            return std::ranges::all_of(matrix, [](F32 x) { return std::isfinite(x); });
        }

        auto Prepare(Frame& frame, const Resident& assets, const Math::Matrix4F& camera,
                     std::span<const Instance> instances) -> Result<void>
        {
            if (!Finite(camera) || instances.size() >= UINT32_MAX)
                return Invalid("Invalid view projection or instance count");
            if (instances.empty()) return {};

            // Only batch adjacent runs. This preserves painter order and keeps
            // SV_InstanceID zero-based on both D3D12 and Vulkan.
            Containers::Vector<Math::Matrix4F> matrices(instances.size() + 1);
            while (!instances.empty())
            {
                const auto id = instances.front().mesh;
                const auto* mesh = assets.meshes.GetPtr(id.value);
                if (!mesh)
                    return Invalid("Instance " + std::to_string(instances.front().id) +
                                   " references unloaded mesh " + std::to_string(id.value));
                matrices.PushBack(camera);
                UInt32 count = 0;
                do
                {
                    auto model = Math::ToMatrix4(instances.front().transform);
                    if (!Finite(model)) return Invalid("Non-finite instance transform");
                    // Affine transforms have an implicit last row (0,0,0,1).
                    // Store the four material parameters there at no extra stride.
                    const auto& m = instances.front().material;
                    const F32 tint[]{m.red, m.green, m.blue, m.opacity};
                    if (!std::ranges::all_of(tint, [](F32 v) { return v >= 0 && v <= 1; }))
                        return Invalid("Instance " + std::to_string(instances.front().id) +
                                       " has a material component outside [0,1]");
                    std::ranges::copy(tint, model.Data() + 12);
                    matrices.PushBack(model);
                    ++count;
                    instances = instances.subspan(1);
                } while (!instances.empty() && instances.front().mesh == id);

                const auto bytes = (UInt64(count) + 1) * sizeof(Math::Matrix4F);
                auto dst = frame.handles.Own(assets.device.CreateBuffer({bytes, G::Memory::Device, "Draw transforms"}));
                if (!dst) return std::unexpected(dst.error());
                frame.batches.PushBack({*mesh, *dst, count});
            }
            auto upload = frame.handles.Upload(std::as_bytes(std::span(matrices.data(), matrices.Size())));
            if (!upload) return std::unexpected(upload.error());
            frame.upload = *upload;
            return {};
        }

        class CookedPipeline final : public Pipeline
        {
        public:
            explicit CookedPipeline(std::shared_ptr<const Resident> assets) : m_assets(std::move(assets)) {}

            auto AddViews(RG::Graph& graph, std::span<const View> views) const -> Result<Workload> override
            {
                if (views.empty()) return Invalid("Expected at least one view");
                const auto& limits = m_assets->device.Info();
                Workload result{views.size()};
                std::vector<std::shared_ptr<Frame>> frames;
                frames.reserve(views.size());
                // Validate and snapshot the whole family before appending any pass.
                for (const auto& view : views)
                {
                    const auto& t = view.target;
                    if (t.color == G::Texture{} || !t.width || !t.height)
                        return Invalid("Missing color target or extent");
                    if ((limits.maxTextureWidth && t.width > limits.maxTextureWidth) ||
                        (limits.maxTextureHeight && t.height > limits.maxTextureHeight))
                        return Invalid("View exceeds device texture extent limits");
                    if (t.format && *t.format != m_assets->format)
                        return Invalid("View format differs from the pipeline");
                    if (!t.color.device)
                    {
                        const auto desc = graph.Describe(t.color);
                        if (!desc || desc->format != m_assets->format ||
                            desc->width != t.width || desc->height != t.height)
                            return Invalid("Graph color target disagrees with view extent or format");
                    }
                    auto& frame = *frames.emplace_back(std::make_shared<Frame>(m_assets->device));
                    if (auto r = Prepare(frame, *m_assets, view.viewProjection, view.instances); !r)
                        return std::unexpected(r.error());
                    result.instances += view.instances.size();
                    result.draws += frame.batches.Size();
                }
                result.uploadBytes = (result.instances + result.draws) * sizeof(Math::Matrix4F);
                Containers::FlatHashMap<UInt32, bool> imported;
                for (UIntSize i = 0; i < views.size(); ++i)
                    if (auto r = Append(graph, views[i], frames[i], imported); !r)
                        return std::unexpected(r.error());
                return result;
            }

        private:
            auto Append(RG::Graph& graph, const View& view, const std::shared_ptr<Frame>& frame,
                        Containers::FlatHashMap<UInt32, bool>& imported) const -> Result<void>
            {
                const auto target = view.target;
                const auto label = view.name.empty() ? m_assets->label : std::string(view.name) + " / " + m_assets->label;

                std::vector<RG::ResourceUse> draws{{target.color, Access::ColorAttachment, target.preserve}};
                G::Texture depth{};
                if (m_assets->depth)
                {
                    auto attachment = graph.CreateTexture({target.width, target.height, G::Format::D32Float, label + " depth"});
                    if (!attachment) return std::unexpected(attachment.error());
                    depth = *attachment;
                    // Graphics loads or clears both attachments together. Clear
                    // depth first if the host supplied a color background.
                    if (target.preserve)
                    {
                        graph.Add({label + " clear depth", G::Queue::Graphics, {{depth, Access::DepthWrite}},
                            [depth, clear = m_assets->rendering.clearDepth](G::CommandRecorder& cmd,
                                                                          const RG::Resources& resources)
                            {
                                if (auto r = cmd.BeginRendering({}, {.clearDepth = clear}, resources[depth]); !r) return r;
                                return cmd.EndRendering();
                            }, false, {}});
                    }
                    draws.push_back({depth, Access::DepthWrite, target.preserve});
                }

                if (frame->batches.Size())
                {
                    if (auto r = graph.Import(frame->upload, Access::CopySource); !r) return r;
                    std::vector<RG::ResourceUse> copies{{frame->upload, Access::CopySource}};
                    Containers::FlatHashMap<UInt32, bool> used;
                    for (const auto& batch : frame->batches)
                    {
                        if (auto r = graph.Import(batch.transforms, Access::Undefined); !r) return r;
                        copies.push_back({batch.transforms, Access::CopyDest});
                        draws.push_back({batch.transforms, Access::VertexRead});
                        const RG::ResourceUse resources[] = {{batch.mesh.vertices, Access::VertexRead},
                            {batch.mesh.indices, Access::IndexRead}, {batch.mesh.texture, Access::FragmentRead}};
                        for (auto use : resources)
                        {
                            if (used.Contains(use.handle.slot)) continue;
                            used.Insert(use.handle.slot, true);
                            if (!imported.Contains(use.handle.slot))
                            {
                                if (auto r = graph.Import(use.handle, use.access); !r) return r;
                                imported.Insert(use.handle.slot, true);
                            }
                            draws.push_back(use);
                        }
                    }
                    graph.Add({label + " transforms", G::Queue::Graphics, std::move(copies),
                        [frame](G::CommandRecorder& cmd, const RG::Resources&) { return frame->Copy(cmd); }, false, {}});
                }
                graph.Add({label, G::Queue::Graphics, std::move(draws),
                    [assets = m_assets, frame, target, depth](G::CommandRecorder& cmd, const RG::Resources& resources)
                    {
                        return frame->Draw(cmd, *assets, resources[target.color], resources[depth], target.preserve);
                    }, false, {}});
                return {};
            }

            std::shared_ptr<const Resident> m_assets;
        };
    }

    auto CreateCooked(G::Device& device, G::CommandRecorder& uploads, const G::PipelineDesc& desc,
                      const G::Rendering& rendering, const Assets::PackView& pack,
                      std::span<const Assets::AssetId> meshes) -> Result<std::unique_ptr<Pipeline>>
    {
        auto assets = std::make_shared<Resident>(device);
        assets->label = desc.label;
        assets->rendering = rendering;
        assets->format = desc.colorFormat;
        assets->depth = desc.depth != G::DepthMode::Disabled;
        auto pipeline = assets->handles.Own(device.CreatePipeline(desc));
        if (!pipeline) return std::unexpected(pipeline.error());
        assets->pipeline = *pipeline;

        Containers::FlatHashMap<UInt64, G::Texture> textures;
        for (auto id : meshes)
        {
            if (assets->meshes.Contains(id.value)) continue;
            const auto view = pack.Mesh(id);
            if (!view) return Invalid("Missing cooked mesh " + std::to_string(id.value));
            auto& image = textures[view->texture.value];
            if (image == G::Texture{})
            {
                const auto texture = pack.Texture(view->texture);
                if (!texture) return Invalid("Missing cooked texture " + std::to_string(view->texture.value));
                auto uploaded = Texture(*assets, uploads, *texture);
                if (!uploaded) return std::unexpected(uploaded.error());
                image = *uploaded;
            }
            auto vertices = Geometry(*assets, uploads, view->vertices, Access::VertexRead);
            if (!vertices) return std::unexpected(vertices.error());
            auto indices = Geometry(*assets, uploads, view->indices, Access::IndexRead);
            if (!indices) return std::unexpected(indices.error());
            assets->meshes.Insert(id.value, Mesh{*vertices, *indices, image, view->indexCount});
        }
        return std::make_unique<CookedPipeline>(std::move(assets));
    }
}
