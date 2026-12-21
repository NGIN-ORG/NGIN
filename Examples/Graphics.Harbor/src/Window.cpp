#include "Window.hpp"

#include <stdexcept>

#ifdef _WIN32
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#    include <windowsx.h>
#else
#    include <X11/keysym.h>
#    include <xcb/xcb.h>

#    include <array>
#    include <cstdlib>
#    include <string_view>
#endif

namespace Harbor
{
    struct Window::Impl
    {
        Input input;
        bool dragging = false;
        int lastX = 0, lastY = 0;

        void ResetCamera()
        {
            input.reset = true;
            input.paused = false;
            input.yawDelta = input.pitchDelta = input.zoomDelta = 0;
        }

        void BeginDrag(int x, int y)
        {
            dragging = true;
            lastX = x;
            lastY = y;
        }

        void Move(int x, int y)
        {
            if (!dragging)
                return;
            constexpr float radiansPerPixel = 0.005f;
            input.yawDelta += static_cast<float>(x - lastX) * radiansPerPixel;
            input.pitchDelta += static_cast<float>(lastY - y) * radiansPerPixel;
            lastX = x;
            lastY = y;
        }

        void Zoom(float ticks) { input.zoomDelta -= ticks * 2.f; }

#ifdef _WIN32
        HWND window{};

        ~Impl()
        {
            if (window)
                DestroyWindow(window);
        }

