#include <NGIN/Renderer/Meshlet.hpp>
#include <NGIN/Renderer/Detail/Upload.hpp>
#include <NGIN/Assets/Meshlets.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <array>
#include <cmath>

namespace NGIN::ShaderCompiler
{
    auto RendererThreeDShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer
{
    namespace
    {
        namespace G = Graphics;
        namespace RG = RenderGraph;
        namespace SC = ShaderCompiler;
        using G::Access;
        using G::Binding;
        using G::BindingLayout;
        using G::BindingType;
        using G::Buffer;
        using G::CommandRecorder;
        using G::Queue;
        using G::Result;
        using Containers::Vector;
        using Detail::Handles;

        auto Invalid(std::string message)
        {
            return std::unexpected(G::Error{G::ErrorCode::InvalidArgument, std::move(message)});
        }

        struct Camera
        {
            Math::Matrix4F projection, cullingProjection;
            F32 width, height, errorPixels, hysteresis;
            UInt32 instances, patches, levels, flags;
            UInt32 capacity, padding[3]{};
        };
        struct Object
        {
            Math::AffineMatrix3F world;
            Material material;
            UInt32 low, high, padding[2]{};
        };
        struct Bounds
        {
            Math::Vector3F minimum;
            UInt32 firstLevel;
            Math::Vector3F maximum;
            UInt32 levelCount;
        };
        struct Level
        {
            UInt32 firstIndex, indexCount, detail;
            F32 error;
        };
        struct Reference { UInt32 vertex, level, detail; };
        struct Decision { UInt32 low, high, level, state; };
        static_assert(sizeof(Camera) == 176 && sizeof(Object) == 80 && sizeof(Bounds) == 32 &&
                      sizeof(Level) == 16 && sizeof(Reference) == 12 && sizeof(Decision) == 16);

        template<class T>
        auto Bytes(const Vector<T>& v) { return std::as_bytes(std::span(v.data(), v.Size())); }

        struct Resident
        {
            explicit Resident(G::Device& device) : handles(device) {}
            Handles handles;
            Assets::AssetId mesh;
            G::Format format;
            UInt32 patches, levels, capacity;
            Buffer vertices, indices, bounds, ranges, remap, history;
            G::Texture texture;
            G::Pipeline select, compact, draw, overdraw;

            auto Programs() -> Result<void>
            {
                auto& device = handles.Device();
                const auto bundle = SC::RendererThreeDShaders();
                const auto code = SC::FormatFor(device.Info().api);
                const auto shader = [&](const char* name) { return SC::FindShader(name, code, bundle); };
                const auto install = [&](G::Pipeline& out, const G::PipelineDesc& desc) -> Result<void> {
                    if (auto r = SC::ValidatePipeline(desc, device.Info().api, bundle); !r) return r;
                    auto p = handles.Own(device.CreatePipeline(desc));
                    if (!p) return std::unexpected(p.error());
                    out = *p;
                    return {};
                };
                constexpr auto read = BindingType::ReadBuffer, write = BindingType::WriteBuffer;
                constexpr BindingLayout choose[]{{0,read,sizeof(Camera)}, {1,read,sizeof(Object)}, {2,read,sizeof(Bounds)},
                                                 {3,read,sizeof(Level)}, {4,write,sizeof(Decision)}, {5,write,4}, {6,write,4}};
                constexpr BindingLayout emit[]{{0,read,sizeof(Camera)}, {1,read,sizeof(Level)}, {2,read,4},
                                               {3,write,4}, {4,write,4}};
                constexpr BindingLayout shade[]{{0,read,20}, {1,read,sizeof(Camera)}, {2,BindingType::SampledTexture},
                                                {3,BindingType::Sampler}, {4,read,sizeof(Object)},
                                                {5,read,sizeof(Reference)}, {6,read,4}};
                if (auto r = install(select, {.compute = shader("Select.cs"), .bindings = choose,
                                              .label = "Select meshlets"}); !r) return r;
                if (auto r = install(compact, {.compute = shader("Compact.cs"), .bindings = emit,
                                               .label = "Compact meshlets"}); !r) return r;
                if (auto r = install(overdraw, {.vertex = shader("Meshlet.vs"), .fragment = shader("Overdraw.ps"),
                                                .bindings = shade, .colorFormat = format, .premultipliedAlpha = true,
                                                .label = "Meshlet overdraw"}); !r) return r;
                return install(draw, {.vertex = shader("Meshlet.vs"), .fragment = shader("ThreeD.ps"),
                                      .bindings = shade, .colorFormat = format, .label = "Draw meshlets",
                                      .depth = G::DepthMode::GreaterEqual});
            }

            auto Upload(CommandRecorder& cmd, const Assets::PackView& pack, const Assets::MeshView& view,
                        const Assets::MeshletSet& set) -> Result<void>
            {
                const auto image = pack.Texture(view.texture);
                if (!image) return Invalid("Meshlet albedo not found");
                auto tex = Detail::Texture(handles, cmd, *image);
                if (!tex) return std::unexpected(tex.error());
                texture = *tex;
                Vector<Bounds> boxes(patches);
                Vector<Level> bins(levels);
                Vector<Reference> refs(set.vertices.Size());
                Vector<UInt32> corners(set.localIndices.Size());
                for (const auto& group : set.meshlets)
                {
                    boxes.PushBack({group.minimum, group.firstLevel, group.maximum, group.levelCount});
                    for (UInt32 i = 0; i < group.levelCount; ++i)
                    {
                        const auto bin = group.firstLevel + i;
                        const auto& level = set.levels[bin];
                        bins.PushBack({level.firstIndex, level.indexCount, i, level.error});
                        for (UInt32 v = 0; v < level.vertexCount; ++v)
                            refs.PushBack({set.vertices[level.firstVertex + v], bin, i});
                        for (UInt32 k = 0; k < level.indexCount; ++k)
                            corners.PushBack(level.firstVertex + set.localIndices[level.firstIndex + k]);
                    }
                }
                Vector<Decision> initial(patches * capacity);
                for (UInt32 i = 0; i < patches * capacity; ++i) initial.PushBack({});
                struct Item { Buffer& destination; std::span<const Byte> bytes; Access access; };
                const Item uploads[]{{vertices,view.vertices,Access::VertexRead}, {indices,Bytes(corners),Access::IndexRead},
                                     {bounds,Bytes(boxes),Access::ComputeRead}, {ranges,Bytes(bins),Access::ComputeRead},
                                     {remap,Bytes(refs),Access::VertexRead}, {history,Bytes(initial),Access::ComputeRead}};
                for (const auto& item : uploads)
                {
                    auto uploaded = Detail::Geometry(handles, cmd, item.bytes, item.access);
                    if (!uploaded) return std::unexpected(uploaded.error());
                    item.destination = *uploaded;
                }
                return {};
            }
        };

        class Readback final : public MeshletReadback
        {
        public:
            Readback(G::Device& device, UInt32 patches, UInt32 count)
                : handles(device), m_patches(patches), m_count(count) {}

            auto Read() const -> Result<MeshletReport> override
            {
                Vector<Decision> decisions(m_count);
                for (UInt32 i = 0; i < m_count; ++i) decisions.PushBack({});
                auto bytes = std::as_writable_bytes(std::span(decisions.data(), decisions.Size()));
                auto& device = handles.Device();
                if (auto r = device.Read(buffer, 0, bytes); !r) return std::unexpected(r.error());
                MeshletReport report;
                report.uploadBytes = uploadBytes;
                if (auto r = device.Read(buffer, bytes.size(), std::as_writable_bytes(std::span(&report.draws, 1))); !r)
                    return std::unexpected(r.error());
                report.choices.Reserve(m_count);
                for (UInt32 i = 0; i < m_count; ++i)
                {
                    const auto& d = decisions[i];
                    if (d.state != 1 && d.state != 2) return Invalid("Invalid meshlet decision readback");
                    report.choices.PushBack({UInt64(d.low) | (UInt64(d.high) << 32), i % m_patches, d.level, d.state == 2});
                }
                return report;
            }

            Handles handles;
            Buffer buffer;
            UInt64 uploadBytes{};

        private:
            UInt32 m_patches, m_count;
        };

        struct Frame
        {
            explicit Frame(G::Device& device) : handles(device) {}
            Handles handles;
            Buffer camera, models, counts, visible, arguments, drawCount;
            struct Copy { Buffer src, dst; UInt64 bytes; };
            std::array<Copy, 3> copies;

            auto Prepare(const Camera& view, std::span<const Instance> items, Assets::AssetId mesh) -> Result<void>
            {
                Vector<Object> objects(items.size());
                for (const auto& item : items)
                {
                    if (item.mesh != mesh) return Invalid("Meshlet instance references a different mesh");
                    const auto m = item.material;
                    const F32 values[]{m.red,m.green,m.blue,m.opacity};
                    if (!std::ranges::all_of(values, [](F32 x) { return x >= 0 && x <= 1; }) ||
                        !std::ranges::all_of(Math::ToMatrix4(item.transform), [](F32 x) { return std::isfinite(x); }))
                        return Invalid("Invalid meshlet instance transform or material");
                    objects.PushBack({item.transform, m, UInt32(item.id), UInt32(item.id >> 32)});
                }
                Vector<UInt32> zeros(view.levels);
                for (UInt32 i = 0; i < view.levels; ++i) zeros.PushBack(0);
                struct Item { Buffer& dst; UInt64 size; const char* label; };
                const Item buffers[]{
                    {camera,sizeof(view),"Meshlet camera"}, {models,Bytes(objects).size(),"Meshlet instances"},
                    {counts,Bytes(zeros).size(),"Meshlet bin counts"},
                    {visible,UInt64(view.levels) * view.instances * 4,"Meshlet visible IDs"},
                    {arguments,UInt64(view.levels) * sizeof(G::DrawIndexedArguments),"Meshlet draws"},
                    {drawCount,4,"Meshlet draw count"}};
                for (const auto& b : buffers)
                {
                    auto result = handles.Own(handles.Device().CreateBuffer({b.size, G::Memory::Device, b.label}));
                    if (!result) return std::unexpected(result.error());
                    b.dst = *result;
                }
                const std::span<const Byte> sources[]{std::as_bytes(std::span(&view, 1)), Bytes(objects), Bytes(zeros)};
                for (UIntSize i = 0; i < copies.size(); ++i)
                {
                    auto upload = handles.Upload(sources[i]);
                    if (!upload) return std::unexpected(upload.error());
                    copies[i] = {*upload, buffers[i].dst, sources[i].size()};
                }
                return {};
            }
        };

        class Meshlets final : public MeshletPipeline
        {
        public:
            explicit Meshlets(std::shared_ptr<Resident> data) : m_data(std::move(data)) {}

            auto AddPasses(RG::Graph& graph, Target target, const Math::Matrix4F& camera,
                           std::span<const Instance> items, MeshletSettings settings) const
                -> Result<std::shared_ptr<MeshletReadback>> override
            {
                const auto data = m_data;
                if (!target.width || !target.height || !target.color.generation ||
                    (target.format && *target.format != data->format))
                    return Invalid("Missing meshlet target or incompatible format");
                if (!target.color.device)
                {
                    const auto desc = graph.Describe(target.color);
                    if (!desc || desc->format != data->format || desc->width != target.width || desc->height != target.height)
                        return Invalid("Incompatible graph-local meshlet target");
                }
                if (items.empty() || items.size() > data->capacity)
                    return Invalid("Expected nonempty meshlet instances within capacity");
                if (settings.sharedDepth != G::Texture{})
                {
                    const auto desc = graph.Describe(settings.sharedDepth);
                    if (settings.overdraw || !target.preserve || !desc || desc->format != G::Format::D32Float ||
                        desc->width != target.width || desc->height != target.height)
                        return Invalid("Shared meshlet depth requires preserved color and matching graph-local D32");
                }
                const auto& culling = settings.cullingProjection ? *settings.cullingProjection : camera;
                if (!std::isfinite(settings.errorPixels) || settings.errorPixels < 0 ||
                    !(settings.hysteresis >= 0 && settings.hysteresis < 1) ||
                    !std::ranges::all_of(culling, [](F32 x) { return std::isfinite(x); }) ||
                    !std::ranges::all_of(camera, [](F32 x) { return std::isfinite(x); }))
                    return Invalid("Invalid meshlet camera, threshold or hysteresis");
                const UInt32 flags = UInt32(!settings.culling) | UInt32(settings.resetHistory) * 2 |
                                     UInt32(settings.showLevels) * 4;
                const Camera view{camera, culling, F32(target.width), F32(target.height), settings.errorPixels,
                                  settings.hysteresis, UInt32(items.size()), data->patches, data->levels, flags,
                                  data->capacity};
                auto& device = data->handles.Device();
                auto f = std::make_shared<Frame>(device);
                if (auto r = f->Prepare(view, items, data->mesh); !r) return std::unexpected(r.error());
                std::shared_ptr<Readback> debug;
                const UInt64 bytes = UInt64(view.instances) * view.patches * sizeof(Decision);
                if (settings.inspect)
                {
                    debug = std::make_shared<Readback>(device, view.patches, view.instances * view.patches);
                    debug->uploadBytes = 4;
                    for (const auto& copy : f->copies) debug->uploadBytes += copy.bytes;
                    auto dst = debug->handles.Own(device.CreateBuffer({bytes + 4, G::Memory::Readback, "Meshlet decisions"}));
                    if (!dst) return std::unexpected(dst.error());
                    debug->buffer = *dst;
                    if (auto r = graph.Import(*dst, Access::CopyDest); !r) return std::unexpected(r.error());
                }
                const G::ResourceAccess imports[]{
                    {data->vertices,Access::VertexRead}, {data->indices,Access::IndexRead}, {data->bounds,Access::ComputeRead},
                    {data->ranges,Access::ComputeRead}, {data->remap,Access::VertexRead}, {data->history,Access::ComputeRead},
                    {data->texture,Access::FragmentRead}, {f->camera,Access::Undefined}, {f->models,Access::Undefined},
                    {f->counts,Access::Undefined}, {f->visible,Access::Undefined}, {f->arguments,Access::Undefined},
                    {f->drawCount,Access::Undefined}};
                for (auto [handle, access] : imports)
                    if (auto r = graph.Import(handle, access); !r) return std::unexpected(r.error());
                std::vector<RG::ResourceUse> copies{{f->drawCount,Access::CopyDest}};
                for (const auto& copy : f->copies)
                {
                    if (auto r = graph.Import(copy.src, Access::CopySource); !r) return std::unexpected(r.error());
                    copies.push_back({copy.src,Access::CopySource});
                    copies.push_back({copy.dst,Access::CopyDest});
                }
                graph.Add({"Upload meshlet view", Queue::Graphics, std::move(copies),
                    [f](CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                        for (const auto& copy : f->copies)
                            if (auto r = cmd.CopyBuffer(copy.src, 0, copy.dst, 0, copy.bytes); !r) return r;
                        return cmd.CopyBuffer(f->copies.back().src, 0, f->drawCount, 0, 4);
                    }});
                graph.Add({"Select meshlet levels", Queue::Graphics,
                    {{f->camera,Access::ComputeRead}, {f->models,Access::ComputeRead}, {data->bounds,Access::ComputeRead},
                     {data->ranges,Access::ComputeRead}, {data->history,Access::ComputeWrite,true},
                     {f->counts,Access::ComputeWrite,true}, {f->visible,Access::ComputeWrite}},
                    [f,data](CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                        const Binding bindings[]{{f->camera}, {f->models}, {data->bounds}, {data->ranges},
                                                 {data->history}, {f->counts}, {f->visible}};
                        if (auto r = cmd.Bind(data->select, bindings); !r) return r;
                        return cmd.Dispatch((data->capacity * data->patches + 63) / 64, 1, 1);
                    }});
                graph.Add({"Compact meshlet bins", Queue::Graphics,
                    {{f->camera,Access::ComputeRead}, {data->ranges,Access::ComputeRead}, {f->counts,Access::ComputeRead},
                     {f->arguments,Access::ComputeWrite}, {f->drawCount,Access::ComputeWrite,true}},
                    [f,data](CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                        const Binding bindings[]{{f->camera},{data->ranges},{f->counts},{f->arguments},{f->drawCount}};
                        if (auto r = cmd.Bind(data->compact, bindings); !r) return r;
                        return cmd.Dispatch((data->levels + 63) / 64, 1, 1);
                    }});
                auto depth = settings.sharedDepth;
                if (!settings.overdraw && depth == G::Texture{})
                {
                    const auto attachment = graph.CreateTexture({target.width,target.height,G::Format::D32Float,"Meshlet depth"});
                    if (!attachment) return std::unexpected(attachment.error());
                    depth = *attachment;
                }
                if (!settings.overdraw && target.preserve && settings.sharedDepth == G::Texture{})
                    graph.Add({"Clear meshlet depth", Queue::Graphics, {{depth,Access::DepthWrite}},
                        [depth](CommandRecorder& cmd, const RG::Resources& resources) -> Result<void> {
                            if (auto r = cmd.BeginRendering({}, {.clearDepth = 0}, resources[depth]); !r) return r;
                            return cmd.EndRendering();
                        }});
                std::vector<RG::ResourceUse> draws{
                    {data->vertices,Access::VertexRead}, {data->indices,Access::IndexRead}, {data->remap,Access::VertexRead},
                    {f->camera,Access::VertexRead}, {f->models,Access::VertexRead}, {f->visible,Access::VertexRead},
                    {data->texture,Access::FragmentRead}, {f->arguments,Access::IndirectRead}, {f->drawCount,Access::IndirectRead},
                    {target.color,Access::ColorAttachment,target.preserve}};
                if (!settings.overdraw) draws.push_back({depth,Access::DepthWrite,target.preserve});
                graph.Add({settings.overdraw ? "Meshlet overdraw" : "Draw visible meshlets", Queue::Graphics, std::move(draws),
                    [f,data,target,depth,overdraw=settings.overdraw](CommandRecorder& cmd, const RG::Resources& resources)
                        -> Result<void> {
                        G::Rendering pass{{.61f,.79f,.88f,1.f},target.preserve,0.f};
                        if (overdraw) pass.clearColor = {.02f,.025f,.045f,1.f};
                        const Binding bindings[]{{data->vertices},{f->camera},{data->texture},{},{f->models},
                                                 {data->remap},{f->visible}};
                        if (auto r = cmd.BeginRendering(resources[target.color], pass, resources[depth]); !r) return r;
                        if (auto r = cmd.Bind(overdraw ? data->overdraw : data->draw, bindings); !r) return r;
                        if (auto r = cmd.SetIndexBuffer(data->indices); !r) return r;
                        if (auto r = cmd.DrawIndexedIndirectCount(f->arguments, f->drawCount, data->levels); !r) return r;
                        return cmd.EndRendering();
                    }});
                const auto finish = [](CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; };
                if (debug)
                {
                    graph.Add({"Read meshlet decisions", Queue::Graphics,
                        {{debug->buffer,Access::CopyDest}, {data->history,Access::CopySource}, {f->drawCount,Access::CopySource}},
                        [f,data,debug,bytes](CommandRecorder& cmd, const RG::Resources&) -> Result<void> {
                            if (auto r = cmd.CopyBuffer(data->history, 0, debug->buffer, 0, bytes); !r) return r;
                            return cmd.CopyBuffer(f->drawCount, 0, debug->buffer, bytes, 4);
                        }});
                    graph.Add({"Inspect meshlets", Queue::Graphics, {{debug->buffer,Access::HostRead}}, finish, true});
                }
                graph.Add({"Retain meshlet history", Queue::Graphics, {{data->history,Access::ComputeRead}}, finish, true});
                return debug;
            }

        private:
            std::shared_ptr<Resident> m_data;
        };
    }

    auto CreateMeshlet3D(G::Device& device, CommandRecorder& cmd, G::Format format, const Assets::PackView& pack,
                          Assets::AssetId id, UInt32 instanceCapacity, std::span<const Byte> sidecar)
        -> Result<std::unique_ptr<MeshletPipeline>>
    {
        const auto mesh = pack.Mesh(id);
        if (!mesh || !instanceCapacity) return Invalid("Expected a cooked mesh and positive instance capacity");
        auto set = sidecar.empty() ? Assets::BuildMeshlets(*mesh) : Assets::ReadMeshlets(pack, id, sidecar);
        if (!set) return Invalid(std::string(set.error()));
        const auto patches = UInt32(set->meshlets.Size()), levels = UInt32(set->levels.Size());
        // One invocation per instance/patch and per level. One indirect draw
        // per nonempty bin, and at most one visible entry per instance per bin.
        constexpr UInt32 maxThreads = 65535 * 64;
        if (levels > device.Info().maxDrawCount || levels > maxThreads ||
            UInt64(instanceCapacity) * patches > maxThreads ||
            UInt64(instanceCapacity) * levels > UINT32_MAX / 4)
            return Invalid("Meshlet dispatch, indirect draw or visible ID capacity exceeded");
        auto data = std::make_shared<Resident>(device);
        data->mesh = id;
        data->format = format;
        data->patches = patches;
        data->levels = levels;
        data->capacity = instanceCapacity;
        if (auto r = data->Programs(); !r) return std::unexpected(r.error());
        if (auto r = data->Upload(cmd, pack, *mesh, *set); !r) return std::unexpected(r.error());
        return std::make_unique<Meshlets>(std::move(data));
    }
}
