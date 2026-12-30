#include "Display.hpp"
#include "Guides.hpp"
#include "LiveLighting.hpp"
#include "Panels.hpp"
#include "ScenePreview.hpp"

#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Platform/Window.hpp>
#include <NGIN/Renderer/TwoD.hpp>
#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/Renderer/Meshlet.hpp>
#include <NGIN/UI/Renderer/Graphics.hpp>
#include <NGIN/UI/Surface.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <format>
#include <iostream>
#include <thread>
#include "ProcessMemory.hpp"

namespace NGIN::Editor
{
    namespace
    {
        namespace G = Graphics;
        namespace R = Renderer;
        using Clock = std::chrono::steady_clock;

        template<class T>
        auto Require(G::Result<T> result) -> T
        {
            if (!result) throw std::runtime_error(result.error().message);
            return std::move(result).value();
        }

        template<class T>
        auto Check(UI::UIResult<T> result) -> T
        {
            if (!result) throw std::runtime_error(result.error().message.CStr());
            return std::move(result).value();
        }

        auto CreateDevice(const Options& options) -> std::unique_ptr<G::Device>
        {
#ifdef _WIN32
            if (options.d3d12) return Require(G::D3D12::CreateDevice(options.device));
#endif
            return Require(G::Vulkan::CreateDevice(options.device));
        }

        auto CaptureGraph(const RenderGraph::Plan& plan, UInt64 frame, std::span<const G::QueuePoint> points,
                          std::span<const G::GpuTiming> samples) -> Controller::CapturedGraph
        {
            const auto report = Require(plan.Inspect(points, samples));
            Controller::CapturedGraph result;
            result.frame = frame;
            result.logical = report.logicalBytes;
            result.physical = report.textureBytes + report.bufferBytes;
            constexpr std::array queues{"Graphics", "Compute", "Transfer"};
            constexpr std::array access{"Undefined", "Copy source", "Copy destination", "Compute read", "Compute write",
                "Vertex read", "Index read", "Indirect read", "Color attachment", "Fragment read", "Present",
                "Host read", "Depth read", "Depth write"};
            for (const auto& pass : plan.Passes())
            {
                Controller::CapturedGraph::Pass row;
                row.name = pass.name;
                row.queue = queues.at(UIntSize(pass.queue));
                if (const auto ns = report.passNanoseconds[result.passes.Size()]) row.us = *ns * .001;
                row.waits = pass.externalWaits.size();
                row.barriers = pass.barriers.size();
                for (const auto& edge : pass.dependencies) row.dependencies.PushBack(edge.pass);
                for (const auto& resource : pass.resources)
                {
                    Controller::CapturedGraph::Use use;
                    use.name = std::format("Imported   #{}", resource.handle.slot);
                    use.access = access.at(UIntSize(resource.access));
                    for (const auto& b : pass.barriers)
                        if (b.handle == resource.handle)
                            use.access = std::format("{} → {}", access.at(UIntSize(b.before)), access.at(UIntSize(b.after)));
                    for (const auto& t : plan.TextureLifetimes())
                        if (t.texture == resource.handle)
                        {
                            use.name = std::format("T{}   {}   {}×{}", t.slot, t.desc.label, t.desc.width, t.desc.height);
                            use.first = t.firstPass;
                            use.last = t.lastPass;
                            use.transient = true;
                        }
                    for (const auto& b : plan.BufferLifetimes())
                        if (b.buffer == resource.handle)
                        {
                            use.name = std::format("B{}   {}   {} B", b.slot, b.desc.label, b.desc.size);
                            use.first = b.firstPass;
                            use.last = b.lastPass;
                            use.transient = true;
                        }
                    row.uses.PushBack(std::move(use));
                }
                result.passes.PushBack(std::move(row));
            }
            return result;
        }

        class Display
        {
        public:
            Display(G::Device& device, G::Format format, ScenePreview& preview, LiveLighting& lighting)
                : m_device(device), m_format(format), m_preview(preview), m_lighting(lighting),
                  m_ui(Check(UI::CreateGraphicsRenderer(device, format))),
                  m_text(Check(UI::NativeTextSystem::Create(*m_ui)))
            {
                m_text->SetResourcesInvalidatedCallback([invalidate = m_surface.Invalidator()] {
                    invalidate(UI::InvalidationKind::All);
                });
            }

            void Drain()
            {
                for (auto& point : m_slots)
                {
                    if (point.value) Require(m_device.Wait(point));
                    point = {};
                }
            }

            [[nodiscard]] auto Submitted(UInt64 id, const Math::AffineMatrix3F& pose) const -> bool
            {
                const auto it = std::ranges::find(m_instances, id, &R::Instance::id);
                return it != m_instances.end() && it->transform == pose;
            }

