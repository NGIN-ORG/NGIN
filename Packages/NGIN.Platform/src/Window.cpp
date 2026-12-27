#include <NGIN/Platform/Window.hpp>

#include <algorithm>
#include <stdexcept>

#ifdef _WIN32
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#    include <windowsx.h>
#    include <string>
#else
#    include <X11/keysym.h>
#    include <xcb/xcb.h>
#    include <cstdlib>
#    include <cstring>
#    include <memory>
#endif

namespace NGIN::Platform
{
    namespace
    {
        auto Translate(UInt32 symbol) noexcept -> Key
        {
            if (symbol >= 'A' && symbol <= 'Z')
                return static_cast<Key>(static_cast<UInt32>(Key::A) + symbol - 'A');
            if (symbol >= '0' && symbol <= '9')
                return static_cast<Key>(static_cast<UInt32>(Key::Digit0) + symbol - '0');
#ifdef _WIN32
            if (symbol >= VK_NUMPAD0 && symbol <= VK_NUMPAD9)
                return static_cast<Key>(static_cast<UInt32>(Key::Digit0) + symbol - VK_NUMPAD0);
            if (symbol >= VK_F1 && symbol <= VK_F12)
                return static_cast<Key>(static_cast<UInt32>(Key::F1) + symbol - VK_F1);
            switch (symbol)
            {
            case VK_ESCAPE: return Key::Escape;
            case VK_TAB: return Key::Tab;
            case VK_SPACE: return Key::Space;
            case VK_SHIFT: return Key::Shift;
            case VK_CONTROL: return Key::Control;
            case VK_MENU: return Key::Alt;
            case VK_RETURN: return Key::Enter;
            case VK_DELETE: return Key::Delete;
            case VK_BACK: return Key::Backspace;
            case VK_OEM_MINUS: case VK_SUBTRACT: return Key::Minus;
            case VK_OEM_PERIOD: case VK_DECIMAL: return Key::Period;
            case VK_OEM_COMMA: return Key::Comma;
            case VK_LEFT: return Key::Left;
            case VK_RIGHT: return Key::Right;
            case VK_UP: return Key::Up;
            case VK_DOWN: return Key::Down;
            }
#else
            if (symbol >= 'a' && symbol <= 'z')
                return static_cast<Key>(static_cast<UInt32>(Key::A) + symbol - 'a');
            if (symbol >= XK_F1 && symbol <= XK_F12)
                return static_cast<Key>(static_cast<UInt32>(Key::F1) + symbol - XK_F1);
            switch (symbol)
            {
            case XK_Escape: return Key::Escape;
            case XK_Tab: return Key::Tab;
            case XK_space: return Key::Space;
            case XK_Shift_L: case XK_Shift_R: return Key::Shift;
            case XK_Control_L: case XK_Control_R: return Key::Control;
            case XK_Alt_L: case XK_Alt_R: return Key::Alt;
            case XK_Return: case XK_KP_Enter: return Key::Enter;
            case XK_Delete: return Key::Delete;
            case XK_BackSpace: return Key::Backspace;
            case XK_minus: case XK_KP_Subtract: return Key::Minus;
            case XK_period: case XK_KP_Decimal: return Key::Period;
            case XK_comma: return Key::Comma;
            case XK_Left: return Key::Left;
            case XK_Right: return Key::Right;
            case XK_Up: return Key::Up;
            case XK_Down: return Key::Down;
            }
#endif
            return Key::Unbound;
        }
    }

    struct Window::Impl
    {
        InputFrame input;
        Cursor shape{};

