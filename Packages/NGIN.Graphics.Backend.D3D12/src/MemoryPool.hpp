#pragma once

#include "D3D12Internal.hpp"

#include <algorithm>
#include <atomic>

namespace NGIN::Graphics::D3D12::Detail
{
    // One bit per standard 64 KiB placement block. Separate heap classes
    // preserve tier-1 restrictions on mixing buffers and render targets.
    struct HeapPage
    {
        ComPtr<ID3D12Heap> heap;
        D3D12_HEAP_TYPE type{};
        D3D12_HEAP_FLAGS flags{};
        std::atomic<UINT64> occupied{};
    };

    struct HeapLease
    {
        std::shared_ptr<HeapPage> page;
        UINT64 mask = 0;
        ~HeapLease()
        {
            if (page)
                page->occupied.fetch_and(~mask);
        }
    };

    class MemoryPool
    {
        static constexpr UINT64 Block = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
        static constexpr UINT64 Capacity = 64 * Block;

    public:
        auto Allocate(ID3D12Device10& device, const D3D12_RESOURCE_DESC1& desc,
                      D3D12_HEAP_TYPE type, const std::string& label) -> Result<NativePtr>
        {
            auto resource = std::make_unique<Resource>();
            resource->desc = desc;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = type;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;

            const auto info = device.GetResourceAllocationInfo2(0, 1, &desc, nullptr);
            if (!info.SizeInBytes || info.SizeInBytes == UINT64_MAX)
                return Failure(E_INVALIDARG, "Invalid allocation requirements for " + label);
            HRESULT hr;
            if (info.SizeInBytes > Capacity / 2 || info.Alignment > Block)
            {
                hr = device.CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, nullptr, 0, nullptr, IID_PPV_ARGS(&resource->object));
            }
            else
            {
                const auto flags = resource->IsBuffer() ? D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS :
                    (desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
                        ? D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES : D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
                resource->lease = std::make_shared<HeapLease>();
                auto offset = Reserve(device, heap, flags, info.SizeInBytes, *resource->lease);
                if (!offset)
                    return std::unexpected(offset.error());
                hr = device.CreatePlacedResource2(resource->lease->page->heap.Get(), *offset, &desc,
                    D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, IID_PPV_ARGS(&resource->object));
            }
            if (FAILED(hr))
                return Failure(hr, "Create resource " + label);
            SetLabel(resource->object.Get(), label);
            return resource;
        }

    private:
        auto Reserve(ID3D12Device10& device, const D3D12_HEAP_PROPERTIES& properties,
                     D3D12_HEAP_FLAGS flags, UINT64 size, HeapLease& lease) -> Result<UINT64>
        {
            const auto blocks = (size + Block - 1) / Block;
            const UINT64 mask = (UINT64{1} << blocks) - 1;
            const std::lock_guard lock(m_mutex);
            std::erase_if(m_pages, [](const auto& page) { return page.expired(); });
            for (const auto& reference : m_pages)
            {
                auto page = reference.lock();
                if (!page || page->type != properties.Type || page->flags != flags)
                    continue;
                // Other reservers hold this mutex. Concurrent releases can
                // only make more bits available than this snapshot shows.
                const auto occupied = page->occupied.load();
                if (occupied == UINT64_MAX)
                    continue;
                for (UINT64 first = 0; first + blocks <= 64; ++first)
                {
                    if ((occupied & (mask << first)) != 0)
                        continue;
                    lease.mask = mask << first;
                    lease.page = std::move(page);
                    lease.page->occupied.fetch_or(lease.mask);
                    return first * Block;
                }
            }

            auto page = std::make_shared<HeapPage>();
            const D3D12_HEAP_DESC desc{Capacity, properties, Block, flags};
            if (const HRESULT hr = device.CreateHeap(&desc, IID_PPV_ARGS(&page->heap)); FAILED(hr))
                return Failure(hr, "CreateHeap");
            page->type = properties.Type;
            page->flags = flags;
            page->occupied = mask;
            m_pages.push_back(page);
            lease.mask = mask;
            lease.page = std::move(page);
            return 0;
        }

        // Empty pages are released as soon as the last retired resource dies.
        std::vector<std::weak_ptr<HeapPage>> m_pages;
        std::mutex m_mutex;
    };
}
