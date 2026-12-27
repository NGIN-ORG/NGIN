#include "VulkanInternal.hpp"

#if defined(_WIN32)
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#    include <NGIN/Graphics/Backend/Win32Hdr.hpp>
#    include <vulkan/vulkan_win32.h>
#elif defined(__linux__)
#    include <vulkan/vulkan_wayland.h>
#    if __has_include(<xcb/xcb.h>)
#        include <xcb/xcb.h>
#        include <vulkan/vulkan_xcb.h>
#    endif
#endif

namespace NGIN::Graphics::Vulkan::Detail
{
    auto AddSurfaceExtensions(Context& context, std::vector<const char*>& extensions) -> Result<void>
    {
        uint32_t count{};
        if (auto status = vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr); status != VK_SUCCESS)
            return Failure("vkEnumerateInstanceExtensionProperties", status);
        std::vector<VkExtensionProperties> available(count);
        if (auto status = vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data()); status != VK_SUCCESS)
            return Failure("vkEnumerateInstanceExtensionProperties", status);
        const auto enable = [&](WindowSystem platform, const char* name)
        {
            if (std::ranges::any_of(available, [name](const auto& ext) { return std::strcmp(name, ext.extensionName) == 0; }))
            {
                context.windows[static_cast<std::size_t>(platform)] = true;
                extensions.push_back(name);
            }
        };
#if defined(VK_KHR_win32_surface)
        enable(WindowSystem::Win32, VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
#endif
#if defined(VK_KHR_xcb_surface)
        enable(WindowSystem::Xcb, VK_KHR_XCB_SURFACE_EXTENSION_NAME);
#endif
#if defined(VK_KHR_wayland_surface)
        enable(WindowSystem::Wayland, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME);
#endif
        if (extensions.empty())
            return std::unexpected(Error{ErrorCode::Unavailable, "Vulkan loader has no supported window system"});
        // Present fences give an explicit retirement point for outstanding images
        // during resize and shutdown. A rendering timeline cannot prove this.
        extensions.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
        extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        extensions.push_back(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
        if (std::ranges::any_of(available, [](const auto& ext) {
            return std::strcmp(ext.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) == 0;
        }))
            extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
        return {};
    }

    static auto CreateSurface(const Context& context, const NativeWindow& window, VkSurfaceKHR& surface) -> Result<void>
    {
        const auto index = static_cast<std::size_t>(window.system);
        if (index >= context.windows.size() || !context.windows[index])
            return std::unexpected(Error{ErrorCode::Unsupported, "Window system unavailable or device presentation disabled"});
        if (!window.window || (window.system != WindowSystem::Win32 && !window.display))
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Missing native display or window"});
        switch (window.system)
        {
#if defined(VK_KHR_win32_surface)
        case WindowSystem::Win32:
        {
            auto info = Structure<VkWin32SurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);
            info.hinstance = window.display ? static_cast<HINSTANCE>(window.display) : GetModuleHandleW(nullptr);
            info.hwnd = reinterpret_cast<HWND>(window.window);
            return Checked("vkCreateWin32SurfaceKHR", CreateHandle(surface, vkCreateWin32SurfaceKHR, context.instance, &info, nullptr));
        }
#endif
#if defined(VK_KHR_xcb_surface)
        case WindowSystem::Xcb:
        {
            auto info = Structure<VkXcbSurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR);
            info.connection = static_cast<xcb_connection_t*>(window.display);
            info.window = static_cast<xcb_window_t>(window.window);
            return Checked("vkCreateXcbSurfaceKHR", CreateHandle(surface, vkCreateXcbSurfaceKHR, context.instance, &info, nullptr));
        }
#endif
#if defined(VK_KHR_wayland_surface)
        case WindowSystem::Wayland:
        {
            auto info = Structure<VkWaylandSurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR);
            info.display = static_cast<wl_display*>(window.display);
            info.surface = reinterpret_cast<wl_surface*>(window.window);
            return Checked("vkCreateWaylandSurfaceKHR", CreateHandle(surface, vkCreateWaylandSurfaceKHR, context.instance, &info, nullptr));
        }
