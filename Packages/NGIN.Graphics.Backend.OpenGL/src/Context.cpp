#include "Context.hpp"
#include "Internal.hpp"

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <GL/glx.h>
#include <xcb/xcb.h>

namespace NGIN::Graphics::OpenGL
{
    namespace
    {
        // An unsupported profile can raise an asynchronous X error in addition
        // to returning null. Scope the process-wide handler to setup/teardown and
        // forward unrelated displays to the host. Never sync on the frame path.
        class SetupErrors final
        {
        public:
            explicit SetupErrors(Display* display)
            {
                s_display = display;
                s_error = 0;
                s_previous = XSetErrorHandler(Handle);
            }

            ~SetupErrors()
            {
                XSetErrorHandler(s_previous.load());
                s_display = nullptr;
            }

            auto Failed() const -> bool
            {
                XSync(s_display, False);
                return s_error != 0;
            }

        private:
            static auto Handle(Display* display, XErrorEvent* event) -> int
            {
                if (display != s_display)
                {
                    if (const auto previous = s_previous.load()) return previous(display, event);
                    return 0;
                }
                s_error = event->error_code;
                return 0;
            }

            static inline std::mutex s_mutex;
            static inline std::atomic<XErrorHandler> s_previous{};
            static inline thread_local Display* s_display{};
            static inline thread_local int s_error{};
            std::lock_guard<std::mutex> m_lock{s_mutex};
        };

        template<class T>
        auto Function(const char* name) -> T
        {
            return reinterpret_cast<T>(glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
        }

        auto HasExtension(Display* display, std::string_view name) -> bool
        {
            const auto* extensions = glXQueryExtensionsString(display, DefaultScreen(display));
            if (!extensions) return false;
            std::string_view remaining(extensions);
            while (!remaining.empty())
            {
                const auto end = remaining.find(' ');
                if (remaining.substr(0, end) == name) return true;
                if (end == remaining.npos) break;
                remaining.remove_prefix(end + 1);
            }
            return false;
        }

        auto ChooseConfig(Display* display) -> GLXFBConfig
        {
            // NGIN.Platform creates windows with the default screen's root visual.
            const auto screen = DefaultScreen(display);
            const auto visual = XVisualIDFromVisual(DefaultVisual(display, screen));
            constexpr int attributes[]{GLX_X_RENDERABLE, True, GLX_RENDER_TYPE, GLX_RGBA_BIT,
                                       GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT | GLX_PBUFFER_BIT,
                                       GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8,
                                       GLX_DOUBLEBUFFER, True, None};
            int count{};
            auto* choices = glXChooseFBConfig(display, screen, attributes, &count);
            GLXFBConfig selected{};
            for (int i = 0; i < count; ++i)
            {
                int id{};
                if (!glXGetFBConfigAttrib(display, choices[i], GLX_VISUAL_ID, &id) &&
                    static_cast<VisualID>(id) == visual)
                {
                    selected = choices[i];
                    break;
                }
            }
            XFree(choices);
            return selected;
        }
    }

    // libOpenGL may only export core symbols through GL 4.5.
    auto ResolveDrawCount() -> PFNGLMULTIDRAWELEMENTSINDIRECTCOUNTPROC
    {
        return Function<PFNGLMULTIDRAWELEMENTSINDIRECTCOUNTPROC>("glMultiDrawElementsIndirectCount");
    }

    struct Context::Impl
    {
        Display* display = XOpenDisplay(nullptr);
        GLXFBConfig config{};
        GLXContext context{};
        GLXPbuffer hidden{};

        ~Impl()
        {
            if (!display) return;
            if (context)
            {
                if (glXGetCurrentContext() == context)
                    glXMakeContextCurrent(display, None, None, nullptr);
                glXDestroyContext(display, context);
            }
            if (hidden) glXDestroyPbuffer(display, hidden);
            XCloseDisplay(display);
        }

