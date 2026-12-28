#pragma once

#include "Native.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <vector>

namespace NGIN::Graphics::Vulkan::Detail
{
    class MemoryPool;

    // Buffers and optimal images have separate pages to satisfy bufferImageGranularity.
    // The device owns the pool. Each resource owns one non-moving slice of a page.
    class Allocation final
    {
        friend class MemoryPool;

    public:
        Allocation() = default;
        Allocation(const Allocation&) = delete;
        auto operator=(const Allocation&) -> Allocation& = delete;
        ~Allocation();

        [[nodiscard]] auto Data() const -> std::byte*;
        [[nodiscard]] auto Synchronize(bool flush) const -> VkResult;

    private:
        struct Page final
        {
            VkDevice device{};
            VkDeviceMemory memory{};
            VkDeviceSize capacity{};
            uint32_t type{};
            bool images{};
            bool addressable{};
            bool dedicated{};
            bool coherent{};
            void* mapped{};
            std::vector<Allocation*> slices;

            ~Page()
            {
                if (mapped)
                    vkUnmapMemory(device, memory);
                if (memory)
                    vkFreeMemory(device, memory, nullptr);
            }
        };

        MemoryPool* m_owner{};
        Page* m_page{};
        VkDeviceSize m_offset{};
        VkDeviceSize m_size{};
    };

    class MemoryPool final
    {
        friend class Allocation;
        using Page = Allocation::Page;

    public:
        void Initialize(VkPhysicalDevice physical, VkDevice device, VkDeviceSize atom)
        {
            vkGetPhysicalDeviceMemoryProperties(physical, &m_properties);
            m_device = device;
            m_atom = atom;
        }

        // Exactly one of buffer and image is supplied.
        [[nodiscard]] auto Bind(Allocation& allocation, VkBuffer buffer, VkImage image,
                                VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred,
                                bool addressable = false) -> VkResult
        {
            auto dedicated = Structure<VkMemoryDedicatedRequirements>(VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS);
            auto info = Structure<VkMemoryRequirements2>(VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2);
            info.pNext = &dedicated;
            if (buffer)
            {
                auto source = Structure<VkBufferMemoryRequirementsInfo2>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2);
                source.buffer = buffer;
                vkGetBufferMemoryRequirements2(m_device, &source, &info);
            }
            else
            {
                auto source = Structure<VkImageMemoryRequirementsInfo2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2);
                source.image = image;
                vkGetImageMemoryRequirements2(m_device, &source, &info);
            }

            const auto& requirements = info.memoryRequirements;
            uint32_t type = VK_MAX_MEMORY_TYPES;
            int score = -1;
            for (uint32_t i = 0; i < m_properties.memoryTypeCount; ++i)
            {
                const auto flags = m_properties.memoryTypes[i].propertyFlags;
                if (!(requirements.memoryTypeBits & (1u << i)) || (flags & required) != required)
                    continue;
                if (const auto rank = std::popcount(flags & preferred); rank > score)
                {
                    type = i;
                    score = rank;
                }
            }
            if (type == VK_MAX_MEMORY_TYPES)
                return VK_ERROR_FEATURE_NOT_PRESENT;