        void Blur()
        {
            input.LoseFocus();
#ifdef _WIN32
            surrogate = 0;
#else
            for (auto& key : held)
                key = Key::Unbound;
#endif
        }

#ifdef _WIN32
        HWND window{};
        HCURSOR cursor{};
        char32_t surrogate{};
        POINT initialSize{};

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
            case WM_SETCURSOR:
                if (LOWORD(lParam) == HTCLIENT && self->cursor)
                {
                    SetCursor(self->cursor);
                    return TRUE;
                }
                break;
            case WM_CHAR:
            {
                const auto code = static_cast<char32_t>(wParam);
                if (code >= 0xd800 && code <= 0xdbff) self->surrogate = code;
                else
                {
                    if (code >= 0xdc00 && code <= 0xdfff && self->surrogate)
                        state.Type(0x10000 + (self->surrogate - 0xd800) * 1024 + code - 0xdc00);
                    else state.Type(code);
                    self->surrogate = 0;
                }
                return 0;
            }
            case WM_GETMINMAXINFO:
            {
                // The default tracking limit is based on the virtual desktop.
                // Allow the requested client extent on smaller displays.
                auto& limit = reinterpret_cast<MINMAXINFO*>(lParam)->ptMaxTrackSize;
                limit.x = std::max(limit.x, self->initialSize.x);
                limit.y = std::max(limit.y, self->initialSize.y);
                return 0;
            }
            case WM_CLOSE:
                state.quit = true;
                return 0;
            case WM_DESTROY:
                self->window = nullptr;
                state.quit = true;
                return 0;
            case WM_SIZE:
                state.width = wParam == SIZE_MINIMIZED ? 0 : LOWORD(lParam);
                state.height = wParam == SIZE_MINIMIZED ? 0 : HIWORD(lParam);
                if (wParam == SIZE_MINIMIZED)
                    self->Blur();
                return 0;
            case WM_DPICHANGED:
            {
                const auto* rect = reinterpret_cast<const RECT*>(lParam);
                SetWindowPos(handle, nullptr, rect->left, rect->top, rect->right - rect->left,
                             rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            case WM_SETFOCUS:
                state.focused = true;
                return 0;
            case WM_KILLFOCUS:
                self->Blur();
                if (GetCapture() == handle)
                    ReleaseCapture();
                return 0;
            case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
                state.Set(Translate(static_cast<UInt32>(wParam)), message == WM_KEYDOWN || message == WM_SYSKEYDOWN);
                // DefWindowProc handles system shortcuts, including Alt+F4.
                break;
            case WM_LBUTTONDOWN: case WM_MBUTTONDOWN: case WM_RBUTTONDOWN:
            case WM_LBUTTONUP: case WM_MBUTTONUP: case WM_RBUTTONUP:
            {
                const bool down = message == WM_LBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_RBUTTONDOWN;
                const auto key = message == WM_LBUTTONDOWN || message == WM_LBUTTONUP ? Key::MouseLeft :
                                 message == WM_RBUTTONDOWN || message == WM_RBUTTONUP ? Key::MouseRight : Key::MouseMiddle;
                state.MoveTo(static_cast<F32>(GET_X_LPARAM(lParam)), static_cast<F32>(GET_Y_LPARAM(lParam)));
                state.Set(key, down);
                if (down)
                    SetCapture(handle);
                else if (GetCapture() == handle && !state.Down(Key::MouseLeft) &&
                         !state.Down(Key::MouseRight) && !state.Down(Key::MouseMiddle))
                    ReleaseCapture();
                return 0;
            }
            case WM_MOUSEMOVE:
                state.MoveTo(static_cast<F32>(GET_X_LPARAM(lParam)), static_cast<F32>(GET_Y_LPARAM(lParam)));
                return 0;
            case WM_CAPTURECHANGED:
                state.Set(Key::MouseLeft, false);
                state.Set(Key::MouseRight, false);
                state.Set(Key::MouseMiddle, false);
                return 0;
            case WM_MOUSEWHEEL:
                state.wheel += static_cast<F32>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
                return 0;
            }
            return DefWindowProcW(handle, message, wParam, lParam);
        }

