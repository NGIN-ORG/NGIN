#pragma once

#include <NGIN/Platform/Window.hpp>
#include <chrono>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <xcb/xcb.h>
#endif

namespace Player
{
    // Drive the real native window, observing each change through Platform.
    struct WindowCheck
    {
        enum Phase { Initial, Resizing, Resized, Minimizing, Restoring, Restored } phase{};
        NGIN::UInt32 width{}, height{};
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();

        void Observe(NGIN::Platform::NativeWindow native, const NGIN::Platform::InputFrame& input, unsigned frames)
        {
            if (std::chrono::steady_clock::now() - start > std::chrono::seconds(40))
                throw std::runtime_error("Window verification timed out");
#ifdef _WIN32
            const auto window = reinterpret_cast<HWND>(native.window);
#else
            auto* display = static_cast<xcb_connection_t*>(native.display);
            const auto window = xcb_window_t(native.window);
#endif
            const bool drawable = input.width && input.height;
            if (phase == Initial && drawable)
            {
                width = input.width;
                height = input.height;
                if (frames < 2) return;
#ifdef _WIN32
                if (!SetWindowPos(window, nullptr, 0, 0, 720, 416, SWP_NOMOVE | SWP_NOZORDER))
                    throw std::runtime_error("Resize failed");
#else
                const NGIN::UInt32 size[]{720, 416};
                xcb_configure_window(display, window, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
                xcb_flush(display);
#endif
                phase = Resizing;
            }
            else if (phase == Resizing && drawable && (width != input.width || height != input.height))
                phase = Resized;
            else if (phase == Resized && frames >= 5)
            {
#ifdef _WIN32
                ShowWindow(window, SW_MINIMIZE);
#else
                xcb_unmap_window(display, window);
                xcb_flush(display);
#endif
                phase = Minimizing;
            }
            else if (phase == Minimizing && !drawable)
            {
#ifdef _WIN32
                ShowWindow(window, SW_RESTORE);
#else
                xcb_map_window(display, window);
                xcb_flush(display);
#endif
                phase = Restoring;
            }
            else if (phase == Restoring && drawable) phase = Restored;
        }
    };
}