            // All three submissions use the same graphics queue. The UI adapter
            // owns its uploads, so it records outside restricted graph callbacks.
            void Draw(Controller& app, const G::AcquiredImage& image, G::Access finalAccess,
                      G::Buffer readback = {})
            {
                if (image.desc.format != m_format) throw std::runtime_error("Editor target format changed");
                const auto index = m_frame++ % m_slots.size();
                auto& slot = m_slots[index];
                if (slot.value) Require(m_device.Wait(slot));

                auto begin = Require(m_device.Record());
                const auto probe = app.viewport.width ? app.InspectMesh() : 0;
                if (probe != m_mesh || m_generation != app.Generation())
                {
                    m_probes = {};
                    m_debug.reset();
                    m_mesh = 0;
                    if (probe)
                    {
                        const auto capacity = std::ranges::count_if(app.Snapshot().objects, [probe](const auto& item) {
                            return item.mesh.value == probe;
                        });
                        auto pipeline = R::CreateMeshlet3D(m_device, begin, m_format, app.Scene().pack, {probe},
                                                           UInt32(capacity));
                        if (pipeline)
                        {
                            m_debug = std::move(*pipeline);
                            m_mesh = probe;
                        }
                        else
                        {
                            app.message = "Mesh inspection unavailable. " + pipeline.error().message;
                            app.overlay = {};
                            app.frozen = false;
                        }
                    }
                }
                auto& report = m_probes[index];
                if (report && m_mesh)
                {
                    const auto data = Require(report->Read());
                    auto& stats = app.metrics;
                    stats.draws = data.draws;
                    stats.uploadBytes = data.uploadBytes;
                    stats.mesh = m_mesh;
                    stats.visible = stats.tested = stats.maxLevel = 0;
                    for (const auto& patch : data.choices)
                        if (patch.instance == app.Document().Selected())
                        {
                            ++stats.tested;
                            if (patch.visible)
                            {
                                ++stats.visible;
                                stats.maxLevel = std::max<UInt64>(stats.maxLevel, patch.level);
                            }
                        }
                    report.reset();
                }
                if (!app.viewport.width && m_pipeline)
                {
                    m_pipeline.reset();
                    m_shader.reset();
                    m_generation = 0;
                }
                const bool flat = app.camera.orthographic;
                const bool changed = m_generation != app.Generation() || (!flat && m_shader != m_lighting.Active());
                if (app.viewport.width && (changed || (!flat && m_lighting.Pending())))
                {
                    Containers::Vector<Assets::AssetId> meshes;
                    for (const auto& item : app.Scene().edit.objects) meshes.PushBack(item.mesh);
                    const std::span ids(meshes.data(), meshes.Size());
                    std::unique_ptr<R::Pipeline> next;
                    if (!flat && m_lighting.Pending()) next = m_lighting.TryInstall(app, m_format, ids);
                    m_shader = flat ? nullptr : m_lighting.Active();
                    if (next) m_pipeline = std::move(next);
                    else if (changed)
                    {
                        const auto& pack = app.Scene().pack;
                        if (m_shader)
                            m_pipeline = Require(R::Create3DWithFragment(m_device, begin, m_format, pack, ids, *m_shader));
                        else m_pipeline = Require((flat ? R::Create2D : R::Create3D)(m_device, begin, m_format, pack, ids));
                    }
                    m_generation = app.Generation();
                }
                const auto grid = Grid(app);
                Require(begin.Barrier(image.texture, image.initial, G::Access::ColorAttachment));
                Check(m_ui->RecordOffscreen(begin, image.texture, grid.View()));
                Require(m_device.Submit(Require(begin.Close())));
                m_ui->OnSubmitted();

                if (m_preview.Draw(image)) app.metrics = {};
                else if (app.viewport.width && app.Snapshot().objects.Size())
                {
                    // Place camera NDC in the client viewport. Opaque native panels
                    // cover the margins. Projection and picking use the same rectangle.
                    const auto& v = app.viewport;
                    const auto sx = float(v.width / app.width), sy = float(v.height / app.height);
                    const auto x = float(2 * v.x / app.width + sx - 1);
                    const auto y = float(1 - 2 * v.y / app.height - sy);
                    const Math::Matrix4F place{sx,0,0,x, 0,sy,0,y, 0,0,1,0, 0,0,0,1};
                    const auto origin = app.camera.Origin();
                    m_instances.Clear();
                    for (const auto& object : app.Snapshot().objects)
                    {
                        if (m_mesh && object.mesh.value != m_mesh) continue;
                        const auto& t = object.tint.channels;
                        m_instances.PushBack({object.id, object.mesh, Math::RelativeToOrigin<float>(object.current, origin),
                                              {t[0], t[1], t[2], t[3]}});
                    }
                    RenderGraph::Graph graph;
                    Require(graph.Import(image.texture, G::Access::ColorAttachment));
                    const R::Target target{image.texture, image.desc.width, image.desc.height, true};
                    const R::View view{target, place * app.camera.ViewProjection(v), {m_instances.data(), m_instances.Size()}};
                    R::Workload work{};
                    if (m_debug)
                    {
                        R::MeshletSettings options;
                        options.inspect = index == 0;
                        options.showLevels = app.overlay == Controller::Overlay::Levels;
                        options.overdraw = app.overlay == Controller::Overlay::Overdraw;
                        const auto& camera = app.frozen ? app.frozenCamera : app.camera;
                        auto delta = Math::Matrix4F::Identity();
                        const auto offset = origin - camera.Origin();
                        for (int i = 0; i < 3; ++i) delta(i,3) = float(offset[i]);
                        options.cullingProjection = camera.ViewProjection(app.frozen ? app.frozenViewport : v) * delta;
                        report = Require(m_debug->AddPasses(graph, target, view.viewProjection, view.instances, options));
                    }
                    else work = Require(m_pipeline->AddViews(graph, {&view, 1}));
                    const G::ResourceHandle output = image.texture;
                    auto plan = Require(graph.Compile({&output, 1}));
                    const bool inspect = app.Showing(Panel::Details);
                    const bool timing = inspect && !app.capture.passes.Size() && m_device.Info().gpuTimestamps;
                    if (timing) Require(m_device.SetGpuTiming(true));
                    auto points = Require(plan.Execute(m_device));
                    if (timing) Require(m_device.SetGpuTiming(false));
                    if (inspect)
                    {
                        auto& stats = app.metrics;
                        if (!m_debug)
                        {
                            stats.draws = work.draws;
                            stats.uploadBytes = work.uploadBytes;
                            stats.mesh = 0;
                        }
                        if (!m_debug || index == 0)
                        {
                            const auto passes = plan.Passes();
                            if (!std::ranges::equal(stats.passes, passes, {}, &Controller::Metrics::Pass::name,
                                                    &RenderGraph::ScheduledPass::name))
                            {
                                stats.passes.Clear();
                                for (const auto& pass : passes) stats.passes.PushBack({pass.name});
                            }
                        }
                        // Only the explicit snapshot waits. Live counters can
                        // trail the viewport by several submissions.
                        if (timing && app.capture.requested)
                            for (const auto point : points) Require(m_device.Wait(point));
                        const auto samples = timing ? Require(m_device.DrainGpuTimings()) : std::vector<G::GpuTiming>{};
                        if (app.capture.requested)
                        {
                            app.capture = CaptureGraph(plan, m_frame, points, samples);
                            app.Reflow();
                        }
                        if (timing)
                        {
                            m_timingFrames[m_frame % m_timingFrames.size()] = std::move(points);
                            for (const auto& sample : samples)
                                for (const auto& frame : m_timingFrames)
                                {
                                    const auto it = std::ranges::find(frame, sample.point);
                                    if (it == frame.end()) continue;
                                    const auto i = UIntSize(it - frame.begin());
                                    if (i < stats.passes.Size() && stats.passes[i].name == sample.label)
                                        stats.passes[i].us = sample.nanoseconds * .001;
                                    break;
                                }
                        }
                    }
                }
                else if (app.viewport.width) app.metrics = {};

                const auto api = m_device.Info().api == G::Api::D3D12 ? "D3D12" : "Vulkan";
                m_surface.SetContent(Panels(app, api, m_previews), UI::Views::ViewEnvironment{*m_text});
                const auto frame = Check(m_surface.Update({image.desc.width, image.desc.height}, app.scale));
                auto end = Require(m_device.Record());
                Check(m_ui->Record(end, image.texture, frame->View()));
                if (finalAccess != G::Access::ColorAttachment)
                    Require(end.Barrier(image.texture, G::Access::ColorAttachment, finalAccess));
                if (finalAccess == G::Access::CopySource)
                {
                    Require(end.CopyTexture(image.texture, readback, image.desc.width * 4, false));
                    Require(end.Barrier(readback, G::Access::CopyDest, G::Access::HostRead));
                }
                slot = Require(m_device.Submit(Require(end.Close())));
                m_ui->OnSubmitted();
            }