        static auto CALLBACK Process(HWND handle, UINT message, WPARAM wParam, LPARAM lParam) -> LRESULT
        {
            if (message == WM_NCCREATE)
            {
                const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
                SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            }
            auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
            if (!self)
                return DefWindowProcW(handle, message, wParam, lParam);

            auto& state = self->input;
            switch (message)
            {
            case WM_CLOSE:
                // Keep the HWND alive until the renderer has retired its chain.
                state.quit = true;
                return 0;
            case WM_DESTROY:
                self->window = nullptr;
                state.quit = true;
                return 0;
            case WM_SIZE:
                state.width = wParam == SIZE_MINIMIZED ? 0 : LOWORD(lParam);
                state.height = wParam == SIZE_MINIMIZED ? 0 : HIWORD(lParam);
                return 0;
            case WM_DPICHANGED:
            {
                const auto* rect = reinterpret_cast<const RECT*>(lParam);
                SetWindowPos(handle, nullptr, rect->left, rect->top, rect->right - rect->left,
                             rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            case WM_KEYDOWN:
                if (lParam & (1L << 30)) // The key was already held.
                    return 0;
                switch (wParam)
                {
                case VK_ESCAPE: state.quit = true; break;
                case VK_SPACE: state.paused = !state.paused; break;
                case 'R': self->ResetCamera(); break;
                case 'H': state.shadows = !state.shadows; break;
                case 'T': state.streaming = !state.streaming; break;
                }
                return 0;
            case WM_LBUTTONDOWN:
                SetCapture(handle);
                self->BeginDrag(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                return 0;
            case WM_MOUSEMOVE:
                self->Move(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                return 0;
            case WM_LBUTTONUP:
                self->Move(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                [[fallthrough]];
            case WM_CANCELMODE:
            case WM_KILLFOCUS:
                if (GetCapture() == handle)
                    ReleaseCapture();
                [[fallthrough]];
            case WM_CAPTURECHANGED:
                self->dragging = false;
                break;
            case WM_MOUSEWHEEL:
                self->Zoom(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA);
                return 0;
            }
            return DefWindowProcW(handle, message, wParam, lParam);
        }

        void Open(std::uint32_t width, std::uint32_t height)
        {
            static const ATOM type = [] {
                SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                WNDCLASSW description{};
                description.lpfnWndProc = Process;
                description.hInstance = GetModuleHandleW(nullptr);
                description.hCursor = LoadCursor(nullptr, IDC_ARROW);
                description.lpszClassName = L"NGIN.Graphics.Harbor";
                return RegisterClassW(&description);
            }();
            if (!type)
                throw std::runtime_error("Cannot register the Harbor window class");
            constexpr DWORD style = WS_OVERLAPPEDWINDOW;
            RECT rect{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
            if (!AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem()))
                throw std::runtime_error("Cannot calculate the Win32 client area");
            window = CreateWindowExW(0, MAKEINTRESOURCEW(type), L"Porto Lume | NGIN.Graphics", style,
                CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
                nullptr, nullptr, GetModuleHandleW(nullptr), this);
            if (!window)
                throw std::runtime_error("Cannot create the Harbor window");
            ShowWindow(window, SW_SHOW);
        }

        void SetTitle(const std::string& title)
        {
            const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title.c_str(), -1, nullptr, 0);
            std::wstring text(static_cast<std::size_t>(size), L'\0');
            if (!size || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title.c_str(), -1, text.data(), size)
                || !SetWindowTextW(window, text.c_str()))
                throw std::runtime_error("Cannot set the Win32 window title");
        }

        void Pump()
        {
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                    input.quit = true;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
#else
        xcb_connection_t* connection = nullptr;
        xcb_window_t window = XCB_NONE;
        xcb_atom_t protocols{}, deleteWindow{}, netName{}, utf8{};
        std::uint32_t width{}, height{};
        bool mapped = false;

        struct Key
        {
            xcb_keysym_t symbol{};
            xcb_timestamp_t released{};
            bool held = false;
        };
        std::array<Key, 256> keys{};

        ~Impl()
        {
            // This connection is private to the window. Closing it destroys
            // its server resources, including a partially created window.
            if (connection)
                xcb_disconnect(connection);
        }

        template<class T>
        static auto Reply(T* value) -> std::unique_ptr<T, decltype(&std::free)>
        {
            if (!value)
                throw std::runtime_error("Missing XCB reply");
            return {value, &std::free};
        }

        auto Atom(std::string_view name) const -> xcb_atom_t
        {
            const auto request = xcb_intern_atom(connection, 0, static_cast<std::uint16_t>(name.size()), name.data());
            return Reply(xcb_intern_atom_reply(connection, request, nullptr))->atom;
        }

        void ReadKeys()
        {
            const auto* setup = xcb_get_setup(connection);
            const auto first = setup->min_keycode;
            const auto count = static_cast<std::uint8_t>(setup->max_keycode - first + 1);
            const auto request = xcb_get_keyboard_mapping(connection, first, count);
            const auto reply = Reply(xcb_get_keyboard_mapping_reply(connection, request, nullptr));
            const auto* symbols = xcb_get_keyboard_mapping_keysyms(reply.get());
            for (std::size_t i = 0; i < count; ++i)
                keys[first + i].symbol = symbols[i * reply->keysyms_per_keycode];
        }

        void SetTitle(const std::string& title)
        {
            const auto size = static_cast<std::uint32_t>(title.size());
            xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_NAME,
                                XCB_ATOM_STRING, 8, size, title.data());
            xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, netName, utf8, 8, size, title.data());
            xcb_flush(connection);
        }

        void Open(std::uint32_t initialWidth, std::uint32_t initialHeight)
        {
            int screenIndex = 0;
            connection = xcb_connect(nullptr, &screenIndex);
            if (!connection || xcb_connection_has_error(connection))
                throw std::runtime_error("Cannot connect to an X11 display for Harbor");
            auto screens = xcb_setup_roots_iterator(xcb_get_setup(connection));
            while (screenIndex-- > 0 && screens.rem)
                xcb_screen_next(&screens);
            if (!screens.rem)
                throw std::runtime_error("No X11 screen available");

            width = initialWidth;
            height = initialHeight;
            const auto* screen = screens.data;
            window = xcb_generate_id(connection);
            const std::uint32_t events = XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_FOCUS_CHANGE |
                XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_BUTTON_PRESS |
                XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_BUTTON_1_MOTION;
            xcb_create_window(connection, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0,
                static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height), 0,
                XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, XCB_CW_EVENT_MASK, &events);
            protocols = Atom("WM_PROTOCOLS");
            deleteWindow = Atom("WM_DELETE_WINDOW");
            netName = Atom("_NET_WM_NAME");
            utf8 = Atom("UTF8_STRING");
            xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, protocols, XCB_ATOM_ATOM,
                                32, 1, &deleteWindow);
            SetTitle("Porto Lume | NGIN.Graphics");
            ReadKeys();
            if (auto* error = xcb_request_check(connection, xcb_map_window_checked(connection, window)))
            {
                std::free(error);
                throw std::runtime_error("Cannot map the Harbor X11 window");
            }
        }