        void Open(UInt32 width, UInt32 height, const char* title)
        {
            static const ATOM type = [] {
                WNDCLASSW description{};
                description.lpfnWndProc = Process;
                description.hInstance = GetModuleHandleW(nullptr);
                description.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
                description.lpszClassName = L"NGIN.Platform.Window";
                return RegisterClassW(&description);
            }();
            if (!type)
                throw std::runtime_error("Cannot register the NGIN window class");
            constexpr DWORD style = WS_OVERLAPPEDWINDOW;
            RECT rect{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
            if (!AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem()))
                throw std::runtime_error("Cannot calculate the Win32 client area");
            initialSize = {rect.right - rect.left, rect.bottom - rect.top};
            window = CreateWindowExW(0, MAKEINTRESOURCEW(type), L"", style,
                CW_USEDEFAULT, CW_USEDEFAULT, initialSize.x, initialSize.y,
                nullptr, nullptr, GetModuleHandleW(nullptr), this);
            if (!window)
                throw std::runtime_error("Cannot create the Win32 window");
            // The first WM_GETMINMAXINFO can precede WM_NCCREATE and our
            // instance pointer. Reapply the size once the handler is active.
            if (!SetWindowPos(window, nullptr, 0, 0, initialSize.x, initialSize.y,
                              SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE))
                throw std::runtime_error("Cannot size the Win32 client area");
            SetTitle(title);
            ShowWindow(window, SW_SHOW);
        }

        void SetTitle(const char* title)
        {
            const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, nullptr, 0);
            std::wstring text(static_cast<UIntSize>(size), L'\0');
            if (!size || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title, -1, text.data(), size)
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
        xcb_window_t root{};
        xcb_cursor_t cursors[6]{};
        xcb_keysym_t characters[256][2]{};
        Int32 desktopX{}, desktopY{};
        xcb_atom_t protocols{}, deleteWindow{}, netName{}, utf8{};
        UInt32 width{}, height{};
        bool mapped = false;
        Key layout[256]{};
        Key held[256]{};

        ~Impl()
        {
            if (connection)
                xcb_disconnect(connection);
        }

        // XCB returns malloc-allocated replies and events.
        template<class T>
        static auto Reply(T* value) -> std::unique_ptr<T, decltype(&std::free)>
        {
            if (!value)
                throw std::runtime_error("Missing XCB reply");
            return {value, &std::free};
        }

        auto Atom(const char* name) const -> xcb_atom_t
        {
            const auto request = xcb_intern_atom(connection, 0, static_cast<UInt16>(std::strlen(name)), name);
            return Reply(xcb_intern_atom_reply(connection, request, nullptr))->atom;
        }

        void ReadKeys()
        {
            const auto* setup = xcb_get_setup(connection);
            const auto first = setup->min_keycode;
            const auto count = static_cast<UInt8>(setup->max_keycode - first + 1);
            const auto request = xcb_get_keyboard_mapping(connection, first, count);
            const auto reply = Reply(xcb_get_keyboard_mapping_reply(connection, request, nullptr));
            const auto* symbols = xcb_get_keyboard_mapping_keysyms(reply.get());
            for (UIntSize i = 0; i < count; ++i)
            {
                layout[first + i] = Translate(symbols[i * reply->keysyms_per_keycode]);
                const auto* key = symbols + i * reply->keysyms_per_keycode;
                characters[first + i][0] = key[0];
                characters[first + i][1] = reply->keysyms_per_keycode > 1 && key[1] ? key[1] : key[0];
            }
        }

