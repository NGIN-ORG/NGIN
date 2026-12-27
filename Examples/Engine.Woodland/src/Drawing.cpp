#include "Drawing.hpp"

#include <NGIN/Math/Projection.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <fstream>

namespace Moss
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
            Row camera, output, lights[4];
        };
        static_assert(sizeof(View) == 96 && sizeof(Mark) == 20);

        auto PipelineFor(Device& device, const char* vs, const char* ps, Format format,
                         std::span<const BindingLayout> bindings, bool blend = false) -> Result<G::Pipeline>
        {
            const auto code = FormatFor(device.Info().api);
            const PipelineDesc desc{.vertex = FindShader(vs, code), .fragment = FindShader(ps, code),
                                    .bindings = bindings, .colorFormat = format,
                                    .premultipliedAlpha = blend, .label = ps};
            Require(ValidatePipeline(desc, device.Info().api));
            return device.CreatePipeline(desc);
        }

        auto Finish(CommandRecorder&, const RG::Resources&) -> Result<void> { return {}; }

        auto Pose(const Runner& h, unsigned tick) -> int
        {
            if (!h.grounded && tick) return h.vy < 0 ? 6 : 7;
            if (h.vx) return 2 + h.stride / 9 % 4;
            return (tick / 60) % 2;
        }
    }

    Drawing::Resources::~Resources()
    {
        for (auto handle : handles) (void)device.Destroy(handle);
    }

    void Drawing::Upload(G::CommandRecorder& cmd, G::Access before)
    {
        const auto src = std::as_bytes(std::span(m_scenery.Pixels().data(), m_scenery.Pixels().Size()));
        Resources staging{m_device};
        const auto temp = staging.Own(m_device.CreateBuffer({src.size(), G::Memory::Upload, "Glen staging"}));
        Require(m_device.Write(temp, 0, src));
        Require(cmd.Barrier(m_art, before, Access::CopyDest));
        Require(cmd.CopyTexture(m_art, temp, Width * 4, true));
        Require(cmd.Barrier(m_art, Access::CopyDest, Access::FragmentRead));
    }

    void Drawing::Paint(const Level& level)
    {
        if (m_level == level) return;
        m_scenery.Repaint(level, m_level);
        auto cmd = Require(m_device.Record());
        Upload(cmd, Access::FragmentRead);
        Require(m_device.Submit(Require(cmd.Close())));
        m_level = level;
    }

    void Drawing::Load(const Assets::PackView& pack)
    {
        std::array<Assets::AssetId, 10> ids{};
        for (unsigned i = 0; i < ids.size(); ++i) ids[i].value = 7401 + i;
        auto cmd = Require(m_device.Record());
        auto actors = Require(R::Create2D(m_device, cmd, Format::RGBA8, pack, ids));
        Require(m_device.Submit(Require(cmd.Close())));
        m_actors = std::move(actors);
    }

    Drawing::Drawing(Device& device, Format format, const Assets::PackView& pack, const Level& level)
        : m_device(device), m_format(format), m_resources{device}, m_level(level), m_scenery(level)
    {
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
        m_art = m_resources.Own(device.CreateTexture({Width, Height * Scenery::Planes, Format::RGBA8, "Woodland planes"}));
        auto cmd = Require(device.Record());
        Upload(cmd, Access::Undefined);
        constexpr std::array<UInt32, 9> indices{0, 1, 2, 0, 1, 2, 2, 1, 3};
        Resources staging{device};
        const auto temp = staging.Own(device.CreateBuffer({sizeof(indices), G::Memory::Upload, "Indices upload"}));
        m_indices = m_resources.Own(device.CreateBuffer({sizeof(indices), G::Memory::Device, "Corners"}));
        Require(device.Write(temp, 0, std::as_bytes(std::span(indices))));
        Require(cmd.Barrier(m_indices, Access::Undefined, Access::CopyDest));
        Require(cmd.CopyBuffer(temp, 0, m_indices, 0, sizeof(indices)));
        Require(cmd.Barrier(m_indices, Access::CopyDest, Access::IndexRead));
        Require(device.Submit(Require(cmd.Close())));
        Load(pack);
    }

    Drawing::~Drawing() = default;

    void Drawing::Drain()
    {
        for (auto& f : m_frames)
            if (f.ready.value) Require(m_device.Wait(f.ready));
    }

    auto Drawing::Record(RG::Graph& graph, R::Target target, const Game& game, const Screen& screen) -> Frame&
    {
        auto& frame = m_frames[m_index++ % m_frames.size()];
        if (frame.ready.value) Require(m_device.Wait(frame.ready));
        const auto& camera = screen.camera;
        const auto& h = game.Hero();
        const auto tick = game.Time();
        const int flags = int(screen.editing) + int(screen.unshadowed) * 2 + int(screen.flatNormals) * 4;
        View view{{float(camera.x), float(camera.y), float(camera.width), float(camera.height)},
                  {float(target.width), float(target.height), float(tick) / Ticks, float(flags)}};
        m_items.Clear();
        const auto add = [&](Point p, int pose, int direction, UInt64 id) {
            if (p.x < camera.x - 32 || p.x > camera.x + camera.width + 32) return;
            m_items.PushBack({id, {7401 + UInt64(pose)}, Math::AffineMatrix3F{
                16.f * direction, 0, 0, float(p.x - camera.x), 0, 16, 0, float(camera.y - p.y), 0, 0, 1, -2}});
        };
        int next = 1;
        const auto ember = [&](Point p, unsigned index) {
            p.y += int(2 * std::sin((tick + index * 51) * .043));
            add(p, 8 + int((tick / 16 + index) % 2), 1, index + 2);
            if (p.x >= camera.x - 30 && p.x < camera.x + camera.width + 30 && next < 4)
                view.lights[next++] = {float(p.x), float(p.y), 1.f / 44, 1.24f};
        };
        if (screen.editing)
        {
            for (int j = 0; j < Rows; ++j)
                for (int i = 0; i < Columns; ++i)
                    if (m_level.Get(i,j) == '*') ember({i * Tile + 8, j * Tile + 7}, j * Columns + i);
            add(m_level.Find('P'), 0, 1, 1);
        }
        else
        {
            for (auto id : game.Embers())
            {
                const auto& item = game.Ember(id);
                if (item.lit) ember(item.position, item.index);
            }
            add(h.foot, Pose(h, tick), h.direction, 1);
            view.lights[0] = {float(h.foot.x), float(h.foot.y - 13), 1.f / 54, .69f};
        }

        if (screen.unlit)
            for (auto& light : view.lights) light = {};
        m_hud.Draw(game, m_level, screen);
        const auto& marks = m_hud.Marks();
        if (marks.Size() > MarkCount) throw std::runtime_error("Too many ink marks");
        Require(m_device.Write(frame.upload, 0, std::as_bytes(std::span(&view, 1))));
        const auto bytes = std::as_bytes(std::span(marks.data(), marks.Size()));
        if (!bytes.empty()) Require(m_device.Write(frame.upload, sizeof(View), bytes));
        const auto w = UInt32(camera.width), ht = UInt32(camera.height);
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
        graph.Add({"Glen parallax", Queue::Graphics, {{m_indices, Access::IndexRead}, {m_art, Access::FragmentRead},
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
        Require(m_actors->AddPasses(graph, {color, w, ht, true}, ortho, {m_items.data(), m_items.Size()}));
        graph.Add({"Light and lettering", Queue::Graphics, {{frame.view, Access::VertexRead},
                  {frame.marks, Access::VertexRead}, {m_indices, Access::IndexRead}, {m_art, Access::FragmentRead},
                  {color, Access::FragmentRead}, {target.color, Access::ColorAttachment}},
                  [&, color, target, count = UInt32(marks.Size())](CommandRecorder& cmd, const RG::Resources& resources) {
                      const std::array light{Binding{frame.view}, Binding{m_art}, Binding{resources[color]}};
                      const std::array ink{Binding{frame.view}, Binding{frame.marks}};
                      Require(cmd.BeginRendering(resources[target.color]));
                      Require(cmd.SetIndexBuffer(m_indices));
                      Require(cmd.Bind(m_light, light));
                      Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                      if (count)
                      {
                          Require(cmd.Bind(m_ink, ink));
                          Require(cmd.DrawIndexed({6, count, 3, 0, 0}));
                      }
                      return cmd.EndRendering();
                  }});
        return frame;
    }

    void Drawing::Present(const G::AcquiredImage& image, const Game& game, const Screen& screen)
    {
        if (image.desc.format != m_format) throw std::runtime_error("Swapchain format changed");
        RG::Graph graph;
        Require(graph.Import(image.texture, image.initial));
        auto& frame = Record(graph, {image.texture, image.desc.width, image.desc.height}, game, screen);
        graph.Add({"Present", Queue::Graphics, {{image.texture, Access::Present}}, Finish, true});
        frame.ready = Require(Require(graph.Compile()).Execute(m_device)).back();
    }

    auto Drawing::Capture(const Game& game, const Screen& screen, unsigned width, unsigned height) -> Image
    {
        if (width % 64 || m_format != Format::RGBA8) throw std::runtime_error("Expected aligned RGBA8 capture");
        RG::Graph graph;
        const auto color = Require(graph.CreateTexture({width, height, m_format, "Capture"}));
        auto& frame = Record(graph, {color, width, height}, game, screen);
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