            const bool mapped = (required & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
            const bool coherent = (m_properties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
            // Do not share a noncoherent atom with another mapped allocation.
            const auto atom = mapped && !coherent ? m_atom : VkDeviceSize{1};
            const auto alignment = std::max(requirements.alignment, atom);
            constexpr VkDeviceSize pageSize = 8 * 1024 * 1024;
            const bool ownPage = dedicated.requiresDedicatedAllocation || dedicated.prefersDedicatedAllocation ||
                                 requirements.size > pageSize / 2;
            const auto size = ownPage ? requirements.size : Align(requirements.size, atom);
            std::scoped_lock lock(m_mutex);
            if (!ownPage)
            {
                for (auto& page : m_pages)
                {
                    if (page.dedicated || page.type != type || page.images != (image != VK_NULL_HANDLE) ||
                        (page.mapped != nullptr) != mapped || page.addressable != addressable)
                        continue;
                    VkDeviceSize offset = 0;
                    for (auto it = page.slices.begin(); ; ++it)
                    {
                        const auto end = it == page.slices.end() ? page.capacity : (*it)->m_offset;
                        if (offset <= end && size <= end - offset)
                        {
                            page.slices.insert(it, &allocation);
                            return Attach(allocation, page, offset, size, buffer, image);
                        }
                        if (it == page.slices.end())
                            break;
                        offset = Align((*it)->m_offset + (*it)->m_size, alignment);
                    }
                }
            }

            auto& page = m_pages.emplace_back();
            page.device = m_device;
            page.type = type;
            page.images = image != VK_NULL_HANDLE;
            page.addressable = addressable;
            page.dedicated = ownPage;
            page.coherent = coherent;
            page.capacity = ownPage ? size : pageSize;
            auto origin = Structure<VkMemoryDedicatedAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO);
            origin.buffer = buffer;
            origin.image = image;
            auto request = Structure<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
            request.pNext = ownPage ? &origin : nullptr;
            auto flags = Structure<VkMemoryAllocateFlagsInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO);
            if (addressable)
            {
                flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
                flags.pNext = request.pNext;
                request.pNext = &flags;
            }
            request.memoryTypeIndex = type;
            request.allocationSize = page.capacity;
            auto status = CreateHandle(page.memory, vkAllocateMemory, m_device, &request, nullptr);
            if (status == VK_SUCCESS && mapped)
                status = CreateHandle(page.mapped, vkMapMemory, m_device, page.memory, 0, VK_WHOLE_SIZE, 0);
            if (status != VK_SUCCESS)
            {
                m_pages.pop_back();
                return status;
            }
            page.slices.push_back(&allocation);
            return Attach(allocation, page, 0, size, buffer, image);
        }

        void Clear()
        {
            m_pages.clear();
        }

    private:
        static constexpr auto Align(VkDeviceSize n, VkDeviceSize alignment) -> VkDeviceSize
        {
            return (n + alignment - 1) & ~(alignment - 1);
        }

        auto Attach(Allocation& allocation, Page& page, VkDeviceSize offset, VkDeviceSize size,
                    VkBuffer buffer, VkImage image) -> VkResult
        {
            allocation.m_owner = this;
            allocation.m_page = &page;
            allocation.m_offset = offset;
            allocation.m_size = size;
            if (buffer)
                return vkBindBufferMemory(m_device, buffer, page.memory, offset);
            return vkBindImageMemory(m_device, image, page.memory, offset);
        }

        void Release(Allocation& allocation)
        {
            std::scoped_lock lock(m_mutex);
            auto* page = allocation.m_page;
            std::erase(page->slices, &allocation);
            if (page->slices.empty())
                m_pages.remove_if([page](const Page& candidate) { return &candidate == page; });
        }

        VkDevice m_device{};
        VkPhysicalDeviceMemoryProperties m_properties{};
        VkDeviceSize m_atom{};
        std::list<Page> m_pages;
        std::mutex m_mutex;
    };

    inline Allocation::~Allocation()
    {
        if (m_owner)
            m_owner->Release(*this);
    }

    inline auto Allocation::Data() const -> std::byte*
    {
        return static_cast<std::byte*>(m_page->mapped) + m_offset;
    }

    inline auto Allocation::Synchronize(bool flush) const -> VkResult
    {
        if (m_page->coherent)
            return VK_SUCCESS;
        auto range = Structure<VkMappedMemoryRange>(VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE);
        range.memory = m_page->memory;
        range.offset = m_offset;
        range.size = m_size;
        if (flush)
            return vkFlushMappedMemoryRanges(m_page->device, 1, &range);
        return vkInvalidateMappedMemoryRanges(m_page->device, 1, &range);
    }
}