#endif
        default:
            return std::unexpected(Error{ErrorCode::Unsupported, "Unsupported Vulkan window type"});
        }
    }

    struct SwapchainData final
    {
        struct Image final
        {
            VkImage handle{};
            VkImageView view{};
            VkSemaphore ready{};
            VkFence retired{};
            bool pending = false;
        };

        std::shared_ptr<Context> context;
        VkSurfaceKHR surface{};
        VkSwapchainKHR chain{};
        VkFence acquired{};
        bool acquirePending{};
        std::vector<Image> images;
        TextureDesc desc;

        ~SwapchainData()
        {
            const auto device = context->device;
            if (acquirePending)
                vkWaitForFences(device, 1, &acquired, VK_TRUE, UINT64_MAX);
            for (auto& image : images)
            {
                if (image.pending)
                    vkWaitForFences(device, 1, &image.retired, VK_TRUE, UINT64_MAX);
                vkDestroySemaphore(device, image.ready, nullptr);
                vkDestroyFence(device, image.retired, nullptr);
                vkDestroyImageView(device, image.view, nullptr);
            }
            vkDestroyFence(device, acquired, nullptr);
            if (chain)
                vkDestroySwapchainKHR(device, chain, nullptr);
            if (surface)
                vkDestroySurfaceKHR(context->instance, surface, nullptr);
        }
    };

    namespace
    {
        class Swapchain final : public NativeSwapchain
        {
        public:
            explicit Swapchain(std::shared_ptr<Context> context)
            {
                m_data->context = std::move(context);
            }

            auto Initialize(const SwapchainDesc& desc) -> Result<void>
            {
                auto& chain = *m_data;
                const auto& context = *chain.context;
                const auto physical = context.physical;
                const auto device = context.device;
                if (desc.scRgb)
                {
#if defined(_WIN32)
                    if (desc.window.system != WindowSystem::Win32)
                        return std::unexpected(Error{ErrorCode::Unsupported, "scRGB requires a Windows display"});
                    if (auto result = Graphics::Detail::CheckHdrOutput(reinterpret_cast<HWND>(desc.window.window)); !result)
                        return result;
#else
                    return std::unexpected(Error{ErrorCode::Unsupported, "scRGB requires a Windows display"});
#endif
                }
                if (auto result = CreateSurface(context, desc.window, chain.surface); !result)
                    return result;
                VkBool32 supported{};
                if (auto status = vkGetPhysicalDeviceSurfaceSupportKHR(physical, context.family, chain.surface, &supported);
                    status != VK_SUCCESS)
                    return Failure("vkGetPhysicalDeviceSurfaceSupportKHR", status);
                if (!supported)
                    return std::unexpected(Error{ErrorCode::Unsupported, "Graphics queue cannot present to this surface"});

                VkSurfaceCapabilitiesKHR caps{};
                if (auto status = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, chain.surface, &caps); status != VK_SUCCESS)
                    return Failure("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", status);
                auto size = caps.currentExtent;
                if (size.width == UINT32_MAX)
                {
                    size.width = std::clamp(desc.width, caps.minImageExtent.width, caps.maxImageExtent.width);
                    size.height = std::clamp(desc.height, caps.minImageExtent.height, caps.maxImageExtent.height);
                }
                if (!size.width || !size.height)
                    return std::unexpected(Error{ErrorCode::Unavailable, "Cannot present to a minimized surface"});

                uint32_t count{};
                if (auto status = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, chain.surface, &count, nullptr); status != VK_SUCCESS)
                    return Failure("vkGetPhysicalDeviceSurfaceFormatsKHR", status);
                std::vector<VkSurfaceFormatKHR> formats(count);
                if (auto status = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, chain.surface, &count, formats.data()); status != VK_SUCCESS)
                    return Failure("vkGetPhysicalDeviceSurfaceFormatsKHR", status);
                const auto format = std::ranges::find_if(formats, [&](const auto& candidate)
                {
                    if (desc.scRgb)
                        return candidate.colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT &&
                               candidate.format == VK_FORMAT_R16G16B16A16_SFLOAT;
                    return candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
                           (candidate.format == VK_FORMAT_B8G8R8A8_UNORM || candidate.format == VK_FORMAT_R8G8B8A8_UNORM);
                });
                if (format == formats.end())
                    return std::unexpected(Error{ErrorCode::Unsupported, "Surface requires an unsupported display format"});

                auto mode = VK_PRESENT_MODE_FIFO_KHR;
                if (!desc.vsync)
                {
                    if (auto status = vkGetPhysicalDeviceSurfacePresentModesKHR(physical, chain.surface, &count, nullptr); status != VK_SUCCESS)
                        return Failure("vkGetPhysicalDeviceSurfacePresentModesKHR", status);
                    std::vector<VkPresentModeKHR> modes(count);
                    if (auto status = vkGetPhysicalDeviceSurfacePresentModesKHR(physical, chain.surface, &count, modes.data()); status != VK_SUCCESS)
                        return Failure("vkGetPhysicalDeviceSurfacePresentModesKHR", status);
                    for (auto preferred : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
                        if (std::ranges::find(modes, preferred) != modes.end())
                        {
                            mode = preferred;
                            break;
                        }
                }
                auto info = Structure<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
                info.surface = chain.surface;
                info.minImageCount = std::max(caps.minImageCount, 3u);
                if (caps.maxImageCount)
                    info.minImageCount = std::min(caps.maxImageCount, info.minImageCount);
                info.imageExtent = size;
                info.imageFormat = format->format;
                info.imageColorSpace = format->colorSpace;
                info.imageArrayLayers = 1;
                info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
                info.preTransform = caps.currentTransform;
                info.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(caps.supportedCompositeAlpha & (0u - caps.supportedCompositeAlpha));
                info.presentMode = mode;
                info.clipped = VK_TRUE;
                if (auto status = CreateHandle(chain.chain, vkCreateSwapchainKHR, device, &info, nullptr); status != VK_SUCCESS)
                    return Failure("vkCreateSwapchainKHR", status);
                chain.desc = {size.width, size.height, desc.scRgb ? Format::RGBA16Float :
                              format->format == VK_FORMAT_B8G8R8A8_UNORM ? Format::BGRA8 : Format::RGBA8,
                              "Vulkan swapchain image"};

                if (auto status = vkGetSwapchainImagesKHR(device, chain.chain, &count, nullptr); status != VK_SUCCESS)
                    return Failure("vkGetSwapchainImagesKHR", status);
                std::vector<VkImage> images(count);
                if (auto status = vkGetSwapchainImagesKHR(device, chain.chain, &count, images.data()); status != VK_SUCCESS)
                    return Failure("vkGetSwapchainImagesKHR", status);
                auto fence = Structure<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
                if (auto status = CreateHandle(chain.acquired, vkCreateFence, device, &fence, nullptr); status != VK_SUCCESS)
                    return Failure("vkCreateFence", status);
                chain.images.resize(count);
                for (uint32_t i = 0; i < count; ++i)
                {
                    auto& image = chain.images[i];
                    image.handle = images[i];
                    auto view = Structure<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
                    view.image = image.handle;
                    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
                    view.format = info.imageFormat;
                    view.subresourceRange = ColorRange;
                    if (auto status = CreateHandle(image.view, vkCreateImageView, device, &view, nullptr); status != VK_SUCCESS)
                        return Failure("vkCreateImageView", status);
                    auto semaphore = Structure<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
                    if (auto status = CreateHandle(image.ready, vkCreateSemaphore, device, &semaphore, nullptr); status != VK_SUCCESS)
                        return Failure("vkCreateSemaphore", status);
                    if (auto status = CreateHandle(image.retired, vkCreateFence, device, &fence, nullptr); status != VK_SUCCESS)
                        return Failure("vkCreateFence", status);
                }
                return {};
            }

            auto Acquire() -> Result<NativeImage> override
            {
                // A failed present can leave a borrowed image and a signaled
                // binary semaphore. Never reuse that chain, even after OOM.
                if (m_borrowed)
                    return std::unexpected(Error{ErrorCode::SurfaceChanged, "Recreate the Vulkan swapchain after presentation failed"});
                auto& chain = *m_data;
                const auto device = chain.context->device;
                const auto status = vkAcquireNextImageKHR(device, chain.chain, 1'000'000'000, VK_NULL_HANDLE, chain.acquired, &m_index);
                if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR)
                    return Failure("vkAcquireNextImageKHR", status);
                m_borrowed = true;
                chain.acquirePending = true;
                auto& image = chain.images[m_index];
                const std::array fences{chain.acquired, image.retired};
                const auto n = image.pending ? 2u : 1u;
                if (auto result = vkWaitForFences(device, n, fences.data(), VK_TRUE, UINT64_MAX); result != VK_SUCCESS)
                    return Failure("vkWaitForFences (acquired image)", result);
                chain.acquirePending = false;
                const auto initial = image.pending ? Access::Present : Access::Undefined;
                image.pending = false;
                if (auto result = vkResetFences(device, n, fences.data()); result != VK_SUCCESS)
                    return Failure("vkResetFences (acquired image)", result);
                auto texture = std::make_unique<Texture>(chain.context);
                texture->swapchain = m_data;
                texture->handle = image.handle;
                texture->view = image.view;
                texture->format = chain.desc.format;
                texture->extent = {chain.desc.width, chain.desc.height};
                return NativeImage{std::move(texture), chain.desc, initial};
            }

            auto Present() -> Result<void> override
            {
                auto& chain = *m_data;
                const auto queue = chain.context->queues[0].handle;
                auto& image = chain.images[m_index];
                // Queue submission and presentation are serialized by the public device.
                // Convert the preceding graphics submission to the binary wait required by WSI.
                auto signal = Structure<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
                signal.semaphore = image.ready;
                signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
                auto submit = Structure<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
                submit.signalSemaphoreInfoCount = 1;
                submit.pSignalSemaphoreInfos = &signal;
                if (auto status = vkQueueSubmit2(queue, 1, &submit, VK_NULL_HANDLE); status != VK_SUCCESS)
                    return Failure("vkQueueSubmit2 (presentation)", status);
                auto retirement = Structure<VkSwapchainPresentFenceInfoEXT>(VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT);
                retirement.swapchainCount = 1;
                retirement.pFences = &image.retired;
                auto present = Structure<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
                present.pNext = &retirement;
                present.waitSemaphoreCount = 1;
                present.pWaitSemaphores = &image.ready;
                present.swapchainCount = 1;
                present.pSwapchains = &chain.chain;
                present.pImageIndices = &m_index;
                const auto status = vkQueuePresentKHR(queue, &present);
                // WSI still enqueues the wait and fence when it rejects an
                // out-of-date or lost surface. Other failures may skip both.
                if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR &&
                    status != VK_ERROR_OUT_OF_DATE_KHR && status != VK_ERROR_SURFACE_LOST_KHR)
                {
                    // The signal may be pending even if the presentation was never queued.
                    vkQueueWaitIdle(queue);
                    return Failure("vkQueuePresentKHR", status);
                }
                image.pending = true;
                if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR)
                    return Failure("vkQueuePresentKHR", status);
                m_borrowed = false;
                return {};
            }

        private:
            std::shared_ptr<SwapchainData> m_data = std::make_shared<SwapchainData>();
            uint32_t m_index{};
            bool m_borrowed{};
        };
    }

    auto VulkanBackend::CreateSwapchain(const SwapchainDesc& desc) -> Result<std::unique_ptr<NativeSwapchain>>
    {
        auto swapchain = std::make_unique<Swapchain>(m_context);
        if (auto result = swapchain->Initialize(desc); !result)
            return std::unexpected(result.error());
        return swapchain;
    }
}