        void SetTitle(const char* title)
        {
            const auto size = static_cast<UInt32>(std::strlen(title));
            xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_NAME,
                                XCB_ATOM_STRING, 8, size, title);
            xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, netName, utf8, 8, size, title);
            if (xcb_flush(connection) <= 0)
                throw std::runtime_error("Cannot set the X11 window title");
        }

        void Open(UInt32 initialWidth, UInt32 initialHeight, const char* title)
        {
            int screenIndex = 0;
            connection = xcb_connect(nullptr, &screenIndex);
            if (!connection || xcb_connection_has_error(connection))
                throw std::runtime_error("Cannot connect to an X11 display");
            auto screens = xcb_setup_roots_iterator(xcb_get_setup(connection));
            while (screenIndex-- > 0 && screens.rem)
                xcb_screen_next(&screens);
            if (!screens.rem)
                throw std::runtime_error("No X11 screen available");

            width = initialWidth;
            height = initialHeight;
            const auto* screen = screens.data;
            root = screen->root;
            window = xcb_generate_id(connection);
            const UInt32 events = XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_FOCUS_CHANGE |
                XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_BUTTON_PRESS |
                XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION;
            xcb_create_window(connection, XCB_COPY_FROM_PARENT, window, screen->root, 0, 0,
                static_cast<UInt16>(width), static_cast<UInt16>(height), 0,
                XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, XCB_CW_EVENT_MASK, &events);
            protocols = Atom("WM_PROTOCOLS");
            deleteWindow = Atom("WM_DELETE_WINDOW");
            netName = Atom("_NET_WM_NAME");
            utf8 = Atom("UTF8_STRING");
            xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, protocols, XCB_ATOM_ATOM,
                                32, 1, &deleteWindow);
            SetTitle(title);
            ReadKeys();
            if (auto* error = xcb_request_check(connection, xcb_map_window_checked(connection, window)))
            {
                std::free(error);
                throw std::runtime_error("Cannot map the X11 window");
            }
        }

        void KeyEvent(const xcb_key_press_event_t& event, bool down)
        {
            auto& active = held[event.detail];
            if (down)
            {
                if (active == Key::Unbound)
                {
                    if (!(event.state & XCB_MOD_MASK_CONTROL))
                    {
                        auto value = characters[event.detail][(event.state & XCB_MOD_MASK_SHIFT) != 0];
                        if ((event.state & XCB_MOD_MASK_LOCK) && ((value >= 'a' && value <= 'z') ||
                            (value >= 'A' && value <= 'Z'))) value ^= 32;
                        if (value <= 255) input.Type(value);
                        if ((value >> 24) == 1) input.Type(value & 0x00ffffff);
                    }
                    active = layout[event.detail];
                    input.Set(active, true);
                }
                return;
            }
            const auto key = active;
            active = Key::Unbound;
            // Both Shift keys, for example, map to the same action key.
            for (const auto other : held)
                if (other == key)
                    return;
            input.Set(key, false);
        }

        void Pump()
        {
            bool repositioned = false;
            std::unique_ptr<xcb_generic_event_t, decltype(&std::free)> next{xcb_poll_for_event(connection), &std::free};
            while (next)
            {
                const auto event = std::move(next);
                const auto* raw = event.get();
                next.reset(xcb_poll_for_event(connection));
                const auto type = raw->response_type & 0x7f;
                switch (type)
                {
                case 0:
                    throw std::runtime_error("X11 protocol error");
                case XCB_CLIENT_MESSAGE:
                {
                    const auto& message = *reinterpret_cast<const xcb_client_message_event_t*>(raw);
                    if (message.type == protocols && message.format == 32 && message.data.data32[0] == deleteWindow)
                        input.quit = true;
                    break;
                }
                case XCB_DESTROY_NOTIFY: window = 0; input.quit = true; break;
                case XCB_MAP_NOTIFY: mapped = true; repositioned = true; break;
                case XCB_UNMAP_NOTIFY:
                    mapped = false;
                    [[fallthrough]];
                case XCB_FOCUS_OUT:
                    Blur();
                    break;
                case XCB_FOCUS_IN: input.focused = true; break;
                case XCB_CONFIGURE_NOTIFY:
                {
                    const auto& size = *reinterpret_cast<const xcb_configure_notify_event_t*>(raw);
                    repositioned = true;
                    width = size.width;
                    height = size.height;
                    break;
                }
                case XCB_MAPPING_NOTIFY:
                    if (reinterpret_cast<const xcb_mapping_notify_event_t*>(raw)->request == XCB_MAPPING_KEYBOARD)
                        ReadKeys();
                    break;
                case XCB_KEY_PRESS: case XCB_KEY_RELEASE:
                {
                    const auto& key = *reinterpret_cast<const xcb_key_press_event_t*>(raw);
                    // X11 core repeat emits an adjacent release and press at the
                    // same timestamp. Retain the down state across this pair.
                    if (type == XCB_KEY_RELEASE && next && (next->response_type & 0x7f) == XCB_KEY_PRESS)
                    {
                        const auto& following = *reinterpret_cast<const xcb_key_press_event_t*>(next.get());
                        if (key.time == following.time && key.detail == following.detail)
                            break;
                    }
                    KeyEvent(key, type == XCB_KEY_PRESS);
                    break;
                }
                case XCB_BUTTON_PRESS: case XCB_BUTTON_RELEASE:
                {
                    const auto& button = *reinterpret_cast<const xcb_button_press_event_t*>(raw);
                    const bool down = type == XCB_BUTTON_PRESS;
                    input.MoveTo(button.event_x, button.event_y);
                    switch (button.detail)
                    {
                    case XCB_BUTTON_INDEX_1: input.Set(Key::MouseLeft, down); break;
                    case XCB_BUTTON_INDEX_2: input.Set(Key::MouseMiddle, down); break;
                    case XCB_BUTTON_INDEX_3: input.Set(Key::MouseRight, down); break;
                    case XCB_BUTTON_INDEX_4: if (down) input.wheel += 1; break;
                    case XCB_BUTTON_INDEX_5: if (down) input.wheel -= 1; break;
                    }
                    break;
                }
                case XCB_MOTION_NOTIFY:
                {
                    const auto& move = *reinterpret_cast<const xcb_motion_notify_event_t*>(raw);
                    input.MoveTo(move.event_x, move.event_y);
                    break;
                }
                }
            }
            if (xcb_connection_has_error(connection))
                throw std::runtime_error("Lost connection to the X11 display");
            if (mapped && repositioned && window)
            {
                const auto query = xcb_translate_coordinates(connection, window, root, 0, 0);
                auto result = Reply(xcb_translate_coordinates_reply(connection, query, nullptr));
                desktopX = result->dst_x;
                desktopY = result->dst_y;
            }
            input.width = mapped ? width : 0;
            input.height = mapped ? height : 0;
        }
