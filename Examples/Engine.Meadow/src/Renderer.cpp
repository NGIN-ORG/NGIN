#include "Renderer.hpp"
#include "Geometry.hpp"

#include <NGIN/Assets/Mip.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace Meadow
{
    namespace G = NGIN::Graphics;
    namespace SC = NGIN::ShaderCompiler;

    namespace
    {
        using G::Access;
        using G::Binding;
        using G::BindingLayout;
        using G::BindingType;
        using G::Format;
        using G::Memory;
        using Row = std::array<float, 4>;
        using Vec = std::array<float, 3>;
        using Chain = std::vector<G::Texture>;

        template <class T> auto Check(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error("Meadow: " + result.error().message);
            return std::move(result).value();
        }

        // Every allocation is owned immediately, including partially prepared
        // replacement scenes. Device retirement keeps command-list pins alive.
        struct Storage
        {
            G::Device& device;
            std::vector<G::ResourceHandle> handles;

            explicit Storage(G::Device& gpu) : device(gpu) {}
            Storage(const Storage&) = delete;
            auto operator=(const Storage&) -> Storage& = delete;
            ~Storage()
            {
                for (auto h : handles)
                    (void)device.Destroy(h);
            }

            template <class T> auto Keep(G::Result<T> result) -> T
            {
                auto h = Check(std::move(result));
                handles.push_back(h);
                return h;
            }

            auto Upload(G::CommandRecorder& cmd, std::span<const std::byte> bytes, Access access, const char* name)
                -> G::Buffer
            {
                Storage temporary(device);
                auto from = temporary.Keep(device.CreateBuffer({bytes.size(), Memory::Upload, name}));
                auto to = Keep(device.CreateBuffer({bytes.size(), Memory::Device, name}));
                Check(device.Write(from, 0, bytes));
                Check(cmd.Barrier(to, Access::Undefined, Access::CopyDest));
                Check(cmd.CopyBuffer(from, 0, to, 0, bytes.size()));
                Check(cmd.Barrier(to, Access::CopyDest, access));
                return to;
            }
        };

        // Preserve the leaf mask's approximate area as the atlas minifies.
        // Match the threshold used by both the shadow and colour passes.
        void RestoreCoverage(NGIN::Assets::Mip& mip, float target)
        {
            std::array<unsigned, 256> histogram{};
            for (std::size_t i = 3; i < mip.rgba8.size(); i += 4)
                ++histogram[std::to_integer<unsigned>(mip.rgba8[i])];
            const unsigned count = unsigned(std::round(target * mip.width * mip.height));
            unsigned above = 0, cutoff = 255;
            while (cutoff > 1 && above + histogram[cutoff] < count)
                above += histogram[cutoff--];
            const float scale = std::clamp(110.f / cutoff, 0.75f, 1.8f);
            for (std::size_t i = 3; i < mip.rgba8.size(); i += 4)
                mip.rgba8[i] =
                    std::byte(std::min(255u, unsigned(scale * std::to_integer<unsigned>(mip.rgba8[i]) + 0.5f)));
        }

        auto Texture(Storage& arena, G::CommandRecorder& cmd, std::span<const unsigned char> pixels, bool normal,
                     bool alpha) -> Chain
        {
            using namespace NGIN::Assets;
            constexpr unsigned side = 512;
            if (pixels.size() != side * side * 4)
                throw std::runtime_error("Meadow requires a 512 x 512 RGBA8 map");
            auto& gpu = arena.device;
            const auto levels = Check(gpu.CreateTextureSet({side, side, Format::RGBA8, "Meadow surface"}, 10));
            arena.handles.insert(arena.handles.end(), levels.begin(), levels.end());
            auto bytes = std::as_bytes(pixels);
            Mip mip{side, side, {bytes.begin(), bytes.end()}};
            unsigned covered = 0;
            if (!normal)
            {
                static const auto linear = [] {
                    std::array<std::byte, 256> result{};
                    for (int i = 0; i < 256; ++i)
                    {
                        const double c = i / 255.;
                        const double value = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
                        result[i] = std::byte(std::lround(255 * value));
                    }
                    return result;
                }();
                for (unsigned i = 0; i < pixels.size(); i += 4)
                {
                    for (unsigned j = 0; j < 3; ++j)
                        mip.rgba8[i + j] = linear[pixels[i + j]];
                    covered += pixels[i + 3] >= 110;
                }
            }

            for (auto texture : levels)
            {
                const auto pitch = (mip.width * 4 + 255) & ~255u;
                Storage scratch(gpu);
                const auto upload =
                    scratch.Keep(gpu.CreateBuffer({pitch * mip.height, Memory::Upload, "Surface upload"}));
                if (pitch == mip.width * 4)
                    Check(gpu.Write(upload, 0, mip.rgba8));
                else
                    for (unsigned y = 0; y < mip.height; ++y)
                        Check(gpu.Write(upload, y * pitch,
                                        std::span(mip.rgba8).subspan(y * mip.width * 4, mip.width * 4)));
                Check(cmd.Barrier(texture, Access::Undefined, Access::CopyDest));
                Check(cmd.CopyTexture(texture, upload, pitch, true));
                Check(cmd.Barrier(texture, Access::CopyDest, Access::FragmentRead));
                if (mip.width == 1)
                    break;
                auto next = Downsample(mip.View(), normal ? TextureRole::Normal : TextureRole::BaseColor);
                if (!next)
                    throw std::runtime_error(std::string(next.error()));
                mip = std::move(*next);
                if (alpha && covered)
                    RestoreCoverage(mip, float(covered) / (side * side));
            }
            return levels;
        }

        auto Unit(Vec v) -> Vec
        {
            float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (!(length > 1.e-7f))
                throw std::runtime_error("Degenerate Meadow view direction");
            for (float& x : v)
                x /= length;
            return v;
        }

        auto Dot(Vec a, Row b) -> float
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        struct Camera
        {
            Row eye, forward, right, up, region, resolution;
        };

        auto MakeCamera(const Frame& frame, G::Rect area, G::TextureDesc target) -> Camera
        {
            if (!(frame.tanHalfFov > 0) || !std::isfinite(frame.tanHalfFov))
                throw std::runtime_error("Invalid Meadow vertical field of view");
            const auto f = Unit(frame.forward);
            const auto r = std::abs(f[1]) > 0.999999f ? Vec{1, 0, 0} : Unit({-f[2], 0, f[0]});
            const auto u = Unit({-r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1]});
            const auto sx = float(area.width) / target.width, sy = float(area.height) / target.height;
            return {{frame.eye[0], frame.eye[1], frame.eye[2], frame.seconds},
                    {f[0], f[1], f[2], frame.tanHalfFov},
                    {r[0], r[1], r[2], float(area.width) / area.height},
                    {u[0], u[1], u[2], float(frame.debug)},
                    {sx, sy, 2.f * area.x / target.width + sx - 1, 1 - 2.f * area.y / target.height - sy},
                    {float(area.width), float(area.height), 0, 0}};
        }

        struct Instance
        {
            std::array<Row, 3> rows;
            Row tint, surface, emissionMetal;
        };
        static_assert(sizeof(Instance) == 96 && sizeof(Camera) == 96 && sizeof(Vertex) == 48);

        struct Mesh
        {
            unsigned id, count;
            G::Buffer vertices, indices;
            Chain color, normal;
            Vec center{}, half{};
        };

        struct Scene
        {
            Storage arena;
            std::vector<Mesh> meshes;
            G::Buffer fullscreen;

            explicit Scene(G::Device& gpu, const Geometry& geometry) : arena(gpu)
            {
                auto cmd = Check(gpu.Record(G::Queue::Graphics, "Meadow geometry and material maps"));
                constexpr std::array<unsigned, 3> triangle{0, 1, 2};
                fullscreen =
                    arena.Upload(cmd, std::as_bytes(std::span(triangle)), Access::IndexRead, "Fullscreen triangle");
                std::vector<unsigned char> flat(512 * 512 * 4, 255);
                const auto white = Texture(arena, cmd, flat, false, false);
                for (std::size_t i = 0; i < flat.size(); i += 4)
                    flat[i] = flat[i + 1] = 128;
                const auto neutral = Texture(arena, cmd, flat, true, false);
                for (const auto& model : geometry.models)
                {
                    if (model.vertices.empty() || model.indices.empty() || model.indices.size() % 3 ||
                        model.indices.size() > UINT32_MAX || std::ranges::any_of(model.indices, [&](unsigned index) {
                            return index >= model.vertices.size();
                        }))
                        throw std::runtime_error("Invalid Meadow triangle mesh " + std::to_string(model.id));
                    Mesh mesh{model.id, unsigned(model.indices.size())};
                    mesh.vertices = arena.Upload(cmd, std::as_bytes(std::span(model.vertices)), Access::VertexRead,
                                                 "Meadow vertices");
                    mesh.indices =
                        arena.Upload(cmd, std::as_bytes(std::span(model.indices)), Access::IndexRead, "Meadow indices");
                    const bool cutout = model.id == 102 || model.id == 104 || model.id == 114;
                    mesh.color = model.albedo.empty() ? white : Texture(arena, cmd, model.albedo, false, cutout);
                    mesh.normal = model.normal.empty() ? neutral : Texture(arena, cmd, model.normal, true, false);

                    Vec low{}, high{};
                    low.fill(std::numeric_limits<float>::max());
                    high.fill(std::numeric_limits<float>::lowest());
                    for (const auto& v : model.vertices)
                    {
                        const Vec p{v.x, v.y, v.z};
                        for (unsigned i = 0; i < 3; ++i)
                        {
                            low[i] = std::min(low[i], p[i]);
                            high[i] = std::max(high[i], p[i]);
                        }
                    }
                    for (unsigned i = 0; i < 3; ++i)
                    {
                        mesh.center[i] = (high[i] + low[i]) * .5f;
                        mesh.half[i] = (high[i] - low[i]) * .5f;
                    }
                    meshes.push_back(std::move(mesh));
                }
                Check(gpu.Wait(Check(gpu.Submit(Check(cmd.Close())))));
            }
        };

        struct Dynamic
        {
            G::Buffer upload{}, gpu{};
            std::size_t capacity{};

            void Update(Storage& arena, G::CommandRecorder& cmd, std::span<const std::byte> bytes)
            {
                Access before = Access::VertexRead;
                if (bytes.size() > capacity)
                {
                    // Grow in full buffer elements. The ring slot was waited
                    // before reuse, so only the newest allocation is required.
                    capacity = std::bit_ceil(bytes.size() / sizeof(Row)) * sizeof(Row);
                    capacity = (capacity + sizeof(Instance) - 1) / sizeof(Instance) * sizeof(Instance);
                    upload = arena.Keep(arena.device.CreateBuffer({capacity, Memory::Upload, "Meadow frame upload"}));
                    gpu = arena.Keep(arena.device.CreateBuffer({capacity, Memory::Device, "Meadow frame data"}));
                    before = Access::Undefined;
                }
                Check(arena.device.Write(upload, 0, bytes));
                Check(cmd.Barrier(gpu, before, Access::CopyDest));
                Check(cmd.CopyBuffer(upload, 0, gpu, 0, bytes.size()));
                Check(cmd.Barrier(gpu, Access::CopyDest, Access::VertexRead));
            }
        };

        struct Batches
        {
            struct Group
            {
                Dynamic poses;
                std::vector<Instance> items;
            };
            Group visible, casters;

            // Cull shadow and eye batches independently. Include offscreen
            // trees that project onto the path, plus wind displacement.
            void Prepare(const Frame& frame, const Camera& camera, const Mesh& mesh)
            {
                visible.items.clear();
                casters.items.clear();
                NGIN::Assets::MaterialParameters surface;
                if (frame.pack)
                    if (const auto asset = frame.pack->Mesh({mesh.id}))
                        surface = asset->material.parameters;
                const bool leaf = mesh.id == 102 || mesh.id == 104 || mesh.id == 114;
                const float cutoff = surface.cutoff > 0 ? surface.cutoff : leaf ? .43f : .001f;
                const float vertical = camera.forward[3], horizontal = vertical * camera.right[3];
                const float edgeX = std::sqrt(1 + horizontal * horizontal);
                const float edgeY = std::sqrt(1 + vertical * vertical);
                for (const auto& source : frame.snapshot.objects)
                {
                    if (source.mesh.value != mesh.id)
                        continue;
                    Instance pose{};
                    for (int i = 0; i < 4; ++i)
                        pose.tint[i] = source.tint.channels[i] * surface.baseColor[i];
                    if (pose.tint[3] < cutoff)
                        continue;
                    pose.surface = {float(mesh.id), surface.roughness, surface.normalScale, cutoff};
                    pose.emissionMetal = {surface.emission[0], surface.emission[1], surface.emission[2],
                                          surface.metallic};
                    Vec center{}, relative{};
                    float radius2 = 0;
                    for (int i = 0; i < 3; ++i)
                    {
                        auto& row = pose.rows[i];
                        float extent = 0;
                        for (int j = 0; j < 4; ++j)
                            row[j] = float(source.current(i, j));
                        for (int j = 0; j < 3; ++j)
                            extent += std::abs(row[j]) * mesh.half[j];
                        center[i] = Dot(mesh.center, row) + row[3];
                        relative[i] = center[i] - camera.eye[i];
                        radius2 += extent * extent;
                    }
                    const float radius = std::sqrt(radius2) + .25f;
                    const float z = Dot(relative, camera.forward);
                    if (z + radius > 0 && std::abs(Dot(relative, camera.right)) <= horizontal * z + radius * edgeX &&
                        std::abs(Dot(relative, camera.up)) <= vertical * z + radius * edgeY)
                        visible.items.push_back(pose);

                    // A sphere enclosing the 46x46x96 metre orthographic light volume.
                    const float reach = 58 + radius;
                    if (center[0] * center[0] + center[1] * center[1] + center[2] * center[2] <= reach * reach)
                        casters.items.push_back(pose);
                }
            }
        };

        struct Slot
        {
            Storage arena;
            std::vector<Batches> batches;
            Dynamic camera;
            G::QueuePoint last{};

            Slot(G::Device& device, std::size_t count) : arena(device), batches(count) {}

            void Prepare(G::CommandRecorder& cmd, const Frame& frame, const Camera& packet, const Scene& scene)
            {
                camera.Update(arena, cmd, std::as_bytes(std::span(&packet, 1)));
                for (std::size_t i = 0; i < batches.size(); ++i)
                {
                    auto& batch = batches[i];
                    batch.Prepare(frame, packet, scene.meshes[i]);
                    for (auto* set : {&batch.visible, &batch.casters})
                        if (!set->items.empty())
                            set->poses.Update(arena, cmd, std::as_bytes(std::span(set->items)));
                }
            }
        };

        struct Targets
        {
            Storage arena;
            unsigned width, height;
            G::Texture depth, hdr, shadow;
            Access initial{Access::Undefined};

            Targets(G::Device& device, unsigned w, unsigned h, unsigned side) : arena(device), width(w), height(h)
            {
                depth = arena.Keep(device.CreateTexture({w, h, Format::D32Float, "Meadow reverse depth"}));
                hdr = arena.Keep(device.CreateTexture({w, h, Format::RGBA16Float, "Meadow radiance"}));
                shadow = arena.Keep(device.CreateTexture({side, side, Format::D32Float, "Meadow directional depth"}));
            }
        };

        constexpr BindingLayout View{0, BindingType::ReadBuffer, sizeof(Camera)};
        constexpr BindingLayout Color{3, BindingType::SampledTexture};
        constexpr std::array CastBindings{View, BindingLayout{1, BindingType::ReadBuffer, sizeof(Vertex)},
                                          BindingLayout{2, BindingType::ReadBuffer, sizeof(Instance)}, Color,
                                          BindingLayout{4, BindingType::Sampler}};
        constexpr std::array LitBindings{View,
                                         CastBindings[1],
                                         CastBindings[2],
                                         Color,
                                         CastBindings[4],
                                         BindingLayout{5, BindingType::SampledTexture},
                                         BindingLayout{6, BindingType::SampledTexture}};
        constexpr std::array ResolveBindings{
            View, BindingLayout{1, BindingType::SampledTexture}, BindingLayout{2, BindingType::Sampler},
            BindingLayout{3, BindingType::SampledTexture}, BindingLayout{4, BindingType::SampledTexture}};
    } // namespace

    struct Renderer::Impl
    {
        G::Device& device;
        unsigned side, scale, next{};
        Storage arena;
        G::Pipeline lit, sky, shade;
        std::array<G::Pipeline, 2> resolve{};
        std::array<std::unique_ptr<Slot>, 3> slots;
        std::unique_ptr<Scene> scene;
        std::unique_ptr<Targets> targets;

        auto Create(G::PipelineDesc desc) -> G::Pipeline
        {
            Check(SC::ValidatePipeline(desc, device.Info().api));
            return arena.Keep(device.CreatePipeline(desc));
        }

        auto Shader(std::string_view name) const -> std::span<const std::byte>
        {
            const auto code = SC::FindShader(name, SC::FormatFor(device.Info().api));
            if (code.empty())
                throw std::runtime_error("Missing Meadow shader " + std::string(name));
            return code;
        }

        Impl(G::Device& gpu, unsigned shadowSize, bool supersample)
            : device(gpu), side(shadowSize), scale(supersample ? 2 : 1), arena(gpu)
        {
            if (!side)
                throw std::runtime_error("Meadow shadow extent must be positive");
            shade = Create({.vertex = Shader("Shade.vs"),
                            .fragment = Shader("Shade.ps"),
                            .bindings = CastBindings,
                            .colorFormat = Format::NoColor,
                            .label = "Meadow canopy shadow",
                            .depth = G::DepthMode::LessEqual,
                            .maskedDepth = true});
            lit = Create({.vertex = Shader("Meadow.vs"),
                          .fragment = Shader("Meadow.ps"),
                          .bindings = LitBindings,
                          .colorFormat = Format::RGBA16Float,
                          .label = "Meadow daylight",
                          .depth = G::DepthMode::GreaterEqual});
            sky = Create({.vertex = Shader("Atmosphere.vs"),
                          .fragment = Shader("Atmosphere.ps"),
                          .bindings = std::span(&View, 1),
                          .colorFormat = Format::RGBA16Float,
                          .label = "Meadow horizon",
                          .depth = G::DepthMode::GreaterEqual});
        }

        auto Finish(Format format) -> G::Pipeline
        {
            if (format != Format::RGBA8 && format != Format::BGRA8)
                throw std::runtime_error("Meadow output requires an SDR 8-bit surface");
            auto& pipeline = resolve[format == Format::RGBA8 ? 0 : 1];
            if (!pipeline.device)
                pipeline = Create({.vertex = Shader("Finish.vs"),
                                   .fragment = Shader("Finish.ps"),
                                   .bindings = ResolveBindings,
                                   .colorFormat = format,
                                   .label = "Meadow contact and display"});
            return pipeline;
        }

        void Draw(G::CommandRecorder& cmd, const Slot& slot, bool casting)
        {
            const Binding repeat{.filter = G::Filter::Linear,
                                 .sampling = {std::min(4u, std::max(1u, device.Info().maxAnisotropy)), true}};
            for (std::size_t i = 0; i < scene->meshes.size(); ++i)
            {
                const auto& mesh = scene->meshes[i];
                const auto& set = casting ? slot.batches[i].casters : slot.batches[i].visible;
                if (set.items.empty())
                    continue;
                const std::array resources{Binding{slot.camera.gpu},
                                           Binding{mesh.vertices},
                                           Binding{set.poses.gpu},
                                           Binding{.mipChain = mesh.color},
                                           repeat,
                                           Binding{.mipChain = mesh.normal},
                                           Binding{targets->shadow}};
                const auto count = casting ? CastBindings.size() : LitBindings.size();
                Check(cmd.Bind(casting ? shade : lit, std::span(resources).first(count)));
                Check(cmd.SetIndexBuffer(mesh.indices));
                Check(cmd.DrawIndexed({mesh.count, unsigned(set.items.size()), 0, 0, 0}));
            }
        }

        void Render(const Frame& frame, const G::AcquiredImage& output, G::Rect region, Access final,
                    G::Buffer readback = {}, unsigned pitch = 0)
        {
            if (!scene)
                throw std::runtime_error("Load Meadow geometry first");
            const auto& desc = output.desc;
            if (!region.width || !region.height || region.width > desc.width || region.height > desc.height ||
                region.x > desc.width - region.width || region.y > desc.height - region.height)
                throw std::runtime_error("Invalid Meadow viewport");

            if (region.width > 8192 / scale || region.height > 8192 / scale)
                throw std::runtime_error("Internal Meadow render extent exceeds 8192 pixels");
            auto camera = MakeCamera(frame, region, desc);
            camera.resolution[2] = float(scale);
            const auto finish = Finish(desc.format);
            const auto width = region.width * scale, height = region.height * scale;
            if (!targets || width != targets->width || height != targets->height)
                targets = std::make_unique<Targets>(device, width, height, side);
            auto& target = *targets;
            auto& slot = *slots[next];
            if (slot.last.value)
                Check(device.Wait(slot.last));
            Check(device.Collect());

            auto cmd = Check(device.Record(G::Queue::Graphics, "Meadow sun, foliage and atmosphere"));
            slot.Prepare(cmd, frame, camera, *scene);
            Check(cmd.Barrier(target.shadow, target.initial, Access::DepthWrite));
            Check(cmd.BeginRendering({}, {}, target.shadow));
            Draw(cmd, slot, true);
            Check(cmd.EndRendering());
            Check(cmd.Barrier(target.shadow, Access::DepthWrite, Access::FragmentRead));

            Check(cmd.Barrier(target.depth, target.initial, Access::DepthWrite));
            Check(cmd.Barrier(target.hdr, target.initial, Access::ColorAttachment));
            Check(cmd.BeginRendering(target.hdr, {.clearDepth = 0.f}, target.depth));
            Draw(cmd, slot, false);
            Check(cmd.Bind(sky, std::array{Binding{slot.camera.gpu}}));
            Check(cmd.SetIndexBuffer(scene->fullscreen));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            Check(cmd.Barrier(target.depth, Access::DepthWrite, Access::FragmentRead));
            Check(cmd.Barrier(target.hdr, Access::ColorAttachment, Access::FragmentRead));

            const bool preview = final == Access::ColorAttachment;
            if (output.initial != Access::ColorAttachment)
                Check(cmd.Barrier(output.texture, output.initial, Access::ColorAttachment));
            Check(cmd.BeginRendering(output.texture, {.preserve = preview}));
            if (preview)
                Check(cmd.Scissor(region));
            const std::array resources{Binding{slot.camera.gpu}, Binding{target.hdr},
                                       Binding{.filter = G::Filter::Linear}, Binding{target.depth},
                                       Binding{target.shadow}};
            Check(cmd.Bind(finish, resources));
            Check(cmd.SetIndexBuffer(scene->fullscreen));
            Check(cmd.DrawIndexed({3, 1, 0, 0, 0}));
            Check(cmd.EndRendering());
            if (!preview)
                Check(cmd.Barrier(output.texture, Access::ColorAttachment, final));
            if (readback.device)
            {
                Check(cmd.CopyTexture(output.texture, readback, pitch, false));
                Check(cmd.Barrier(readback, Access::CopyDest, Access::HostRead));
            }
            slot.last = Check(device.Submit(Check(cmd.Close())));
            target.initial = Access::FragmentRead;
            next = (next + 1) % slots.size();
        }
    };

    Renderer::Renderer(G::Device& device, unsigned shadowSize, bool supersample)
        : m_impl(std::make_unique<Impl>(device, shadowSize, supersample))
    {
    }
    Renderer::~Renderer() = default;

    void Renderer::Drain()
    {
        for (auto& slot : m_impl->slots)
            if (slot && slot->last.value)
                Check(m_impl->device.Wait(slot->last));
        Check(m_impl->device.Collect());
    }

    void Renderer::Load(const Geometry& data)
    {
        auto& r = *m_impl;
        auto replacement = std::make_unique<Scene>(r.device, data);
        decltype(r.slots) slots;
        for (auto& slot : slots)
            slot = std::make_unique<Slot>(r.device, replacement->meshes.size());
        Drain();
        r.scene = std::move(replacement);
        r.slots = std::move(slots);
    }

    void Renderer::Present(const Frame& frame, const G::AcquiredImage& image)
    {
        m_impl->Render(frame, image, {0, 0, image.desc.width, image.desc.height}, Access::Present);
    }

    void Renderer::Preview(const Frame& frame, const G::AcquiredImage& image, G::Rect region)
    {
        m_impl->Render(frame, image, region, Access::ColorAttachment);
    }

    auto Renderer::Capture(const Frame& frame, unsigned width, unsigned height) -> Image
    {
        auto& gpu = m_impl->device;
        Storage temporary(gpu);
        G::TextureDesc desc{width, height, Format::RGBA8, "Meadow capture"};
        auto image = temporary.Keep(gpu.CreateTexture(desc));
        const auto pitch = (width * 4 + 255) & ~255u;
        auto pixels =
            temporary.Keep(gpu.CreateBuffer({std::uint64_t(pitch) * height, Memory::Readback, "Meadow readback"}));
        m_impl->Render(frame, {image, desc, Access::Undefined}, {0, 0, width, height}, Access::CopySource, pixels,
                       pitch);
        Drain();
        Image result{width, height, {}};
        result.rgba.resize(std::size_t(width) * height * 4);
        auto bytes = std::as_writable_bytes(std::span(result.rgba));
        if (pitch == width * 4)
            Check(gpu.Read(pixels, 0, bytes));
        else
            for (unsigned y = 0; y < height; ++y)
                Check(gpu.Read(pixels, std::uint64_t(y) * pitch, bytes.subspan(std::size_t(y) * width * 4, width * 4)));
        return result;
    }
} // namespace Meadow
