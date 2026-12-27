#pragma once

#include <NGIN/Memory/SmartPointers.hpp>
#include <NGIN/Platform/Input.hpp>

namespace NGIN::Platform
{
    enum class WindowSystem { Win32, Xcb };
    enum class Cursor { Arrow, ResizeHorizontal, ResizeVertical, Move, Text, Hand };

    // Client rectangle in desktop pixels. Displays left of the primary can
    // have a negative origin. Scale converts logical units to client pixels.
    struct WindowBounds
    {
        Int32 x{}, y{};
        UInt32 width{}, height{};
        F32 scale{1};
        bool maximized{};
    };

    // Borrowed from Window. XCB uses connection + XID, Win32 uses null + HWND.
    struct NativeWindow
    {
        WindowSystem system;
        void* display;
        UIntPtr window;
    };

    // Create, poll and destroy on the owning thread. Close requests leave the
    // native window alive so the caller can retire presentation resources first.
    class Window
    {
    public:
        Window(UInt32 width, UInt32 height, const char* title = "NGIN");
        ~Window();
        Window(const Window&) = delete;
        auto operator=(const Window&) -> Window& = delete;

        [[nodiscard]] auto Native() const noexcept -> NativeWindow;
        [[nodiscard]] auto Poll() -> InputFrame;
        // Acknowledge a close request if the host needs to prompt before exit.
        void CancelClose() noexcept;
        void SetTitle(const char* title);
        [[nodiscard]] auto Bounds() const -> WindowBounds;
        void Place(WindowBounds placement);
        void SetCursorShape(Cursor cursor);
        /// Call on the window thread before creating any windows.
        static void UseMonitorScale();

    private:
        struct Impl;
        Memory::Scoped<Impl> m_impl;
    };
}