#endif
    };

    Window::Window(UInt32 width, UInt32 height, const char* title) : m_impl(Memory::MakeScoped<Impl>())
    {
        if (!width || !height || width > UINT16_MAX || height > UINT16_MAX || !title)
            throw std::invalid_argument("Invalid native window dimensions or title");
        m_impl->Open(width, height, title);
    }

    Window::~Window() = default;

    void Window::UseMonitorScale()
    {
#ifdef _WIN32
        if (!SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
            throw std::runtime_error("Cannot enable per-monitor DPI on window thread");
#endif
    }

    auto Window::Bounds() const -> WindowBounds
    {
        const auto& surface = *m_impl;
        WindowBounds bounds{0, 0, surface.input.width, surface.input.height};
#ifdef _WIN32
        POINT origin{};
        if (surface.window && ClientToScreen(surface.window, &origin))
        {
            bounds.x = origin.x;
            bounds.y = origin.y;
            bounds.scale = std::max(1.f, F32(GetDpiForWindow(surface.window)) / 96.f);
            bounds.maximized = IsZoomed(surface.window) != 0;
        }
#else
        bounds.x = surface.desktopX;
        bounds.y = surface.desktopY;
#endif
        return bounds;
    }

    void Window::Place(WindowBounds bounds)
    {
        if (!bounds.width || !bounds.height || bounds.width > UINT16_MAX || bounds.height > UINT16_MAX)
            throw std::invalid_argument("Invalid client extent");
        auto& surface = *m_impl;
#ifdef _WIN32
        if (IsIconic(surface.window) || IsZoomed(surface.window)) ShowWindow(surface.window, SW_RESTORE);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        const auto monitor = MonitorFromPoint({bounds.x, bounds.y}, MONITOR_DEFAULTTONEAREST);
        if (!GetMonitorInfoW(monitor, &info)) throw std::runtime_error("Missing desktop work area");
        const auto area = info.rcWork;
        RECT frame{0, 0, LONG(bounds.width), LONG(bounds.height)};
        if (!AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(surface.window)))
            throw std::runtime_error("Cannot calculate window bounds");
        const auto w = std::min(frame.right - frame.left, area.right - area.left);
        const auto h = std::min(frame.bottom - frame.top, area.bottom - area.top);
        const auto x = std::clamp<Int64>(Int64(bounds.x) + frame.left, area.left, area.right - w);
        const auto y = std::clamp<Int64>(Int64(bounds.y) + frame.top, area.top, area.bottom - h);
        if (!SetWindowPos(surface.window, nullptr, int(x), int(y), w, h, SWP_NOZORDER | SWP_NOACTIVATE))
            throw std::runtime_error("Cannot place window");
        if (bounds.maximized) ShowWindow(surface.window, SW_MAXIMIZE);
#else
        const auto geometry = Impl::Reply(xcb_get_geometry_reply(surface.connection,
            xcb_get_geometry(surface.connection, surface.root), nullptr));
        const auto w = std::min<UInt32>(bounds.width, geometry->width);
        const auto h = std::min<UInt32>(bounds.height, geometry->height);
        UInt32 values[] = {std::clamp<UInt32>(UInt32(std::max(0, bounds.x)), 0u, geometry->width - w),
                           std::clamp<UInt32>(UInt32(std::max(0, bounds.y)), 0u, geometry->height - h), w, h};
        xcb_configure_window(surface.connection, surface.window, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y |
                             XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, values);
        if (xcb_flush(surface.connection) <= 0) throw std::runtime_error("Cannot place X11 window");
#endif
    }

    void Window::SetCursorShape(Cursor cursor)
    {
        if (cursor == m_impl->shape || cursor > Cursor::Hand) return;
        m_impl->shape = cursor;
#ifdef _WIN32
        constexpr UInt16 shapes[] = {32512, 32644, 32645, 32646, 32513, 32649};
        m_impl->cursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(shapes[UIntSize(cursor)]));
        POINT pointer{};
        if (GetCursorPos(&pointer) && WindowFromPoint(pointer) == m_impl->window)
            SetCursor(m_impl->cursor);