        private:
            G::Device& m_device;
            G::Format m_format;
            ScenePreview& m_preview;
            LiveLighting& m_lighting;
            std::shared_ptr<const ShaderCompiler::Shader> m_shader;
            std::unique_ptr<UI::IGraphicsRenderer> m_ui;
            Previews m_previews{*m_ui};
            std::unique_ptr<UI::NativeTextSystem> m_text;
            UI::Surface m_surface;
            std::unique_ptr<R::Pipeline> m_pipeline;
            std::unique_ptr<R::MeshletPipeline> m_debug;
            std::array<std::shared_ptr<R::MeshletReadback>, 3> m_probes;
            UInt64 m_mesh{};
            Containers::Vector<R::Instance> m_instances;
            std::array<G::QueuePoint, 3> m_slots{};
            std::array<std::vector<G::QueuePoint>, 4> m_timingFrames;
            UInt64 m_generation{}, m_frame{};
        };

        constexpr UInt32 Width = 1408, Height = 832;
        using Pixel = std::array<UInt8, 4>;
        using Image = std::vector<Pixel>;

        auto Capture(G::Device& device, Display& display, Controller& app, UInt32 width = Width, UInt32 height = Height) -> Image
        {
            const G::TextureDesc desc{width, height, G::Format::RGBA8, "Editor check"};
            const auto target = Require(device.CreateTexture(desc));
            const auto buffer = Require(device.CreateBuffer({width * height * 4, G::Memory::Readback, "Editor pixels"}));
            display.Draw(app, {target, desc, G::Access::Undefined}, G::Access::CopySource, buffer);
            display.Drain();
            Image pixels(width * height);
            Require(device.Read(buffer, 0, std::as_writable_bytes(std::span(pixels))));
            Require(device.Destroy(buffer));
            Require(device.Destroy(target));
            return pixels;
        }

        // Feed real inspector events and wait for each resulting image on the
        // GPU. Exclude target creation, readback, OS input dispatch and present.
        void CheckPreview(Controller& app, G::Device& device, Display& display)
        {
            using Platform::Key;
            const auto prior = app.Snapshot();
            const auto priorX = app.Properties().values[0];
            Platform::InputFrame input;
            input.focused = true;
            for (const auto& c : app.controls)
                if (c.action == Action::Field && !c.id && c.enabled)
                    input.MoveTo(float(c.box.x + 12), float(c.box.y + 12));
            input.Set(Key::MouseLeft, true);
            app.Update(input, 0);
            if (app.ActiveField() != 0) throw std::runtime_error("Cannot begin position edit");

            const G::TextureDesc desc{Width, Height, G::Format::RGBA8, "Editor preview"};
            std::array<double, 60> samples{};
            for (int i = -5; i < int(samples.size()); ++i)
            {
                const auto target = Require(device.CreateTexture(desc));
                input.BeginFrame();
                input.MoveTo(input.mouseX + 1, input.mouseY);
                const auto start = Clock::now();
                app.Update(input, 0);
                display.Draw(app, {target, desc, G::Access::Undefined}, G::Access::ColorAttachment);
                display.Drain();
                const auto elapsed = Clock::now() - start;
                if (i >= 0) samples[i] = std::chrono::duration<double, std::milli>(elapsed).count();
                Require(device.Destroy(target));
            }
            // Transform-only nodes may have no entry in the render snapshot.
            const auto* node = app.Document().Find(app.Document().Selected());
            if (app.Properties().values[0] == priorX || !app.Document().Dirty() ||
                (node && node->mesh.value && app.Snapshot() == prior))
                throw std::runtime_error("Position edit did not preview the new pose");
            input.BeginFrame();
            input.MoveTo(0, 0);
            input.Set(Key::Escape, true);
            app.Update(input, 0);
            if (app.Document().Dirty() || app.Document().CanUndo() || app.Snapshot() != prior ||
                app.Properties().values[0] != priorX)
                throw std::runtime_error("Canceled preview changed the document");
            std::ranges::sort(samples);
            std::cout << "Position preview to offscreen GPU completion, " << samples.size()
                      << " samples, p95 " << samples[56] << " ms\n";
        }

