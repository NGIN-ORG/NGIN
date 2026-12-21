#pragma once

#include <vulkan/vulkan.h>

#if !defined(VK_EXT_swapchain_maintenance1)
#    error "Use Vulkan SDK headers with VK_EXT_swapchain_maintenance1 for present retirement fences"
#endif

namespace NGIN::Graphics::Vulkan::Detail
{
    template<class T>
    [[nodiscard]] constexpr auto Structure(VkStructureType type) -> T
    {
        T result{};
        result.sType = type;
        return result;
    }

    // On a runtime error Vulkan may leave poison in output parameters. Publish
    // single handles to their RAII owners only after the driver reports success.
    template<class Handle, class Function, class... Args>
    [[nodiscard]] auto CreateHandle(Handle& destination, Function function, Args... args) -> VkResult
    {
        Handle handle{};
        const auto status = function(args..., &handle);
        if (status == VK_SUCCESS)
            destination = handle;
        return status;
    }
}
