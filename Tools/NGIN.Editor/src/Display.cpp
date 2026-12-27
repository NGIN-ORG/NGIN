#include "Display.hpp"
#include "Guides.hpp"
#include "Panels.hpp"

#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Platform/Window.hpp>
#include <NGIN/Renderer/TwoD.hpp>
#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/UI/Renderer/Graphics.hpp>
#include <NGIN/UI/Surface.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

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

        class Display
        {
        public:
            Display(G::Device& device, G::Format format)
                : m_device(device), m_format(format), m_ui(Check(UI::CreateGraphicsRenderer(device, format))),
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

            // All three submissions use the same graphics queue. The UI adapter
            // owns its uploads, so it records outside restricted graph callbacks.
            void Draw(const Controller& app, const G::AcquiredImage& image, G::Access finalAccess,
                      G::Buffer readback = {})
            {
                if (image.desc.format != m_format) throw std::runtime_error("Editor target format changed");
                auto& slot = m_slots[m_frame++ % m_slots.size()];
                if (slot.value) Require(m_device.Wait(slot));

                const auto grid = Grid(app);
                auto begin = Require(m_device.Record());
                if (m_generation != app.Generation())
                {
                    Containers::Vector<Assets::AssetId> meshes;
                    for (const auto& item : app.Scene().edit.objects) meshes.PushBack(item.mesh);
                    const auto factory = app.camera.orthographic ? R::Create2D : R::Create3D;
                    m_pipeline = Require(factory(m_device, begin, m_format, app.Scene().pack,
                                                 {meshes.data(), meshes.Size()}));
                    m_generation = app.Generation();
                }
                Require(begin.Barrier(image.texture, image.initial, G::Access::ColorAttachment));
                Check(m_ui->RecordOffscreen(begin, image.texture, grid.View()));
                Require(m_device.Submit(Require(begin.Close())));
                m_ui->OnSubmitted();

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
                    m_instances.PushBack({object.id, object.mesh, Math::RelativeToOrigin<float>(object.current, origin)});
                RenderGraph::Graph graph;
                Require(graph.Import(image.texture, G::Access::ColorAttachment));
                const R::Target target{image.texture, image.desc.width, image.desc.height, true};
                Require(m_pipeline->AddPasses(graph, target, place * app.camera.ViewProjection(v),
                                               {m_instances.data(), m_instances.Size()}));
                const G::ResourceHandle output = image.texture;
                auto plan = Require(graph.Compile({&output, 1}));
                Require(plan.Execute(m_device));

                const auto api = m_device.Info().api == G::Api::D3D12 ? "D3D12" : "Vulkan";
                m_surface.SetContent(Panels(app, api), UI::Views::ViewEnvironment{*m_text});
                const auto frame = Check(m_surface.Update({target.width, target.height}, app.scale));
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
            std::unique_ptr<UI::IGraphicsRenderer> m_ui;
            std::unique_ptr<UI::NativeTextSystem> m_text;
            UI::Surface m_surface;
            std::unique_ptr<R::Pipeline> m_pipeline;
            Containers::Vector<R::Instance> m_instances;
            std::array<G::QueuePoint, 3> m_slots{};
            UInt64 m_generation{}, m_frame{};
        };

        constexpr UInt32 Width = 1408, Height = 832;
        using Pixel = std::array<UInt8, 4>;
        using Image = std::vector<Pixel>;

        auto Capture(G::Device& device, Display& display, const Controller& app) -> Image
        {
            const G::TextureDesc desc{Width, Height, G::Format::RGBA8, "Editor check"};
            const auto target = Require(device.CreateTexture(desc));
            const auto buffer = Require(device.CreateBuffer({Width * Height * 4, G::Memory::Readback, "Editor pixels"}));
            display.Draw(app, {target, desc, G::Access::Undefined}, G::Access::CopySource, buffer);
            display.Drain();
            Image pixels(Width * Height);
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
            Platform::InputFrame input;
            input.focused = true;
            for (const auto& c : app.controls)
                if (c.action == Action::Field && !c.id)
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
            if (app.Snapshot() == prior || !app.Document().Dirty())
                throw std::runtime_error("Position edit did not preview the new pose");
            input.BeginFrame();
            input.MoveTo(0, 0);
            input.Set(Key::Escape, true);
            app.Update(input, 0);
            if (app.Document().Dirty() || app.Document().CanUndo() || app.Snapshot() != prior)
                throw std::runtime_error("Canceled preview changed the document");
            std::ranges::sort(samples);
            std::cout << "Position preview to offscreen GPU completion, " << samples.size()
                      << " samples, p95 " << samples[56] << " ms\n";
        }

        void Offscreen(Controller& app, G::Device& device, const Options& options)
        {
            app.Resize(Width, Height);
            Display display(device, G::Format::RGBA8);
            const auto before = Capture(device, display, app);
            if (!options.capture.empty())
            {
                if (options.capture.extension() != ".ppm") throw std::runtime_error("Expected a .ppm capture path");
                std::ofstream out(options.capture, std::ios::binary);
                out << "P6\n" << Width << " " << Height << "\n255\n";
                for (const auto& p : before) out.write(reinterpret_cast<const char*>(p.data()), 3);
                out.close();
                if (!out) throw std::runtime_error("Cannot write editor capture");
            }
            if (!options.verify) return;
            CheckPreview(app, device, display);
            if (Capture(device, display, app) != before)
                throw std::runtime_error("Cancel did not restore the authored view");
            app.Invoke(Action::Play);
            Platform::InputFrame input;
            input.focused = true;
            input.Set(Platform::Key::Right, true);
            for (int i = 0; i < 30; ++i) app.Update(input, World::World::FixedSeconds);
            const auto during = Capture(device, display, app);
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
        }

        void Window(Controller& app, G::Device& device, const Options& options)
        {
            Platform::Window window(Width, Height, "NGIN Editor");
            const auto native = window.Native();
            const G::NativeWindow handle{native.system == Platform::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                                      : G::WindowSystem::Xcb,
                                         native.display, native.window};
            std::unique_ptr<G::Swapchain> chain;
            std::unique_ptr<Display> display;
            UInt32 width{}, height{}, frames{}, retries{};
            auto last = Clock::now();
            auto lastPresent = last;
            std::string title;
            const auto retire = [&] {
                if (display) display->Drain();
                chain.reset();
            };
            const auto changed = [&](const G::Error& error) {
                if (error.code != G::ErrorCode::SurfaceChanged) return false;
                if (++retries > 12) throw std::runtime_error("Editor surface failed to stabilize");
                retire();
                return true;
            };
            while (!options.frames || frames < options.frames)
            {
                const auto input = window.Poll();
                const auto now = Clock::now();
                const auto dt = std::chrono::duration<double>(now - last).count();
                last = now;
                if (input.quit) window.CancelClose();
                if (input.width != width || input.height != height)
                {
                    retire();
                    width = input.width;
                    height = input.height;
                    app.Resize(width, height);
                }
                // Keep polling input while idle, including occasional repaints
                // for uncover events. A drag and a running simulation stay live.
                if (!options.frames && chain && !app.Playing() && !app.Document().Editing() &&
                    !input.quit && !input.deltaX && !input.deltaY && !input.wheel && input.Presses().empty() &&
                    now - lastPresent < std::chrono::milliseconds(250))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(8));
                    continue;
                }
                app.Update(input, width && height ? dt : 0.);
                if (app.quit) break;
                if (!width || !height)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(30));
                    continue;
                }
                const auto nextTitle = std::string(app.Document().Dirty() ? "* " : "") + app.Title() + "  |  NGIN Editor";
                if (nextTitle != title) window.SetTitle((title = nextTitle).c_str());
                if (!chain) chain = Require(device.CreateSwapchain({handle, width, height, true}));
                auto acquired = chain->Acquire();
                if (!acquired && (acquired.error().code == G::ErrorCode::Timeout || changed(acquired.error()))) continue;
                const auto image = Require(std::move(acquired));
                if (!display) display = std::make_unique<Display>(device, image.desc.format);
                if (image.desc.width != width || image.desc.height != height)
                    app.Resize(image.desc.width, image.desc.height);
                display->Draw(app, image, G::Access::Present);
                auto present = chain->Present();
                if (!present && changed(present.error())) continue;
                Require(present);
                retries = 0;
                lastPresent = Clock::now();
                ++frames;
            }
            retire();
            std::cout << frames << " editor frames presented\n";
        }
    }

    void Run(Controller& app, const Options& options)
    {
        auto device = CreateDevice(options);
        std::cout << "NGIN Editor | " << device->Info().adapter << " | " << app.Title() << '\n';
        if (options.device.presentation) Window(app, *device, options);
        else Offscreen(app, *device, options);
    }
}
