#pragma once

#include <NGIN/Graphics/Types.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace Harbor
{
    struct Input
    {
        // Quit stays set. Space, H and T toggle persistent state. R requests
        // a camera reset for one poll and resumes the flythrough.
        bool quit = false;
        bool paused = false;
        bool reset = false;
        bool shadows = true;
        bool streaming = true;

        // Accumulated since the last poll. Drag right/up for positive angles
        // in radians. A positive wheel delta here moves the camera away in metres.
        float yawDelta = 0;
        float pitchDelta = 0;
        float zoomDelta = 0;

        // Client pixels. Both are zero while minimized or unmapped.
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    // Owns the native window and event loop on the calling thread. Destroy
    // swapchains before this object, even after Poll reports a close request.
    class Window
    {
    public:
        Window(std::uint32_t width, std::uint32_t height);
        ~Window();

        [[nodiscard]] auto Native() const -> NGIN::Graphics::NativeWindow;
        [[nodiscard]] auto Poll() -> Input;
        void SetTitle(const std::string& title);

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