        void CheckProvider(Controller& app, G::Device& device, Display& display, ScenePreview& preview, Image& before)
        {
            if (app.active != preview.SourceIndex())
            {
                app.Invoke(Action::Project, preview.SourceIndex());
                preview.Update(0);
                before = Capture(device, display, app);
            }
            if (!app.previewAvailable || !app.previewLit || !app.groundHeight)
                throw std::runtime_error("Preview provider did not bind to its scene");
            if (app.projectPlayRequired)
            {
                if (!app.previewPlay) throw std::runtime_error("Project play did not bind");
                const auto edit = Scene::Serialize(app.Document().Document());
                const auto origin = app.camera.Origin();
                app.Invoke(Action::Play);
                Platform::InputFrame gameInput;
                gameInput.focused = true;
                gameInput.Set(Platform::Key::W, true);
                for (int i = 0; i < 4; ++i)
                {
                    app.Update(gameInput, World::World::FixedSeconds);
                    gameInput.BeginFrame();
                }
                if (!app.Playing() || app.Snapshot().tick != 4)
                    throw std::runtime_error("Project play failed to advance. " + app.message);
                preview.Update(0);
                (void)Capture(device, display, app);
                app.Invoke(Action::Pause);
                app.Invoke(Action::Step);
                app.Update({}, 0);
                if (!app.paused || app.Snapshot().tick != 5)
                    throw std::runtime_error("Project play single step failed");
                app.Invoke(Action::Play);
                const auto restored = Scene::Serialize(app.Document().Document());
                if (app.Playing() || app.camera.Origin() != origin || !edit || !restored ||
                    edit->View() != restored->View())
                    throw std::runtime_error("Project play changed the edit document or camera");
                preview.Update(0);
                before = Capture(device, display, app);
                std::cout << "Project play advanced, rendered, stepped and restored editor state\n";
            }
            // Exercise live drag, repeated mesh updates and cancellation before switching
            // back to the cooked view. A provider may animate without an input change.
            if (std::ranges::any_of(app.controls, [](const auto& c) { return c.action == Action::Field && !c.id && c.enabled; }))
            {
                std::cout << "Lit view | ";
                CheckPreview(app, device, display);
                before = Capture(device, display, app);
            }
            const auto view = app.viewport;
            const auto compare = [&](const Image& sample) {
                UIntSize changed{};
                for (UInt32 y = 0; y < Height; ++y)
                    for (UInt32 x = 0; x < Width; ++x)
                        if (view.Contains(Math::Vector2D{x + .5, y + .5}) && sample[y * Width + x] != before[y * Width + x])
                            ++changed;
                if (changed < view.width * view.height * .05)
                    throw std::runtime_error("Preview did not respond to the camera or shading mode");
                return changed;
            };
            const auto camera = app.camera;
            if (app.camera.orthographic) app.camera.Pan(view, Math::Vector2D{84, -27});
            else app.camera.Orbit(Math::Vector2D{84, -27});
            const auto moved = compare(Capture(device, display, app));
            app.camera = camera;
            Platform::InputFrame input;
            input.focused = true;
            input.Set(Platform::Key::F8, true);
            app.Update(input, 0);
            if (app.previewLit || !app.previewAvailable) throw std::runtime_error("Preview toggle failed");
            const auto toggled = compare(Capture(device, display, app));
            std::cout << "Live preview camera changed " << moved << " pixels, F8 changed " << toggled << '\n';
            // Repeat all normal edit, play, reload, project and GPU checks with
            // the standard pipeline. Animation cannot affect reference pixels.
            preview.Disable();
            if (app.active) app.Invoke(Action::Project, 0);
            else app.Invoke(Action::Reload);
            if (app.active || !app.message.empty()) throw std::runtime_error("Cannot restore initial scene");
            before = Capture(device, display, app);
        }