        auto Bind(GLXDrawable drawable) const -> Result<void>
        {
            if (glXGetCurrentContext() == context && glXGetCurrentDrawable() == drawable) return {};
            if (!glXMakeContextCurrent(display, drawable, drawable, context))
                return std::unexpected(Error{ErrorCode::Unavailable, "Cannot bind GLX drawable on this thread"});
            return {};
        }
    };

    Context::Context() : m_impl(std::make_unique<Impl>()) {}
    Context::~Context() = default;

    auto Context::Create() -> Result<std::unique_ptr<Context>>
    {
        auto result = std::unique_ptr<Context>(new Context);
        auto& state = *result->m_impl;
        auto* display = state.display;
        if (!display)
            return std::unexpected(Error{ErrorCode::Unavailable, "OpenGL requires an X11 or XWayland DISPLAY"});
        int major{}, minor{};
        if (!glXQueryVersion(display, &major, &minor) || major < 1 || (major == 1 && minor < 3) ||
            !HasExtension(display, "GLX_ARB_create_context_profile"))
            return std::unexpected(Error{ErrorCode::Unsupported, "GLX with core profile creation unavailable"});
        const auto create = Function<PFNGLXCREATECONTEXTATTRIBSARBPROC>("glXCreateContextAttribsARB");
        state.config = ChooseConfig(display);
        if (!create || !state.config)
            return std::unexpected(Error{ErrorCode::Unsupported, "No compatible double-buffered GLX configuration"});

        SetupErrors errors(display);
        constexpr int profile[]{GLX_CONTEXT_MAJOR_VERSION_ARB, 4, GLX_CONTEXT_MINOR_VERSION_ARB, 6,
                                GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB, None};
        state.context = create(display, state.config, nullptr, True, profile);
        if (errors.Failed() || !state.context)
            return std::unexpected(Error{ErrorCode::Unsupported, "OpenGL 4.6 core context unavailable"});

        constexpr int extent[]{GLX_PBUFFER_WIDTH, 1, GLX_PBUFFER_HEIGHT, 1, None};
        const auto hidden = glXCreatePbuffer(display, state.config, extent);
        if (errors.Failed() || !hidden)
            return std::unexpected(Error{ErrorCode::Unavailable, "Cannot create GLX offscreen drawable"});
        state.hidden = hidden;
        if (auto bound = result->MakeCurrent(); !bound) return std::unexpected(bound.error());
        if (errors.Failed())
            return std::unexpected(Error{ErrorCode::Unavailable, "Cannot bind GLX offscreen drawable"});
        return result;
    }

    auto Context::MakeCurrent() -> Result<void>
    {
        // Keep the presentation drawable bound between frames.
        if (glXGetCurrentContext() == m_impl->context) return {};
        return m_impl->Bind(m_impl->hidden);
    }

    class Context::Swapchain final : public NativeSwapchain
    {
    public:
        explicit Swapchain(Impl& state) : m_state(state) {}

        ~Swapchain() override
        {
            if (!m_window) return;
            // DestroyNotify or a disconnect on the separate platform connection
            // may already have retired the X11 window on the server.
            SetupErrors errors(m_state.display);
            glDeleteFramebuffers(1, &m_read);
            glDeleteTextures(1, &m_color);
            if (glXGetCurrentDrawable() == m_window)
                static_cast<void>(m_state.Bind(m_state.hidden));
            glXDestroyWindow(m_state.display, m_window);
            // Host code may disconnect its separate XCB client immediately
            // after releasing the chain. Retire our GLX window on the server first.
            static_cast<void>(errors.Failed());
        }