#else
        auto* connection = m_impl->connection;
        auto& shape = m_impl->cursors[UIntSize(cursor)];
        if (!shape)
        {
            constexpr UInt16 shapes[] = {68, 108, 116, 52, 152, 60};
            const auto code = shapes[UIntSize(cursor)];
            const auto font = xcb_generate_id(connection);
            xcb_open_font(connection, font, 6, "cursor");
            shape = xcb_generate_id(connection);
            xcb_create_glyph_cursor(connection, shape, font, font, code, UInt16(code + 1), 0, 0, 0, 65535, 65535, 65535);
            xcb_close_font(connection, font);
        }
        xcb_change_window_attributes(connection, m_impl->window, XCB_CW_CURSOR, &shape);
        xcb_flush(connection);
#endif
    }

    auto Window::Native() const noexcept -> NativeWindow
    {
#ifdef _WIN32
        return {WindowSystem::Win32, nullptr, reinterpret_cast<UIntPtr>(m_impl->window)};
#else
        return {WindowSystem::Xcb, m_impl->connection, m_impl->window};
#endif
    }

    auto Window::Poll() -> InputFrame
    {
        m_impl->Pump();
        const auto result = m_impl->input;
        m_impl->input.BeginFrame();
        return result;
    }

    void Window::CancelClose() noexcept
    {
        if (m_impl->window) m_impl->input.quit = false;
    }

    void Window::SetTitle(const char* title)
    {
        if (!title)
            throw std::invalid_argument("Missing native window title");
        m_impl->SetTitle(title);
    }
}