        void Offscreen(Controller& app, G::Device& device, const Options& options, ScenePreview& preview)
        {
            const auto world = app.land.plan.open && !options.capture.empty() && !options.verify;
            const UInt32 width = world ? 1600 : Width, height = world ? 900 : Height;
            app.Resize(width, height);
            if (options.planDrag)
            {
                // Replay the actual pointer gesture for a review image. Leave
                // it uncommitted even if validation reports a conflict.
                const auto hit = std::ranges::find(app.controls, Action::Surface, &Control::action);
                if (!world || hit == app.controls.end() || !hit->enabled)
                    throw std::runtime_error("No editable plan for terrain gesture");
                const auto box = hit->box;
                const auto delta = (*options.planDrag - app.land.center) * (box.width/app.land.extent);
                const Math::Vector2D origin{box.x+box.width*.5, box.y+box.height*.5};
                if (!box.Contains(origin+delta)) throw std::runtime_error("Terrain gesture ends outside the plan");
                Platform::InputFrame input;
                input.focused = true;
                const auto send = [&](Math::Vector2D point, bool down) {
                    input.BeginFrame();
                    input.MoveTo(float(point.X()),float(point.Y()));
                    input.Set(Platform::Key::MouseLeft,down);
                    app.Update(input, 0);
                };
                send(origin,true);
                send(origin+delta,true);
                send(origin+delta,false);
                if (!app.land.plan.draft || app.Document().Dirty()) throw std::runtime_error("Expected a reversible proposal");
            }
            if (options.postPanel && !app.commands.Run(app, "inspector.postProcessing"))
                throw std::runtime_error(app.message);
            if (options.lightsPanel && !app.commands.Run(app, "inspector.lights"))
                throw std::runtime_error(app.message);
            if (!options.assetPage.empty())
            {
                app.Invoke(Action::Author, options.assetPage == "material" ? 1 : options.assetPage == "graph" ? 2 : 3);
                if (!app.studio.mesh) throw std::runtime_error(app.message);
            }
            if (!options.paletteQuery.empty()) app.palette.Open(app, options.paletteQuery);
            LiveLighting lighting(options, device);
            lighting.Update(app);
            Display display(device, G::Format::RGBA8, preview, lighting);
            if (options.captureFrame)
            {
                if (!app.previewLit) throw std::runtime_error("A lit preview is required for a frame capture");
                const auto& v = app.viewport;
                std::cout << "Preview pixels " << std::lround(v.x) << ' ' << std::lround(v.y) << ' '
                          << std::lround(v.x + v.width) - std::lround(v.x) << ' '
                          << std::lround(v.y + v.height) - std::lround(v.y) << '\n';
                // Advance the live renderer at an identical pose and simulation time.
                for (UInt32 i = 1; i < options.captureFrame; ++i)
                    (void)Capture(device, display, app, width, height);
            }
            auto before = Capture(device, display, app, width, height);
            if (!options.capture.empty())
            {
                if (options.capture.extension() != ".ppm") throw std::runtime_error("Expected a .ppm capture path");
                std::ofstream out(options.capture, std::ios::binary);
                out << "P6\n" << width << " " << height << "\n255\n";
                for (const auto& p : before) out.write(reinterpret_cast<const char*>(p.data()), 3);
                out.close();
                if (!out) throw std::runtime_error("Cannot write editor capture");
            }
            if (!options.verify) return;
            if (!options.previewLibrary.empty()) CheckProvider(app, device, display, preview, before);
            CheckPreview(app, device, display);
            if (Capture(device, display, app) != before)
                throw std::runtime_error("Cancel did not restore the authored view");
            if (const auto* selected = app.Document().Find(app.Document().Selected()); selected && selected->mesh.value)
            {
                app.Invoke(Action::Tint);
                const auto picker = Capture(device, display, app);
                const auto square = std::ranges::find(app.controls, Action::Saturation, &Control::action);
                if (square == app.controls.end()) throw std::runtime_error("Missing material picker");
                const auto at = [&](float u, float v) {
                    return picker.at(UIntSize(square->box.y + square->box.height*v) * Width +
                                     UIntSize(square->box.x + square->box.width*u));
                };
                const auto light = at(.09f, .1f), dark = at(.09f, .9f), hue = at(.9f, .1f);
                if (std::ranges::min(light) < 160 || std::ranges::min(dark) > 80 || std::ranges::min(hue) > 80)
                    throw std::runtime_error("Saturation and value gradients did not reach the rendered inspector");
                app.Invoke(Action::Tint);
                if (Capture(device, display, app) != before)
                    throw std::runtime_error("Closing the picker changed the scene");
            }
            app.Invoke(Action::Play);
            Platform::InputFrame input;
            input.focused = true;
            input.Set(Platform::Key::Right, true);
            for (int i = 0; i < 30; ++i) app.Update(input, World::World::FixedSeconds);
            const auto during = Capture(device, display, app);
            app.Invoke(Action::ReloadAssets);
            if (!app.message.starts_with("Reloaded ")) throw std::runtime_error(app.message);
            app.message.clear();
            if (Capture(device, display, app) != during)
                throw std::runtime_error("Reloading identical assets changed play output");
            UIntSize changed{};
            for (UInt32 y = 110; y < Height - 36; ++y)
                for (UInt32 x = 238; x < Width - 300; ++x)
                    if (during[y * Width + x] != before[y * Width + x]) ++changed;
            if (app.Snapshot().tick != 30 || changed < 1000)
                throw std::runtime_error("Play did not move the rendered scene");
            app.Invoke(Action::Play);
            if (Capture(device, display, app) != before)
                throw std::runtime_error("Stop did not restore the authored view");
            std::cout << "Restored identical editor image after 30 play ticks, " << changed << " viewport pixels changed\n";
            if (app.sources.Size() > 1)
            {
                for (UIntSize i = 1; i < app.sources.Size(); ++i)
                {
                    app.Invoke(Action::Project, i);
                    if (app.active != i) throw std::runtime_error("Project switch failed: " + app.message);
                    if (Capture(device, display, app) == before)
                        throw std::runtime_error("Project switch did not update the editor image");
                }
                app.Invoke(Action::Project, 0);
                if (app.active || Capture(device, display, app) != before)
                    throw std::runtime_error("Project switch did not restore the authored view");
                std::cout << "Verified " << app.sources.Size() << " projects and restored the original viewport\n";
            }
            app.Invoke(Action::Show, UInt64(Panel::Details));
            for (int i = 0; i < 3; ++i) (void)Capture(device, display, app);
            if (!app.metrics.draws || !app.metrics.passes.Size() ||
                (device.Info().gpuTimestamps && app.metrics.passes[0].us < 0))
                throw std::runtime_error("Missing pass inspector samples");
            app.Invoke(Action::CaptureGraph);
            (void)Capture(device, display, app);
            if (!app.capture.passes.Size() || !app.capture.passes[0].uses.Size() ||
                (device.Info().gpuTimestamps && app.capture.passes[0].us < 0))
                throw std::runtime_error("Missing captured pass resources or timing");
            const auto held = app.capture.frame;
            (void)Capture(device, display, app);
            if (held != app.capture.frame) throw std::runtime_error("Frame snapshot was overwritten");
            app.Invoke(Action::CaptureGraph);
            if (!app.camera.orthographic)
            {
                app.Invoke(Action::Overlay, UInt64(Controller::Overlay::Levels));
                for (int i = 0; i < 6; ++i) (void)Capture(device, display, app);
                if (!app.metrics.tested || !app.metrics.visible || !app.metrics.draws)
                    throw std::runtime_error("Missing meshlet decisions. " + app.message);
                app.Invoke(Action::CaptureGraph);
                (void)Capture(device, display, app);
                app.Invoke(Action::PassStep, 1);
                if (app.capture.selected != 1 || app.capture.logical < app.capture.physical)
                    throw std::runtime_error("Pass stepping or graph memory accounting failed");
                (void)Capture(device, display, app);
                app.Invoke(Action::CaptureGraph);
                app.Invoke(Action::Freeze);
                const auto initial = app.camera;
                const auto visible = app.metrics.visible;
                app.camera.focus += Math::Vector3D{5000, 0, 0};
                for (int i = 0; i < 6; ++i) (void)Capture(device, display, app);
                if (app.metrics.visible != visible) throw std::runtime_error("Frozen frustum moved with camera");
                app.Invoke(Action::Freeze);
                for (int i = 0; i < 6; ++i) (void)Capture(device, display, app);
                if (app.metrics.visible) throw std::runtime_error("Offscreen mesh survived the inspection frustum");
                app.camera = initial;
                app.Invoke(Action::Overlay, UInt64(Controller::Overlay::Overdraw));
                (void)Capture(device, display, app);
                app.Invoke(Action::Overlay, 0);
                app.Invoke(Action::Show, UInt64(Panel::Landscape));
                (void)Capture(device, display, app);
            }
            app.Invoke(Action::Show, UInt64(Panel::Assets));
            (void)Capture(device, display, app);
        }

        struct NativeFrame
        {
            Platform::Window window;
            std::unique_ptr<G::Swapchain> chain;
            std::unique_ptr<Display> display;
            Platform::InputFrame input;
            UInt32 width{}, height{}, retries{}, presented{};
            std::string title;

            NativeFrame(Platform::WindowBounds bounds, const char* name, bool place)
                : window(bounds.width, bounds.height, name)
            {
                if (place) window.Place(bounds);
            }

            void Retire()
            {
                if (display) display->Drain();
                chain.reset();
            }

            auto SurfaceChanged(const G::Error& error) -> bool
            {
                if (error.code != G::ErrorCode::SurfaceChanged) return false;
                if (++retries > 12) throw std::runtime_error("Editor surface failed to stabilize");
                Retire();
                return true;
            }

            auto Poll(Platform::WindowBounds& placement) -> bool
            {
                input = window.Poll();
                if (input.quit) window.CancelClose();
                bool repaint = false;
                if (input.width != width || input.height != height)
                {
                    Retire();
                    width = input.width;
                    height = input.height;
                    repaint = true;
                }
                if (width && height)
                {
                    const auto next = window.Bounds();
                    repaint |= placement.scale != next.scale;
                    placement = next;
                }
                return repaint || input.quit || input.wheel || input.deltaX || input.deltaY ||
                       !input.Presses().empty() || !input.TextInput().empty() || input.Released(Platform::Key::MouseLeft) ||
                       input.Released(Platform::Key::MouseRight) || input.captureLost;
            }