        auto Initialize(const SwapchainDesc& desc) -> Result<void>
        {
            auto* display = m_state.display;
            auto* connection = static_cast<xcb_connection_t*>(desc.window.display);
            const auto window = static_cast<xcb_window_t>(desc.window.window);
            // This round trip also orders the platform connection's window
            // creation before use of the XID on the private GLX connection.
            const auto request = xcb_get_window_attributes(connection, window);
            const std::unique_ptr<xcb_get_window_attributes_reply_t, decltype(&std::free)> attributes(
                xcb_get_window_attributes_reply(connection, request, nullptr), &std::free);
            if (!attributes || attributes->visual != XVisualIDFromVisual(DefaultVisual(display, DefaultScreen(display))))
                return std::unexpected(Error{ErrorCode::Unsupported, "Expected an XCB window with the root visual"});

            SetupErrors errors(display);
            const auto native = glXCreateWindow(display, m_state.config, window, nullptr);
            if (errors.Failed() || !native)
                return std::unexpected(Error{ErrorCode::Unavailable, "Cannot create GLX window on DISPLAY"});
            m_window = native;
            if (auto bound = m_state.Bind(m_window); !bound) return bound;
            if (errors.Failed())
                return std::unexpected(Error{ErrorCode::Unavailable, "Cannot bind GLX window on DISPLAY"});

            if (HasExtension(display, "GLX_EXT_swap_control"))
            {
                if (const auto set = Function<PFNGLXSWAPINTERVALEXTPROC>("glXSwapIntervalEXT"))
                    set(display, m_window, desc.vsync ? 1 : 0);
            }
            else if (HasExtension(display, "GLX_MESA_swap_control"))
            {
                if (const auto set = Function<PFNGLXSWAPINTERVALMESAPROC>("glXSwapIntervalMESA"))
                    set(desc.vsync ? 1u : 0u);
            }

            m_desc = {desc.width, desc.height, Format::RGBA8, "OpenGL swapchain image"};
            glCreateTextures(GL_TEXTURE_2D, 1, &m_color);
            glTextureStorage2D(m_color, 1, GL_RGBA8, static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height));
            glCreateFramebuffers(1, &m_read);
            glNamedFramebufferTexture(m_read, GL_COLOR_ATTACHMENT0, m_color, 0);
            const auto status = glCheckNamedFramebufferStatus(m_read, GL_READ_FRAMEBUFFER);
            if (const auto error = glGetError(); error || status != GL_FRAMEBUFFER_COMPLETE)
                return std::unexpected(Error{ErrorCode::BackendFailure, "Cannot allocate OpenGL swapchain", error});
            return {};
        }

        auto Acquire() -> Result<NativeImage> override
        {
            // The public image pins this chain. All writes and the final blit
            // are ordered on the same queue, so no per-frame GPU allocation or wait.
            auto texture = std::make_unique<TextureResource>();
            texture->id = m_color;
            texture->owned = false;
            texture->desc = m_desc;
            return NativeImage{std::move(texture), m_desc, Access::Undefined};
        }

        auto Present() -> Result<void> override
        {
            if (auto bound = m_state.Bind(m_window); !bound) return bound;
            const auto width = static_cast<GLint>(m_desc.width);
            const auto height = static_cast<GLint>(m_desc.height);
            glDisable(GL_SCISSOR_TEST);
            // Render textures store the top row at y=0. GLX displays y=0 at the bottom.
            glBlitNamedFramebuffer(m_read, 0, 0, 0, width, height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            if (const auto error = glGetError())
                return std::unexpected(Error{ErrorCode::BackendFailure, "OpenGL presentation blit failed", error});
            glXSwapBuffers(m_state.display, m_window);
            return {};
        }

    private:
        Impl& m_state;
        GLXWindow m_window{};
        GLuint m_color{}, m_read{};
        TextureDesc m_desc;
    };

    auto Context::CreateSwapchain(const SwapchainDesc& desc) -> Result<std::unique_ptr<NativeSwapchain>>
    {
        if (desc.window.system != WindowSystem::Xcb)
            return std::unexpected(Error{ErrorCode::Unsupported, "GLX presentation requires XCB"});
        if (!desc.window.display || !desc.window.window || desc.window.window > UINT32_MAX ||
            !desc.width || !desc.height || desc.width > UINT16_MAX || desc.height > UINT16_MAX)
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Invalid GLX window or extent"});
        auto chain = std::make_unique<Swapchain>(*m_impl);
        if (auto initialized = chain->Initialize(desc); !initialized) return std::unexpected(initialized.error());
        return chain;
    }
}
