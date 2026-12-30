#include <NGIN/Renderer/Canvas.hpp>

#include <NGIN/Math/Projection.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <fstream>
#include <algorithm>
#include <cmath>

namespace NGIN::ShaderCompiler
{
    auto CanvasShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer::Canvas
{
    namespace
    {
        using namespace G;
        using ShaderCompiler::FindShader;
        using ShaderCompiler::FormatFor;
        using ShaderCompiler::ValidatePipeline;
        struct Row { float x, y, z, w; };
        struct View
        {
            Row camera, output;
            std::array<Light, 4> lights;
            Row map, surface;
        };
        static_assert(sizeof(View) == 128 && sizeof(Mark) == 20);

        auto PipelineFor(Device& device, const char* vs, const char* ps, Format format,
                         std::span<const BindingLayout> bindings, bool blend = false) -> Result<G::Pipeline>
        {
            const auto shaders = ShaderCompiler::CanvasShaders();
            const auto code = FormatFor(device.Info().api);
            const PipelineDesc desc{.vertex = FindShader(vs, code, shaders), .fragment = FindShader(ps, code, shaders),
                                    .bindings = bindings, .colorFormat = format,
                                    .premultipliedAlpha = blend, .label = ps};
            Require(ValidatePipeline(desc, device.Info().api, shaders));
            return device.CreatePipeline(desc);
        }

        auto Finish(CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }

    }

    Layers::Resources::~Resources()
    {
        for (auto handle : handles) (void)device.Destroy(handle);
    }

    void Layers::Upload(G::CommandRecorder& cmd, G::Access before, std::span<const UInt32> art)
    {
        if (art.size() != std::size_t(m_width) * m_height * Planes) throw std::invalid_argument("Invalid layer size");
        const auto src = std::as_bytes(art);
        Resources staging{m_device};
        const auto temp = staging.Own(m_device.CreateBuffer({src.size(), G::Memory::Upload, "Canvas staging"}));
        Require(m_device.Write(temp, 0, src));
        Require(cmd.Barrier(m_art, before, Access::CopyDest));
        Require(cmd.CopyTexture(m_art, temp, m_width * 4, true));
        Require(cmd.Barrier(m_art, Access::CopyDest, Access::FragmentRead));
    }

    void Layers::Paint(std::span<const UInt32> art)
    {
        auto cmd = Require(m_device.Record());
        Upload(cmd, Access::FragmentRead, art);
        Require(m_device.Submit(Require(cmd.Close())));
    }

    void Layers::Load(const Assets::PackView& pack, std::span<const Assets::AssetId> ids)
    {
        auto cmd = Require(m_device.Record());
        auto actors = Require(R::Create2D(m_device, cmd, Format::RGBA8, pack, ids));
        Require(m_device.Submit(Require(cmd.Close())));
        m_actors = std::move(actors);
    }

    Layers::Layers(Device& device, Format format, const Assets::PackView& pack,
                   std::span<const Assets::AssetId> meshes, unsigned width, unsigned height, std::span<const UInt32> art)
        : m_device(device), m_format(format), m_resources{device}, m_width(width), m_height(height)
    {
        if (!width || width % 64 || !height || width > 16384 || height > 16384 / Planes)
            throw std::invalid_argument("Invalid canvas size");
        const BindingLayout view{0, BindingType::ReadBuffer, sizeof(Row)}, texture{1, BindingType::SampledTexture};
        const std::array background{view, texture};
        const std::array light{view, texture, BindingLayout{2, BindingType::SampledTexture}};
        const std::array ink{view, BindingLayout{1, BindingType::ReadBuffer, sizeof(Mark)}};
        m_back = m_resources.Own(PipelineFor(device, "Screen.vs", "Glen.ps", Format::RGBA8, background));
        m_light = m_resources.Own(PipelineFor(device, "Screen.vs", "Light.ps", format, light));
        m_ink = m_resources.Own(PipelineFor(device, "Ink.vs", "Ink.ps", format, ink, true));
        for (auto& f : m_frames)
        {
            constexpr auto bytes = MarkCount * sizeof(Mark);
            f.upload = m_resources.Own(device.CreateBuffer({sizeof(View) + bytes, G::Memory::Upload, "Frame upload"}));
            f.view = m_resources.Own(device.CreateBuffer({sizeof(View), G::Memory::Device, "Camera and lights"}));
            f.marks = m_resources.Own(device.CreateBuffer({bytes, G::Memory::Device, "Ink"}));
        }
        m_art = m_resources.Own(device.CreateTexture({width, height * Planes, Format::RGBA8, "Canvas planes"}));
        auto cmd = Require(device.Record());
        Upload(cmd, Access::Undefined, art);
        constexpr std::array<UInt32, 9> indices{0, 1, 2, 0, 1, 2, 2, 1, 3};
        Resources staging{device};
        const auto temp = staging.Own(device.CreateBuffer({sizeof(indices), G::Memory::Upload, "Indices upload"}));
        m_indices = m_resources.Own(device.CreateBuffer({sizeof(indices), G::Memory::Device, "Corners"}));
        Require(device.Write(temp, 0, std::as_bytes(std::span(indices))));
        Require(cmd.Barrier(m_indices, Access::Undefined, Access::CopyDest));
        Require(cmd.CopyBuffer(temp, 0, m_indices, 0, sizeof(indices)));
        Require(cmd.Barrier(m_indices, Access::CopyDest, Access::IndexRead));
        Require(device.Submit(Require(cmd.Close())));
        Load(pack, meshes);
    }

    Layers::~Layers() = default;

    void Layers::Drain()
    {
        for (auto& f : m_frames)
            if (f.ready.value) Require(m_device.Wait(f.ready));
    }

    auto Layers::Record(RG::Graph& graph, R::Target target, G::Rect viewport, const Scene& scene) -> Frame&
    {
        if (!viewport.width || !viewport.height || viewport.width > target.width || viewport.height > target.height ||
            viewport.x > target.width - viewport.width || viewport.y > target.height - viewport.height ||
            scene.x < 0 || scene.y < 0 || scene.width <= 0 || scene.height <= 0 ||
            unsigned(scene.width) > m_width || unsigned(scene.height) > m_height ||
            unsigned(scene.x) > m_width - scene.width || unsigned(scene.y) > m_height - scene.height ||
            !std::isfinite(scene.scale) || scene.scale < 0 ||
            !std::isfinite(scene.centerX) || !std::isfinite(scene.centerY))
            throw std::invalid_argument("Invalid canvas viewport");
        auto& frame = m_frames[m_index++ % m_frames.size()];
        if (frame.ready.value) Require(m_device.Wait(frame.ready));
        const int flags = int(scene.grid) + int(scene.unshadowed) * 2 + int(scene.flatNormals) * 4;
        const float scale = scene.scale > 0 ? scene.scale :
            std::min(float(viewport.width) / scene.width, float(viewport.height) / scene.height);
        View view{{float(scene.x), float(scene.y), float(scene.width), float(scene.height)},
                  {float(target.width), float(target.height), scene.seconds, float(flags)}, scene.lights,
                  {viewport.x + viewport.width * .5f, viewport.y + viewport.height * .5f,
                   scene.scale > 0 ? scene.centerX : scene.width * .5f,
                   scene.scale > 0 ? scene.centerY : scene.height * .5f},
                  {scale, float(m_width), float(m_height), 0}};
        const auto marks = scene.marks;
        if (marks.size() > MarkCount) throw std::runtime_error("Too many ink marks");
        Require(m_device.Write(frame.upload, 0, std::as_bytes(std::span(&view, 1))));
        const auto bytes = std::as_bytes(marks);
        if (!bytes.empty()) Require(m_device.Write(frame.upload, sizeof(View), bytes));
        const auto w = UInt32(scene.width), ht = UInt32(scene.height);
        const auto color = Require(graph.CreateTexture({w, ht, Format::RGBA8, "Logical pixels"}));
        Require(graph.Import(frame.upload, Access::CopySource));
        Require(graph.Import(frame.view, frame.ready.value ? Access::VertexRead : Access::Undefined));
        Require(graph.Import(frame.marks, frame.ready.value ? Access::VertexRead : Access::Undefined));
        Require(graph.Import(m_indices, Access::IndexRead));
        Require(graph.Import(m_art, Access::FragmentRead));
        graph.Add({"Upload ink", Queue::Graphics, {{frame.upload, Access::CopySource}, {frame.view, Access::CopyDest},
                                                   {frame.marks, Access::CopyDest}},
                   [&, bytes](CommandRecorder& cmd, const RG::Resources&) {
                       if (!bytes.empty()) Require(cmd.CopyBuffer(frame.upload, sizeof(View), frame.marks, 0, bytes.size()));
                       return cmd.CopyBuffer(frame.upload, 0, frame.view, 0, sizeof(View));
                   }});
        graph.Add({"Canvas parallax", Queue::Graphics, {{m_indices, Access::IndexRead}, {m_art, Access::FragmentRead},
                                                     {frame.view, Access::VertexRead}, {color, Access::ColorAttachment}},
                   [&, color](CommandRecorder& cmd, const RG::Resources& resources) {
                       const std::array bindings{Binding{frame.view}, Binding{m_art}};
                       Require(cmd.BeginRendering(resources[color]));
                       Require(cmd.Bind(m_back, bindings));
                       Require(cmd.SetIndexBuffer(m_indices));
                       Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                       return cmd.EndRendering();
                   }});
        const auto ortho = Math::Orthographic(0.f, float(w), -float(ht), 0.f, .1f, 10.f,
                                              Math::Handedness::Right, Math::ClipDepthRange::OneToZero);
        Require(m_actors->AddPasses(graph, {color, w, ht, true}, ortho, scene.sprites));
        graph.Add({"Light and lettering", Queue::Graphics, {{frame.view, Access::VertexRead},
                  {frame.marks, Access::VertexRead}, {m_indices, Access::IndexRead}, {m_art, Access::FragmentRead},
                  {color, Access::FragmentRead}, {target.color, Access::ColorAttachment}},
                  [&, color, target, viewport, count = UInt32(marks.size())](CommandRecorder& cmd, const RG::Resources& resources) {
                      const std::array light{Binding{frame.view}, Binding{m_art}, Binding{resources[color]}};
                      const std::array ink{Binding{frame.view}, Binding{frame.marks}};
                      Require(cmd.BeginRendering(resources[target.color], {.preserve = target.preserve}));
                      Require(cmd.Scissor(viewport));
                      Require(cmd.SetIndexBuffer(m_indices));
                      Require(cmd.Bind(m_light, light));
                      Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                      if (count)
                      {
                          Require(cmd.Bind(m_ink, ink));
                          Require(cmd.DrawIndexed({6, count, 3, 0, 0}));
                      }
                      return cmd.EndRendering();
                  }, target.preserve});
        return frame;
    }

    void Layers::Present(const G::AcquiredImage& image, const Scene& scene)
    {
        if (image.desc.format != m_format) throw std::runtime_error("Swapchain format changed");
        RG::Graph graph;
        Require(graph.Import(image.texture, image.initial));
        auto& frame = Record(graph, {image.texture, image.desc.width, image.desc.height},
                             {0, 0, image.desc.width, image.desc.height}, scene);
        graph.Add({"Present", Queue::Graphics, {{image.texture, Access::Present}}, Finish, true});
        frame.ready = Require(Require(graph.Compile()).Execute(m_device)).back();
    }

    void Layers::Draw(R::Target target, G::Rect viewport, const Scene& scene)
    {
        RG::Graph graph;
        target.preserve = true;
        Require(graph.Import(target.color, Access::ColorAttachment));
        auto& frame = Record(graph, target, viewport, scene);
        frame.ready = Require(Require(graph.Compile()).Execute(m_device)).back();
    }

    auto Layers::Capture(const Scene& scene, unsigned width, unsigned height) -> Image
    {
        if (width % 64 || m_format != Format::RGBA8) throw std::runtime_error("Expected aligned RGBA8 capture");
        RG::Graph graph;
        const auto color = Require(graph.CreateTexture({width, height, m_format, "Capture"}));
        auto& frame = Record(graph, {color, width, height}, {0, 0, width, height}, scene);
        Resources readback{m_device};
        const auto dst = readback.Own(m_device.CreateBuffer({width * height * 4u, G::Memory::Readback, "Capture pixels"}));
        Require(graph.Import(dst, Access::CopyDest));
        graph.Add({"Capture", Queue::Graphics, {{color, Access::CopySource}, {dst, Access::CopyDest}},
                   [=](CommandRecorder& cmd, const RG::Resources& resources) {
                       return cmd.CopyTexture(resources[color], dst, width * 4, false);
                   }});
        graph.Add({"Read", Queue::Graphics, {{dst, Access::HostRead}}, Finish, true});
        frame.ready = Require(Require(graph.Compile()).Execute(m_device)).back();
        Require(m_device.Wait(frame.ready));
        Image result{width, height};
        result.pixels.Reserve(width * height);
        for (unsigned i = 0; i < width * height; ++i) result.pixels.PushBack(0);
        Require(m_device.Read(dst, 0, std::as_writable_bytes(std::span(result.pixels.data(), result.pixels.Size()))));
        return result;
    }

    void Image::Save(const char* path) const
    {
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << width << " " << height << "\n255\n";
        for (const auto& pixel : pixels) out.write(reinterpret_cast<const char*>(&pixel), 3);
        out.close();
        if (!out) throw std::runtime_error("Failed to write capture");
    }
}