            void Present(Controller& app, G::Device& device, ScenePreview& preview, LiveLighting& lighting,
                         Clock::time_point* accepted = nullptr)
            {
                if (!width || !height) return;
                const auto& frame = app.desktop.windows[app.host];
                int group = frame.maximized >= 0 ? frame.maximized : frame.root;
                while (group >= 0 && !app.desktop.nodes[group].Group()) group = app.desktop.nodes[group].first;
                const auto nextTitle = app.host && group >= 0 ?
                    std::string(app.desktop.Title(app.desktop.nodes[group].active)) + "  |  NGIN" :
                    std::string(app.Document().Dirty() ? "* " : "") + app.Title() + "  |  NGIN";
                if (title != nextTitle) window.SetTitle((title = nextTitle).c_str());
                window.SetCursorShape(app.CursorShape());
                if (!chain)
                {
                    const auto native = window.Native();
                    const G::NativeWindow handle{native.system == Platform::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                                               : G::WindowSystem::Xcb,
                                                 native.display, native.window};
                    chain = Require(device.CreateSwapchain({handle, width, height, true}));
                }
                auto acquired = chain->Acquire();
                if (!acquired && (acquired.error().code == G::ErrorCode::Timeout || SurfaceChanged(acquired.error()))) return;
                const auto image = Require(std::move(acquired));
                if (!display) display = std::make_unique<Display>(device, image.desc.format, preview, lighting);
                if (image.desc.width != width || image.desc.height != height)
                    app.Resize(image.desc.width, image.desc.height);
                const auto previousRevision = app.previewStats.revision;
                display->Draw(app, image, G::Access::Present);
                auto present = chain->Present();
                if (!present && SurfaceChanged(present.error())) return;
                Require(present);
                if (accepted) *accepted = Clock::now();
                if (app.Streaming() && app.previewStats.revision > previousRevision &&
                    app.lastEditAccepted != Clock::time_point{})
                {
                    app.lastLandscapePresentMs = std::chrono::duration<double, std::milli>(
                        Clock::now() - app.lastEditAccepted).count();
                }
                retries = 0;
                ++presented;
            }
        };

        struct EditCheck
        {
            std::array<double, Options::TestCycles> samples{};
            UInt32 count{};
            UInt64 id{}, generation{};
            bool negativeFirst{};
            Clock::time_point started{}, accepted{};
            World::Snapshot original;

            // Drive the same inspector control and numeric entry as a user.
            // The interval starts at successful session commit inside Finish.
            auto CommitX(Controller& app, bool negative) const -> Clock::time_point
            {
                using Platform::Key;
                const auto field = std::ranges::find_if(app.controls, [](const auto& c) {
                    return c.action == Action::Field && !c.id && c.enabled;
                });
                if (field == app.controls.end()) throw std::runtime_error("Missing position inspector");
                Platform::InputFrame input;
                input.focused = true;
                input.MoveTo(float((field->box.x + 10) * app.scale), float((field->box.y + 10) * app.scale));
                const auto press = [&](Key key) {
                    input.Set(key, true);
                    input.Set(key, false);
                };
                press(Key::MouseLeft);
                app.Update(input, 0);
                if (app.ActiveField() != 0 || app.Properties().matrix) throw std::runtime_error("Expected position X");
                input.BeginFrame();
                if (negative) press(Key::Minus);
                for (auto key : {Key::Digit0, Key::Period, Key::Digit2, Key::Digit5, Key::Enter}) press(key);
                const auto event = Clock::now();
                app.Update(input, 0);
                if (app.LastTransformCommit() < event || app.Document().Editing() || !app.Document().CanUndo() ||
                    app.Document().Selected() != id || app.Document().Find(id)->local(0, 3) != (negative ? -.25 : .25))
                    throw std::runtime_error("Inspector did not commit the requested X position");
                return app.LastTransformCommit();
            }

            void Begin(Controller& app, G::Device& device, ScenePreview& preview, LiveLighting& lighting)
            {
                id = app.Document().Selected();
                generation = app.Generation();
                original = app.Snapshot();
                const auto* object = app.Document().Find(id);
                if (!object || !object->mesh.value)
                    throw std::runtime_error("The edit test requires a selected mesh");
                negativeFirst = object->local(0, 3) != -.25;
                // Compare both poses without selection guides, outside the
                // measured section. Only pixels inside the scene count.
                Display display(device, G::Format::RGBA8, preview, lighting);
                const auto render = [&](bool negative) {
                    CommitX(app, negative);
                    app.Invoke(Action::Select);
                    auto pixels = Capture(device, display, app);
                    app.Invoke(Action::Select, id);
                    return pixels;
                };
                const auto first = render(negativeFirst), second = render(!negativeFirst);
                UIntSize changed{};
                for (UInt32 y = 0; y < Height; ++y)
                    for (UInt32 x = 0; x < Width; ++x)
                        if (app.viewport.Contains(Math::Vector2D{x + .5, y + .5}) &&
                            first[y * Width + x] != second[y * Width + x])
                            ++changed;
                app.Invoke(Action::Undo);
                app.Invoke(Action::Undo);
                if (changed < 64 || app.Document().Dirty() || app.Snapshot() != original)
                    throw std::runtime_error("No visible position change or failed preflight undo");
                std::cout << changed << " viewport pixels changed between unselected poses\n";
            }

            void Advance(Controller& app, UInt32 presented)
            {
                // The first native frame establishes residency. Preserve the
                // pending timestamp across acquisition and presentation retries.
                if (presented && started == Clock::time_point{})
                    started = CommitX(app, presented % 2 ? negativeFirst : !negativeFirst);
            }

            void Sample(const Controller& app, const NativeFrame& frame)
            {
                if (frame.presented == 1)
                {
                    std::cout << std::format("Native window {}x{}, {} warm-up edits\n",
                        frame.width, frame.height, Options::WarmupCycles);
                    return;
                }
                const auto pose = app.Document().WorldTransform(id);
                if (!pose || app.Generation() != generation || started == Clock::time_point{} || accepted < started ||
                    !frame.display->Submitted(id, Math::RelativeToOrigin<float>(*pose, app.camera.Origin())))
                    throw std::runtime_error("Presented frame did not submit the committed pose on the resident mesh");
                if (frame.presented > 1 + Options::WarmupCycles)
                    samples.at(count++) = std::chrono::duration<double, std::milli>(accepted - started).count();
                started = accepted = {};
            }

