#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/UI/NativeText.hpp>
#include <NGIN/UI/Renderer/Graphics.hpp>
#include <NGIN/UI/Surface.hpp>
#include "../../NGIN.UI.Settings/src/SettingsPanel.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#    define NOMINMAX
#    include <windows.h>
#else
#    include <xcb/xcb.h>
#endif

namespace
{
    namespace G = NGIN::Graphics;
    namespace UI = NGIN::UI;

    template<class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    template<class T>
    auto RequireUI(UI::UIResult<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message.CStr());
        return std::move(result).value();
    }

    class Window
    {
    public:
#ifdef _WIN32
        Window()
        {
            m_window = CreateWindowExW(0, L"STATIC", L"NGIN.Graphics", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      CW_USEDEFAULT, CW_USEDEFAULT, 800, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!m_window) throw std::runtime_error("Win32 window creation failed");
        }
        ~Window() { DestroyWindow(m_window); }
        auto Native() const -> G::NativeWindow
        {
            return {G::WindowSystem::Win32, nullptr, reinterpret_cast<std::uintptr_t>(m_window)};
        }
        void Resize(unsigned width, unsigned height)
        {
            SetWindowPos(m_window, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER);
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        }
    private:
        HWND m_window{};
#else
        Window()
        {
            m_connection = xcb_connect(nullptr, nullptr);
            if (xcb_connection_has_error(m_connection))
            {
                xcb_disconnect(m_connection);
                throw std::runtime_error("No XCB display");
            }
            auto* screen = xcb_setup_roots_iterator(xcb_get_setup(m_connection)).data;
            m_window = xcb_generate_id(m_connection);
            xcb_create_window(m_connection, XCB_COPY_FROM_PARENT, m_window, screen->root, 0, 0, 800, 480, 0,
                              XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, 0, nullptr);
            xcb_map_window(m_connection, m_window);
            xcb_flush(m_connection);
        }
        ~Window()
        {
            xcb_destroy_window(m_connection, m_window);
            xcb_disconnect(m_connection);
        }
        auto Native() const -> G::NativeWindow { return {G::WindowSystem::Xcb, m_connection, m_window}; }
        void Resize(unsigned width, unsigned height)
        {
            const std::uint32_t dimensions[]{width, height};
            xcb_configure_window(m_connection, m_window, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, dimensions);
            auto* geometry = xcb_get_geometry_reply(m_connection, xcb_get_geometry(m_connection, m_window), nullptr);
            if (!geometry) throw std::runtime_error("Cannot query XCB window");
            std::free(geometry);
        }
    private:
        xcb_connection_t* m_connection{};
        xcb_window_t m_window{};
#endif
    };
}

void TestPresentation(G::Device& device)
{
    Window windows[2];
    for (auto extent : {UI::PixelSize{800, 480}, UI::PixelSize{960, 540}})
    {
        std::array<std::unique_ptr<G::Swapchain>, 2> chains;
        for (std::size_t i = 0; i < chains.size(); ++i)
        {
            windows[i].Resize(extent.width, extent.height);
            chains[i] = Require(device.CreateSwapchain({windows[i].Native(), extent.width, extent.height}));
        }
        std::unique_ptr<UI::IGraphicsRenderer> renderer;
        std::unique_ptr<UI::NativeTextSystem> text;
        UI::Surface surface;
        G::Format format{};
        unsigned recreations = 0;
        std::array<G::QueuePoint, 3> inFlight{};
        for (std::size_t frame = 0; frame < 12;)
        {
            const auto index = frame % chains.size();
            auto& chain = chains[index];
            const auto recreate = [&] {
                if (++recreations > 8) throw std::runtime_error("Window extent never stabilized");
                chain.reset();
                chain = Require(device.CreateSwapchain({windows[index].Native(), extent.width, extent.height}));
            };
            auto& point = inFlight[frame % inFlight.size()];
            if (point.value) Require(device.Wait(point));
            auto acquired = chain->Acquire();
            if (!acquired && acquired.error().code == G::ErrorCode::SurfaceChanged)
            {
                recreate();
                continue;
            }
            const auto image = Require(std::move(acquired));
            if (!renderer)
            {
                format = image.desc.format;
                renderer = RequireUI(UI::CreateGraphicsRenderer(device, format));
                text = RequireUI(UI::NativeTextSystem::Create(*renderer));
                text->SetResourcesInvalidatedCallback([invalidate = surface.Invalidator()] {
                    invalidate(UI::InvalidationKind::All);
                });
                surface.SetContent(SettingsDemo::SettingsPanel(), UI::Views::ViewEnvironment{*text});
            }
            if (image.desc.format != format) throw std::runtime_error("Window formats differ");
            const auto packet = RequireUI(surface.Update({image.desc.width, image.desc.height}, 1.0f));
            auto cmd = Require(device.Record());
            Require(cmd.Barrier(image.texture, image.initial, G::Access::ColorAttachment));
            Require(cmd.BeginRendering(image.texture, {.clearColor = {0.05f, 0.1f, 0.15f + 0.01f * frame, 1}}));
            Require(cmd.EndRendering());
            RequireUI(renderer->Record(cmd, image.texture, packet->View()));
            Require(cmd.Barrier(image.texture, G::Access::ColorAttachment, G::Access::Present));
            point = Require(device.Submit(Require(cmd.Close())));
            renderer->OnSubmitted();
            auto presented = chain->Present();
            if (!presented && presented.error().code == G::ErrorCode::SurfaceChanged)
            {
                recreate();
                continue;
            }
            Require(presented);
            ++frame;
        }
        for (auto point : inFlight) Require(device.Wait(point));
        std::cout << "Settings overlay presented on two windows at " << extent.width << "x" << extent.height << '\n';
    }
}