        void KeyEvent(const xcb_key_press_event_t& event, bool pressed)
        {
            auto& key = keys[event.detail];
            if (!pressed)
            {
                key.held = false;
                key.released = event.time;
                return;
            }
            // X11 core repeat sends a release and press with the same time.
            // Detectable repeat instead sends further presses while held.
            const bool repeat = key.held || (event.time && key.released == event.time);
            key.held = true;
            if (repeat)
                return;
            switch (key.symbol)
            {
            case XK_Escape: input.quit = true; break;
            case XK_space: input.paused = !input.paused; break;
            case XK_r: case XK_R: ResetCamera(); break;
            case XK_h: case XK_H: input.shadows = !input.shadows; break;
            case XK_t: case XK_T: input.streaming = !input.streaming; break;
            }
        }

        void Pump()
        {
            while (auto* raw = xcb_poll_for_event(connection))
            {
                const auto event = Reply(raw);
                const auto type = event->response_type & 0x7f;
                switch (type)
                {
                case 0:
                    throw std::runtime_error("X11 protocol error " +
                        std::to_string(reinterpret_cast<xcb_generic_error_t*>(raw)->error_code));
                case XCB_CLIENT_MESSAGE:
                {
                    const auto& message = *reinterpret_cast<xcb_client_message_event_t*>(raw);
                    if (message.type == protocols && message.format == 32 && message.data.data32[0] == deleteWindow)
                        input.quit = true;
                    break;
                }
                case XCB_DESTROY_NOTIFY: input.quit = true; break;
                case XCB_MAP_NOTIFY: mapped = true; break;
                case XCB_UNMAP_NOTIFY:
                    mapped = false;
                    [[fallthrough]];
                case XCB_FOCUS_OUT:
                    dragging = false;
                    for (auto& key : keys)
                        key.held = false;
                    break;
                case XCB_CONFIGURE_NOTIFY:
                {
                    const auto& size = *reinterpret_cast<xcb_configure_notify_event_t*>(raw);
                    width = size.width;
                    height = size.height;
                    break;
                }
                case XCB_MAPPING_NOTIFY:
                    if (reinterpret_cast<xcb_mapping_notify_event_t*>(raw)->request == XCB_MAPPING_KEYBOARD)
                        ReadKeys();
                    break;
                case XCB_KEY_PRESS:
                case XCB_KEY_RELEASE:
                    KeyEvent(*reinterpret_cast<xcb_key_press_event_t*>(raw), type == XCB_KEY_PRESS);
                    break;
                case XCB_BUTTON_PRESS:
                case XCB_BUTTON_RELEASE:
                {
                    const auto& button = *reinterpret_cast<xcb_button_press_event_t*>(raw);
                    if (type == XCB_BUTTON_PRESS)
                    {
                        if (button.detail == XCB_BUTTON_INDEX_1)
                            BeginDrag(button.event_x, button.event_y);
                        if (button.detail == XCB_BUTTON_INDEX_4 || button.detail == XCB_BUTTON_INDEX_5)
                            Zoom(button.detail == XCB_BUTTON_INDEX_4 ? 1.f : -1.f);
                    }
                    else if (button.detail == XCB_BUTTON_INDEX_1)
                    {
                        Move(button.event_x, button.event_y);
                        dragging = false;
                    }
                    break;
                }
                case XCB_MOTION_NOTIFY:
                {
                    const auto& move = *reinterpret_cast<xcb_motion_notify_event_t*>(raw);
                    Move(move.event_x, move.event_y);
                    break;
                }
                }
            }
            if (xcb_connection_has_error(connection))
                throw std::runtime_error("Lost connection to the X11 display");
            input.width = mapped ? width : 0;
            input.height = mapped ? height : 0;
        }
#endif
    };

    Window::Window(std::uint32_t width, std::uint32_t height) : m_impl(std::make_unique<Impl>())
    {
        if (!width || !height || width > UINT16_MAX || height > UINT16_MAX)
            throw std::invalid_argument("Invalid Harbor window dimensions");
        m_impl->Open(width, height);
    }

    Window::~Window() = default;

    auto Window::Native() const -> NGIN::Graphics::NativeWindow
    {
#ifdef _WIN32
        return {NGIN::Graphics::WindowSystem::Win32, nullptr, reinterpret_cast<std::uintptr_t>(m_impl->window)};
#else
        return {NGIN::Graphics::WindowSystem::Xcb, m_impl->connection, m_impl->window};
#endif
    }

    auto Window::Poll() -> Input
    {
        m_impl->Pump();
        const auto result = m_impl->input;
        m_impl->input.reset = false;
        m_impl->input.yawDelta = m_impl->input.pitchDelta = m_impl->input.zoomDelta = 0;
        return result;
    }

    void Window::SetTitle(const std::string& title)
    {
        m_impl->SetTitle(title);
    }
}