            void Report(Controller& app)
            {
                if (count != samples.size()) throw std::runtime_error("Position edit test interrupted");
                for (UInt32 i = 0; i < Options::WarmupCycles + Options::TestCycles; ++i) app.Invoke(Action::Undo);
                if (app.Document().Dirty() || app.Snapshot() != original)
                    throw std::runtime_error("Undo did not restore the authored positions");
                std::ranges::sort(samples);
                const auto rank = [&](UIntSize percentile) { return samples[(count * percentile + 99) / 100 - 1]; };
                std::cout << std::format("Inspector commit to successful Present, {} samples, p50 {:.3f} ms, "
                    "p95 {:.3f} ms, p99 {:.3f} ms, max {:.3f} ms\n", count, rank(50), rank(95), rank(99), samples.back());
                if (rank(95) >= 100.) throw std::runtime_error("Position edit p95 reached the 100 ms limit");
            }
        };

        // Every measured cycle must present both worlds. A timeout or surface
        // resize retries the same phase without advancing the simulation.
        struct PlayCheck
        {
            World::Snapshot edited;
            UInt64 selected{};
            UInt64 hostBase{}, hostPeak{}, hostEnd{}, gpuBase{}, gpuPeak{}, gpuEnd{};
            UInt32 samples{};
            bool gpuAvailable{};

            void Begin(Controller& app)
            {
                edited = app.Snapshot();
                selected = app.Document().Selected();
                if (!edited.objects.Size()) throw std::runtime_error("Play verification requires a mesh");
            }

            void Advance(Controller& app, UInt32 presented)
            {
                if (!(presented % 2) && !app.Playing())
                {
                    app.Invoke(Action::Play);
                    Platform::InputFrame input;
                    input.focused = true;
                    input.Set(Platform::Key::Right, true);
                    for (int i = 0; i < 4; ++i) app.Update(input, World::World::FixedSeconds);
                    if (!app.Playing() || app.Snapshot().tick != 4)
                        throw std::runtime_error("Rendered play world did not advance");
                }
                else if (presented % 2 && app.Playing())
                {
                    app.Invoke(Action::Play);
                    if (app.Playing() || app.Document().Dirty() || app.Document().Selected() != selected ||
                        app.Snapshot() != edited) throw std::runtime_error("Stop changed the edit world");
                }
            }

            void Sample(G::Device& device, NativeFrame& frame)
            {
                if (frame.presented % 2 || frame.presented < Options::WarmupCycles * 2) return;
                frame.display->Drain();
                const auto budget = device.Budget();
                hostEnd = PrivateBytes();
                gpuEnd = budget.usage;
                if (frame.presented == Options::WarmupCycles * 2)
                {
                    hostBase = hostEnd;
                    gpuBase = gpuEnd;
                    gpuAvailable = budget.available;
                }
                else ++samples;
                gpuAvailable &= budget.available;
                hostPeak = std::max(hostPeak, hostEnd);
                gpuPeak = std::max(gpuPeak, gpuEnd);
            }

            void Report() const
            {
                if (samples != Options::TestCycles) throw std::runtime_error("Rendered play test interrupted");
                std::cout << samples << " rendered play/stop cycles, post-stop bytes (baseline, peak, final)\n";
                if (hostBase) std::cout << "Private " << hostBase << ' ' << hostPeak << ' ' << hostEnd << '\n';
                if (gpuAvailable) std::cout << "GPU " << gpuBase << ' ' << gpuPeak << ' ' << gpuEnd << '\n';
                else std::cout << "GPU memory budget unavailable\n";
                constexpr UInt64 growthLimit = 32 * 1024 * 1024;
                if (hostPeak - hostBase > growthLimit || (gpuAvailable && gpuPeak - gpuBase > growthLimit))
                    throw std::runtime_error("Rendered play/stop memory grew over 32 MiB after warm-up");
            }
        };

