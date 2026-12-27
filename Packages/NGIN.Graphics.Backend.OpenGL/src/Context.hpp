#pragma once

#include <NGIN/Graphics/Backend.hpp>

namespace NGIN::Graphics::OpenGL
{
    // One current context per render thread. Create, use and release the device
    // and its swapchains on that thread, with the XCB windows alive until release.
    class Context final
    {
    public:
        static auto Create() -> Result<std::unique_ptr<Context>>;
        ~Context();

        auto MakeCurrent() -> Result<void>;
        auto CreateSwapchain(const SwapchainDesc&) -> Result<std::unique_ptr<NativeSwapchain>>;

    private:
        Context();
        struct Impl;
        class Swapchain;
        std::unique_ptr<Impl> m_impl;
    };
}
