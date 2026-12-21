#include "VulkanInternal.hpp"

namespace NGIN::Graphics::Vulkan::Detail
{
    namespace
    {
        // Vulkan expects the exact bytes previously returned by vkGetPipelineCacheData.
        // Include size, driver version and an integrity check outside that opaque blob.
        struct CacheHeader
        {
            uint64_t size;
            uint32_t driverVersion;
            uint32_t checksum;
        };
        static_assert(sizeof(CacheHeader) == 16);

        auto Checksum(std::span<const std::byte> bytes) -> uint32_t
        {
            uint32_t result = 2166136261u;
            for (auto byte : bytes)
                result = (result ^ std::to_integer<uint32_t>(byte)) * 16777619u;
            return result;
        }

        auto Compatible(std::span<const std::byte> data, const VkPhysicalDeviceProperties& adapter) -> bool
        {
            CacheHeader header{};
            VkPipelineCacheHeaderVersionOne native{};
            if (data.size() < sizeof(header) + sizeof(native))
                return false;
            std::memcpy(&header, data.data(), sizeof(header));
            const auto payload = data.subspan(sizeof(header));
            std::memcpy(&native, payload.data(), sizeof(native));
            return header.size == payload.size() && header.driverVersion == adapter.driverVersion &&
                   native.headerSize == sizeof(native) && native.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
                   native.vendorID == adapter.vendorID && native.deviceID == adapter.deviceID &&
                   std::memcmp(native.pipelineCacheUUID, adapter.pipelineCacheUUID, VK_UUID_SIZE) == 0 &&
                   header.checksum == Checksum(payload);
        }
    }

    auto VulkanBackend::CreateCache(std::span<const std::byte> data) -> Result<void>
    {
        auto create = Structure<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
        if (Compatible(data, m_context->properties))
        {
            const auto payload = data.subspan(sizeof(CacheHeader));
            create.initialDataSize = payload.size();
            create.pInitialData = payload.data();
            const auto status = CreateHandle(m_context->cache, vkCreatePipelineCache, m_context->device, &create, nullptr);
            if (status == VK_SUCCESS)
            {
                m_context->info.cacheRestored = true;
                return {};
            }
            if (status == VK_ERROR_DEVICE_LOST || status == VK_ERROR_OUT_OF_HOST_MEMORY || status == VK_ERROR_OUT_OF_DEVICE_MEMORY)
                return Failure("vkCreatePipelineCache", status);
            create.initialDataSize = 0;
            create.pInitialData = nullptr;
        }
        return Checked("vkCreatePipelineCache", CreateHandle(m_context->cache, vkCreatePipelineCache, m_context->device, &create, nullptr));
    }

    auto VulkanBackend::PipelineCache() -> Result<std::vector<std::byte>>
    {
        // Prevent pipeline creation from growing the blob between the two calls.
        std::unique_lock lock(m_context->cacheMutex);
        std::size_t size{};
        if (auto status = vkGetPipelineCacheData(m_context->device, m_context->cache, &size, nullptr); status != VK_SUCCESS)
            return Failure("vkGetPipelineCacheData (size)", status);
        if (size > std::numeric_limits<std::size_t>::max() - sizeof(CacheHeader))
            return Failure("Pipeline cache size", VK_ERROR_OUT_OF_HOST_MEMORY);
        std::vector<std::byte> result(sizeof(CacheHeader) + size);
        if (auto status = vkGetPipelineCacheData(m_context->device, m_context->cache, &size, result.data() + sizeof(CacheHeader));
            status != VK_SUCCESS)
            return Failure("vkGetPipelineCacheData", status);
        lock.unlock();
        result.resize(sizeof(CacheHeader) + size);
        const CacheHeader header{size, m_context->properties.driverVersion, Checksum(std::span(result).subspan(sizeof(CacheHeader)))};
        std::memcpy(result.data(), &header, sizeof(header));
        return result;
    }
}