        // Each OS window owns its swapchain, retained UI, fonts and submission
        // fences. All of them share one document and a single simulation clock.
        void Window(Controller& app, G::Device& device, const Options& options, ScenePreview& preview)
        {
            Platform::Window::UseMonitorScale();
            LiveLighting lighting(options, device);
            app.shaderReloadAvailable = !options.shaderPath.empty();
            bool restored = false;
            if (!options.layout.empty())
            {
                app.layoutBookmark = options.layout;
                app.layoutBookmark += ".saved";
                std::error_code error;
                app.bookmarkAvailable = std::filesystem::is_regular_file(app.layoutBookmark, error);
                if (std::filesystem::exists(options.layout, error))
                {
                    restored = app.desktop.LoadFrom(options.layout);
                    if (restored) app.ui.RestoreFocus(app);
                    if (!restored) app.message = "Saved layout is invalid. The default layout has been restored.";
                }
            }

            if (options.lightsPanel && !app.commands.Run(app, "inspector.lights"))
                throw std::runtime_error(app.message);
            if (!options.frames) app.EnableRecovery();
            CommandHost commands(app, options.commands);
            auto last = Clock::now();
            auto lastPresent = last, jobStarted = last;
            auto lastJob = JobState::Idle;
            auto lastSource = app.active;
            auto lastLighting = PreviewLighting{};
            auto lastQuality = app.previewWeather.quality;
            auto lastPreview = false;
            UInt64 jobSerial{};
            bool stalled{};
            auto& windows = app.desktop.windows;
            std::vector<std::unique_ptr<NativeFrame>> frames(windows.size());
            const auto open = [&](int i) {
                frames[i] = std::make_unique<NativeFrame>(windows[i].bounds, "NGIN", i || restored);
            };
            open(0);
            PlayCheck play;
            if (options.verifyPlay) play.Begin(app);
            EditCheck edits;
            if (options.verifyEdit) edits.Begin(app, device, preview, lighting);
            const auto close = [&](int i) {
                frames[i]->Retire();
                frames[i].reset();
            };
            UInt32 auxiliaryPresents{};
            int check{};
            while (!options.frames || frames[0]->presented < options.frames)
            {
                // Exercise multiple simultaneous native targets in the bounded
                // desktop test, including moving the scene to a different target.
                if (options.verifyDocking)
                {
                    app.UseWindow(0);
                    const auto count = frames[0]->presented;
                    if (check == 0 && count >= 1)
                    {
                        app.Invoke(Action::Float, UInt64(Panel::Inspector));
                        ++check;
                    }
                    else if (check == 1 && count >= 4 && frames[1] && frames[1]->presented)
                    {
                        app.desktop.Dock(Panel::View, {1, app.desktop.GroupOf(Panel::Inspector), Zone::Top});
                        ++check;
                    }
                    else if (check == 2 && count >= 8 && frames[1]->presented >= 3)
                    {
                        auxiliaryPresents = frames[1]->presented;
                        app.desktop.ReturnWindow(1);
                        ++check;
                    }
                }
                int focused = 0, closed = -1;
                bool repaint = commands.Poll(), drawable = false;
                for (int i = int(windows.size()); i < int(frames.size()); ++i)
                    if (frames[i]) close(i);
                frames.resize(windows.size());
                for (int i = 0; i < int(frames.size()); ++i)
                {
                    if (i && windows[i].root < 0)
                    {
                        if (frames[i]) close(i);
                        continue;
                    }
                    if (!frames[i]) open(i);
                    auto& frame = *frames[i];
                    repaint |= frame.Poll(windows[i].bounds);
                    drawable |= frame.width && frame.height;
                    if (frame.input.focused) focused = i;
                    if (frame.input.quit && closed < 0) closed = i;
                }
                const auto now = Clock::now();
                const auto dt = std::chrono::duration<double>(now - last).count();
                last = now;
                const auto group = app.desktop.GroupOf(Panel::View);
                const bool animate = app.previewLit && group >= 0 && app.desktop.nodes[group].active == Panel::View;
                if (!options.frames && !repaint && !animate && !app.NeedsContinuousFrames() &&
                    now - lastPresent < std::chrono::milliseconds(250))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(8));
                    continue;
                }
                if ((app.Dragging() || app.PointerCaptured()) && UIntSize(app.inputHost) < frames.size() &&
                    frames[app.inputHost]) focused = app.inputHost;
                if (closed >= 0) focused = closed;
                app.UseWindow(focused);
                const auto& input = frames[focused]->input;
                // A detached viewport can still be visible with the main frame minimized.
                const auto before = frames[0]->presented;
                if (options.verifyEdit && input.quit) throw std::runtime_error("Position edit test interrupted");
                if (options.verifyEdit) edits.Advance(app, before);
                else if (options.verifyPlay && !input.quit) play.Advance(app, before);
                else app.Update(input, drawable ? dt : 0.);
                if (app.quit) break;
                auto& log = G::DiagnosticLog::Current();
                if (app.active != lastSource)
                {
                    lastSource = app.active;
                    log.Scene(app.sources[lastSource].files.scene);
                }
                if (lastPreview != app.previewLit || lastLighting != app.previewLighting ||
                    lastQuality != app.previewWeather.quality)
                {
                    lastPreview = app.previewLit;
                    lastLighting = app.previewLighting;
                    lastQuality = app.previewWeather.quality;
                    log.Record("preview", Log::LogLevel::Info,
                        std::format("Lit={} GI={} quality={}", lastPreview, unsigned(lastLighting), lastQuality));
                }
                if (app.jobs.serial != jobSerial || app.jobs.state != lastJob)
                {
                    jobSerial = app.jobs.serial;
                    lastJob = app.jobs.state;
                    jobStarted = now;
                    stalled = false;
                    constexpr std::string_view states[]{"idle","running","stopping","cancelled","failed","complete"};
                    log.Record("job", lastJob == JobState::Failed ? Log::LogLevel::Error : Log::LogLevel::Info,
                        std::format("Job {} {} {}", jobSerial, JobTitle(app.jobs.action), states[int(lastJob)]));
                }
                if (!stalled && app.jobs.Running() && now - jobStarted > std::chrono::seconds(30))
                {
                    stalled = true;
                    log.Record("job", Log::LogLevel::Warn, std::format("Job {} still running after 30 seconds", jobSerial));
                }
                if (input.Pressed(Platform::Key::F4) && !input.Down(Platform::Key::Alt))
                    app.commands.RunNative(app, "view.report");
                preview.Update(drawable ? dt : 0.);
                lighting.Update(app);
                if (app.replaceWindows)
                {
                    // A recalled window can share a slot with an unrelated old frame.
                    // Retire that swapchain before placing its replacement.
                    for (int i = 1; i < int(frames.size()); ++i) if (frames[i]) close(i);
                    app.replaceWindows = false;
                }
                for (int i = 0; i < int(std::min(windows.size(), frames.size())); ++i)
                {
                    if (!frames[i] || (i && windows[i].root < 0)) continue;
                    app.UseWindow(i);
                    frames[i]->Present(app, device, preview, lighting, options.verifyEdit && !i ? &edits.accepted : nullptr);
                }
                if (options.verifyEdit && frames[0]->presented != before) edits.Sample(app, *frames[0]);
                if (options.verifyPlay && frames[0]->presented != before) play.Sample(device, *frames[0]);
                const auto completed = Clock::now();
                if (frames[0]->presented != before && completed - lastPresent < std::chrono::seconds(1))
                {
                    const auto eye = app.camera.Origin();
                    const auto dir = app.camera.Direction({0,0,2,2}, Math::Vector2D{1,1});
                    log.Frame({eye.X(), eye.Y(), eye.Z()}, {dir.X(), dir.Y(), dir.Z()}, frames[0]->width, frames[0]->height,
                              std::chrono::duration<double, std::milli>(completed - lastPresent).count());
                }
                lastPresent = completed;
                if (!drawable) std::this_thread::sleep_for(std::chrono::milliseconds(30));
            }
            const auto total = frames[0]->presented;
            for (int i = int(frames.size()) - 1; i >= 0; --i) if (frames[i]) close(i);
            if (options.verifyPlay) play.Report();
            if (options.verifyEdit) edits.Report(app);
            if (options.verifyDocking)
            {
                if (check != 3 || app.desktop.HostOf(Panel::Inspector) || app.desktop.HostOf(Panel::View))
                    throw std::runtime_error("Native dock round trip failed");
                std::cout << auxiliaryPresents << " floating window presents, panels returned to main frame\n";
            }
            if (!options.layout.empty() && !app.desktop.SaveTo(options.layout))
                std::cerr << "Could not persist editor layout\n";
            std::cout << total << " editor frames presented\n";
        }
    }

    void Run(Controller& app, const Options& options)
    {
        // The module outlives the device, including deferred releases of any
        // native work submitted through provider code. Its context dies first.
        const auto library = LoadPreviewModule(options);
        auto device = CreateDevice(options);
        G::DiagnosticLog::Current().Device(device->Info());
        ScenePreview preview(library, app, *device, options);
        std::cout << "NGIN Editor | " << device->Info().adapter << " | " << app.Title() << '\n';
        if (options.device.presentation) Window(app, *device, options, preview);
        else Offscreen(app, *device, options, preview);
    }
}
