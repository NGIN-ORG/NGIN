#include <NGIN/Graphics/Backend/Vulkan.hpp>

#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"

#include <cstring>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;

    template<class T>
    auto Require(Result<T> result) -> T
    {
        if (!result)
            throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    struct Window final
    {
        wl_display* display{};
        wl_registry* registry{};
        wl_compositor* compositor{};
        xdg_wm_base* shell{};
        wl_surface* surface{};
        xdg_surface* role{};
        xdg_toplevel* toplevel{};
        bool configured{};
        bool closed{};

        ~Window()
        {
            if (toplevel) xdg_toplevel_destroy(toplevel);
            if (role) xdg_surface_destroy(role);
            if (surface) wl_surface_destroy(surface);
            if (shell) xdg_wm_base_destroy(shell);
            if (compositor) wl_compositor_destroy(compositor);
            if (registry) wl_registry_destroy(registry);
            if (display) wl_display_disconnect(display);
        }

        static void Global(void* user, wl_registry* registry, std::uint32_t name, const char* type, std::uint32_t)
        {
            auto& host = *static_cast<Window*>(user);
            if (!std::strcmp(type, wl_compositor_interface.name))
                host.compositor = static_cast<wl_compositor*>(wl_registry_bind(registry, name, &wl_compositor_interface, 1));
            if (!std::strcmp(type, xdg_wm_base_interface.name))
                host.shell = static_cast<xdg_wm_base*>(wl_registry_bind(registry, name, &xdg_wm_base_interface, 1));
        }

        void RoundTrip() const
        {
            if (wl_display_roundtrip(display) < 0 || closed)
                throw std::runtime_error("Wayland display or window closed");
        }

        void Open()
        {
            static const wl_registry_listener globals{Global, [](void*, wl_registry*, std::uint32_t) {}};
            static const xdg_wm_base_listener shellEvents{
                [](void*, xdg_wm_base* shell, std::uint32_t serial) { xdg_wm_base_pong(shell, serial); }
            };
            static const xdg_surface_listener surfaceEvents{
                [](void* user, xdg_surface* role, std::uint32_t serial)
                {
                    xdg_surface_ack_configure(role, serial);
                    static_cast<Window*>(user)->configured = true;
                }
            };
            static const xdg_toplevel_listener windowEvents{
                [](void*, xdg_toplevel*, std::int32_t, std::int32_t, wl_array*) {},
                [](void* user, xdg_toplevel*) { static_cast<Window*>(user)->closed = true; }
            };

            display = wl_display_connect(nullptr);
            if (!display)
                throw std::runtime_error("Cannot connect to the Wayland display");
            registry = wl_display_get_registry(display);
            if (!registry || wl_registry_add_listener(registry, &globals, this) < 0)
                throw std::runtime_error("Cannot read the Wayland registry");
            RoundTrip();
            if (!compositor || !shell || xdg_wm_base_add_listener(shell, &shellEvents, this) < 0)
                throw std::runtime_error("Wayland compositor with xdg-shell required");

            surface = wl_compositor_create_surface(compositor);
            if (!surface)
                throw std::runtime_error("Cannot create Wayland surface");
            role = xdg_wm_base_get_xdg_surface(shell, surface);
            if (!role || xdg_surface_add_listener(role, &surfaceEvents, this) < 0)
                throw std::runtime_error("Cannot create xdg surface");
            toplevel = xdg_surface_get_toplevel(role);
            if (!toplevel || xdg_toplevel_add_listener(toplevel, &windowEvents, this) < 0)
                throw std::runtime_error("Cannot create xdg toplevel");
            xdg_toplevel_set_title(toplevel, "NGIN Vulkan Wayland test");
            wl_surface_commit(surface);
            while (!configured)
                RoundTrip();
        }
    };

    void Present(Device& device, Window& window, std::uint32_t width, bool vsync)
    {
        const NativeWindow native{WindowSystem::Wayland, window.display, reinterpret_cast<std::uintptr_t>(window.surface)};
        auto chain = Require(device.CreateSwapchain({native, width, 128, vsync}));
        for (int i = 0; i < 12; ++i)
        {
            const auto image = Require(chain->Acquire());
            if (image.desc.width != width || image.desc.height != 128 || chain->Acquire() || chain->Present())
                throw std::runtime_error("Invalid acquired image or illegal acquisition accepted");
            auto list = Require(device.Record());
            Require(list.Barrier(image.texture, image.initial, Access::ColorAttachment));
            Require(list.BeginRendering(image.texture, {.clearColor = {0.08f, vsync ? 0.3f : 0.5f, 0.6f, 1}}));
            Require(list.EndRendering());
            Require(list.Barrier(image.texture, Access::ColorAttachment, Access::Present));
            Require(device.Submit(Require(list.Close())));
            Require(chain->Present());
            if (chain->Present())
                throw std::runtime_error("A single image was presented twice");
            Require(device.Collect());
            window.RoundTrip();
        }
    }
}

auto main() -> int
{
    try
    {
        Window window;
        window.Open();
        auto device = Require(Vulkan::CreateDevice({.validation = true, .allowSoftware = true, .presentation = true}));
        std::cout << "Adapter " << device->Info().adapter << '\n';
        Present(*device, window, 256, true);
        Present(*device, window, 320, false);
        std::cout << "Presented 24 Wayland frames across two swapchain extents\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
