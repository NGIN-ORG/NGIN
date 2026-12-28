#include "D3D12Internal.hpp"

#include <algorithm>

namespace NGIN::Graphics::D3D12::Detail
{
    namespace
    {
        struct Scope
        {
            D3D12_BARRIER_SYNC sync;
            D3D12_BARRIER_ACCESS access;
            D3D12_BARRIER_LAYOUT layout = D3D12_BARRIER_LAYOUT_UNDEFINED;
        };

        constexpr auto Translate(Access access) -> Scope
        {
            switch (access)
            {
            case Access::CopySource:
                return {D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_SOURCE, D3D12_BARRIER_LAYOUT_COPY_SOURCE};
            case Access::CopyDest:
                return {D3D12_BARRIER_SYNC_COPY, D3D12_BARRIER_ACCESS_COPY_DEST, D3D12_BARRIER_LAYOUT_COPY_DEST};
            case Access::ComputeRead:
                return {D3D12_BARRIER_SYNC_COMPUTE_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                        D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
            case Access::ComputeWrite:
                return {D3D12_BARRIER_SYNC_COMPUTE_SHADING, D3D12_BARRIER_ACCESS_UNORDERED_ACCESS,
                        D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS};
            case Access::VertexRead:
                return {D3D12_BARRIER_SYNC_NON_PIXEL_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE};
            case Access::IndexRead:
                return {D3D12_BARRIER_SYNC_INDEX_INPUT, D3D12_BARRIER_ACCESS_INDEX_BUFFER};
            case Access::IndirectRead:
                return {D3D12_BARRIER_SYNC_EXECUTE_INDIRECT, D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT};
            case Access::DepthRead:
                return {D3D12_BARRIER_SYNC_DEPTH_STENCIL, D3D12_BARRIER_ACCESS_DEPTH_STENCIL_READ,
                        D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_READ};
            case Access::DepthWrite:
                return {D3D12_BARRIER_SYNC_DEPTH_STENCIL, D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE,
                        D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE};
            case Access::ColorAttachment:
                return {D3D12_BARRIER_SYNC_RENDER_TARGET, D3D12_BARRIER_ACCESS_RENDER_TARGET, D3D12_BARRIER_LAYOUT_RENDER_TARGET};
            case Access::FragmentRead:
                return {D3D12_BARRIER_SYNC_PIXEL_SHADING, D3D12_BARRIER_ACCESS_SHADER_RESOURCE, D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
            case Access::Present:
                return {D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS, D3D12_BARRIER_LAYOUT_PRESENT};
            case Access::HostRead:
            case Access::Undefined:
                return {D3D12_BARRIER_SYNC_NONE, D3D12_BARRIER_ACCESS_NO_ACCESS};
            }
            std::unreachable();
        }

        auto Buffer(NativeResource& object) -> ID3D12Resource*
        {
            return static_cast<Resource&>(object).object.Get();
        }

        struct RayScene final : NativeResource
        {
            ComPtr<ID3D12Resource> bottom, top;
        };
    }

    CommandEncoder::~CommandEncoder()
    {
        if (!m_closed)
            return;
        const std::lock_guard lock(m_pool.mutex);
        // Keep the cache bounded after a burst of parallel work.
        if (m_pool.count < 32)
        {
            m_storage->next = std::move(m_pool.available);
            m_pool.available = std::move(m_storage);
            ++m_pool.count;
        }
    }

    auto CommandEncoder::Initialize(ID3D12Device10& device, ID3D12CommandSignature& signature,
                                    ID3D12CommandSignature& compute, ID3D12CommandSignature* mesh) -> Result<void>
    {
        m_device = &device;
        m_signature = &signature;
        m_computeSignature = &compute;
        m_meshSignature = mesh;
        {
            const std::lock_guard lock(m_pool.mutex);
            if (m_pool.available)
            {
                m_storage = std::move(m_pool.available);
                m_pool.available = std::move(m_storage->next);
                --m_pool.count;
            }
        }
        if (m_storage)
        {
            if (const HRESULT hr = m_storage->allocator->Reset(); FAILED(hr))
                return Failure(hr, "Reset command allocator");
            if (const HRESULT hr = m_storage->commands->Reset(m_storage->allocator.Get(), nullptr); FAILED(hr))
                return Failure(hr, "Reset command list");
        }
        else
        {
            m_storage = std::make_unique<CommandStorage>();
            constexpr auto type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            HRESULT hr = device.CreateCommandAllocator(type, IID_PPV_ARGS(&m_storage->allocator));
            if (FAILED(hr))
                return Failure(hr, "CreateCommandAllocator");
            hr = device.CreateCommandList(0, type, m_storage->allocator.Get(), nullptr, IID_PPV_ARGS(&m_storage->commands));
            if (FAILED(hr))
                return Failure(hr, "CreateCommandList");
        }
        m_commands = m_storage->commands.Get();
        return {};
    }

    auto CommandEncoder::BeginTiming() -> Result<void>
    {
        if (!m_storage->timestamps)
        {
            const D3D12_QUERY_HEAP_DESC desc{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2, 0};
            const auto hr = m_device->CreateQueryHeap(&desc, IID_PPV_ARGS(&m_storage->timestamps));
            if (FAILED(hr)) return Failure(hr, "CreateQueryHeap for GPU timing");
            auto buffer = m_provider.CreateBuffer({2 * sizeof(UINT64), Memory::Readback, "Timestamp readback"});
            if (!buffer) return std::unexpected(buffer.error());
            m_storage->timingReadback = std::move(*buffer);
        }
        // Timestamp queries use EndQuery for each marker, including the first one.
        m_commands->EndQuery(m_storage->timestamps.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
        m_timed = true;
        return {};
    }

    auto CommandEncoder::ReadTiming() -> Result<NativeTimestamps>
    {
        std::array<UINT64, 2> ticks{};
        auto result = m_provider.Read(*m_storage->timingReadback, 0, std::as_writable_bytes(std::span(ticks)));
        if (!result) return std::unexpected(result.error());
        return NativeTimestamps{ticks[0], ticks[1], m_periodNs, 64};
    }

    auto CommandEncoder::BuildAccelerationStructure(std::span<const std::array<float, 3>> vertices,
                                                     bool allowUpdate, const NativeResource* source) -> Result<NativePtr>
    {
        if (vertices.size() / 3 > D3D12_RAYTRACING_MAX_PRIMITIVES_PER_BOTTOM_LEVEL_ACCELERATION_STRUCTURE)
            return Failure(DXGI_ERROR_UNSUPPORTED, "Triangle count exceeds DXR limit");
        // The aligned instance record precedes the triangle list in one upload.
        D3D12_RAYTRACING_INSTANCE_DESC instance{};
        instance.Transform[0][0] = instance.Transform[1][1] = instance.Transform[2][2] = 1;
        instance.InstanceMask = 0xff;
        auto upload = m_provider.CreateBuffer({sizeof(instance) + vertices.size_bytes(), Memory::Upload, "Ray inputs"});
        if (!upload) return std::unexpected(upload.error());
        m_buildInput = std::move(*upload);
        const auto address = Buffer(*m_buildInput)->GetGPUVirtualAddress();
        D3D12_RAYTRACING_GEOMETRY_DESC geometry{};
        geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
        geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
        geometry.Triangles.VertexCount = static_cast<UINT>(vertices.size());
        geometry.Triangles.VertexBuffer = {address + sizeof(instance), sizeof(vertices.front())};

        UINT64 scratchSize = 0;
        auto prepare = [&](D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC& build,
                           ComPtr<ID3D12Resource>& output) -> Result<void>
        {
            build.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            if (allowUpdate) build.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
            build.Inputs.NumDescs = 1;
            build.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO sizes{};
            m_device->GetRaytracingAccelerationStructurePrebuildInfo(&build.Inputs, &sizes);
            if (!sizes.ResultDataMaxSizeInBytes) return Failure(E_INVALIDARG, "Invalid DXR geometry");
            scratchSize = std::max(scratchSize, source ? sizes.UpdateScratchDataSizeInBytes : sizes.ScratchDataSizeInBytes);
            if (source)
            {
                const auto& original = static_cast<const RayScene&>(*source);
                const bool top = build.Inputs.Type == D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
                build.SourceAccelerationStructureData = (top ? original.top : original.bottom)->GetGPUVirtualAddress();
                build.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
            }
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC1 desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = sizes.ResultDataMaxSizeInBytes;
            desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE;
            const auto hr = m_device->CreateCommittedResource3(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, nullptr, 0, nullptr, IID_PPV_ARGS(&output));
            if (FAILED(hr)) return Failure(hr, "Create acceleration structure");
            build.DestAccelerationStructureData = output->GetGPUVirtualAddress();
            return {};
        };
        auto scene = std::make_unique<RayScene>();
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC bottom{}, top{};
        bottom.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        bottom.Inputs.pGeometryDescs = &geometry;
        top.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        top.Inputs.InstanceDescs = address;
        if (auto result = prepare(bottom, scene->bottom); !result) return std::unexpected(result.error());
        if (auto result = prepare(top, scene->top); !result) return std::unexpected(result.error());
        instance.AccelerationStructure = bottom.DestAccelerationStructureData;
        if (auto result = m_provider.Write(*m_buildInput, 0, std::as_bytes(std::span(&instance, 1))); !result)
            return std::unexpected(result.error());
        if (auto result = m_provider.Write(*m_buildInput, sizeof(instance), std::as_bytes(vertices)); !result)
            return std::unexpected(result.error());
        auto scratch = m_provider.CreateBuffer({scratchSize, Memory::Device, "Ray scratch"});
        if (!scratch) return std::unexpected(scratch.error());
        m_buildScratch = std::move(*scratch);
        bottom.ScratchAccelerationStructureData = top.ScratchAccelerationStructureData =
            Buffer(*m_buildScratch)->GetGPUVirtualAddress();
        m_commands->BuildRaytracingAccelerationStructure(&bottom, 0, nullptr);
        // Order both the BLAS read and reuse of the scratch range in the TLAS build.
        constexpr auto build = D3D12_BARRIER_SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE;
        const D3D12_GLOBAL_BARRIER between{build, build,
            D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE | D3D12_BARRIER_ACCESS_UNORDERED_ACCESS,
            D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ | D3D12_BARRIER_ACCESS_UNORDERED_ACCESS};
        D3D12_BARRIER_GROUP group{};
        group.Type = D3D12_BARRIER_TYPE_GLOBAL;
        group.NumBarriers = 1;
        group.pGlobalBarriers = &between;
        m_commands->Barrier(1, &group);
        m_commands->BuildRaytracingAccelerationStructure(&top, 0, nullptr);
        // Publish the top level to both compute queries and subsequent refits.
        const D3D12_GLOBAL_BARRIER publish{build, build | D3D12_BARRIER_SYNC_COMPUTE_SHADING,
            D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE,
            D3D12_BARRIER_ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ};
        group.pGlobalBarriers = &publish;
        m_commands->Barrier(1, &group);
        return scene;
    }

    auto CommandEncoder::Barrier(NativeResource& native, Access before, Access after) -> Result<void>
    {
        // Readback heaps stay in COPY_DEST. The portable HostRead transition
        // still requires queue completion before the caller can map the data.
        if (before == Access::HostRead || after == Access::HostRead)
            return {};
        auto& resource = static_cast<Resource&>(native);
        const auto src = Translate(before);
        const auto dst = Translate(after);
        D3D12_BARRIER_GROUP group{};
        group.NumBarriers = 1;
        if (resource.IsBuffer())
        {
            const D3D12_BUFFER_BARRIER barrier{src.sync, dst.sync, src.access, dst.access,
                                              resource.object.Get(), 0, UINT64_MAX};
            group.Type = D3D12_BARRIER_TYPE_BUFFER;
            group.pBufferBarriers = &barrier;
            m_commands->Barrier(1, &group);
        }
        else
        {
            // A placed RT capable allocation needs an explicit initialization command before
            // its first UAV write. A transition directly to UAV with DISCARD is insufficient.
            if (before == Access::Undefined && after == Access::ComputeWrite)
            {
                if (auto result = Barrier(native, before, Access::ColorAttachment); !result) return result;
                const D3D12_DISCARD_REGION discard{0, nullptr, resource.mip, 1};
                m_commands->DiscardResource(resource.object.Get(), &discard);
                return Barrier(native, Access::ColorAttachment, after);
            }
            const D3D12_TEXTURE_BARRIER barrier{src.sync, dst.sync, src.access, dst.access, src.layout, dst.layout,
                resource.object.Get(), {resource.mip, 1, 0, 1, 0, 1},
                before == Access::Undefined ? D3D12_TEXTURE_BARRIER_FLAG_DISCARD : D3D12_TEXTURE_BARRIER_FLAG_NONE};
            group.Type = D3D12_BARRIER_TYPE_TEXTURE;
            group.pTextureBarriers = &barrier;
            m_commands->Barrier(1, &group);
        }
        return {};
    }

    auto CommandEncoder::CopyBuffer(NativeResource& src, std::uint64_t srcOffset, NativeResource& dst,
                                    std::uint64_t dstOffset, std::uint64_t bytes) -> Result<void>
    {
        m_commands->CopyBufferRegion(Buffer(dst), dstOffset, Buffer(src), srcOffset, bytes);
        return {};
    }

    auto CommandEncoder::CopyTexture(NativeResource& texture, NativeResource& buffer,
                                     std::uint32_t rowPitch, bool toTexture, Rect area, std::uint64_t offset) -> Result<void>
    {
        auto& image = static_cast<Resource&>(texture);
        D3D12_TEXTURE_COPY_LOCATION subresource{};
        subresource.pResource = image.object.Get();
        subresource.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        subresource.SubresourceIndex = image.mip;
        D3D12_TEXTURE_COPY_LOCATION footprint{};
        footprint.pResource = Buffer(buffer);
        footprint.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        // D3D12 addresses the physical (whole-block) footprint even for 2x2 and 1x1 tail levels.
        const auto format = image.desc.Format;
        if ((format >= DXGI_FORMAT_BC1_TYPELESS && format <= DXGI_FORMAT_BC5_SNORM) ||
            (format >= DXGI_FORMAT_BC7_TYPELESS && format <= DXGI_FORMAT_BC7_UNORM_SRGB))
        {
            area.width = (area.width + 3u) & ~3u;
            area.height = (area.height + 3u) & ~3u;
        }
        footprint.PlacedFootprint = {offset, {format, area.width, area.height, 1, rowPitch}};
        if (toTexture)
            m_commands->CopyTextureRegion(&subresource, area.x, area.y, 0, &footprint, nullptr);
        else
        {
            const D3D12_BOX box{area.x, area.y, 0, area.x + area.width, area.y + area.height, 1};
            m_commands->CopyTextureRegion(&footprint, 0, 0, 0, &subresource, &box);
        }
        return {};
    }

    auto CommandEncoder::Reserve(Page& page, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count) -> Result<void>
    {
        if (page.available >= count)
            return {};
        const UINT capacity = std::max(256u, count);
        const D3D12_DESCRIPTOR_HEAP_DESC desc{type, capacity, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        auto& pages = m_storage->heaps[type == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER ? 1 : 0];
        if (page.next == pages.size())
            pages.emplace_back();
        auto& next = pages[page.next];
        if (!next || next->GetDesc().NumDescriptors < count)
        {
            const HRESULT hr = m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(next.ReleaseAndGetAddressOf()));
            if (FAILED(hr))
                return Failure(hr, "CreateDescriptorHeap");
        }
        ++page.next;
        page.heap = next.Get();
        page.cpu = page.heap->GetCPUDescriptorHandleForHeapStart();
        page.gpu = page.heap->GetGPUDescriptorHandleForHeapStart();
        page.increment = m_device->GetDescriptorHandleIncrementSize(type);
        page.available = page.heap->GetDesc().NumDescriptors;
        return {};
    }

    auto CommandEncoder::Bind(NativeResource& native, std::span<const NativeBinding> bindings) -> Result<void>
    {
        auto& pipeline = static_cast<Pipeline&>(native);
        if (auto result = Reserve(m_textures, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, pipeline.textureCount); !result)
            return result;
        if (auto result = Reserve(m_samplers, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, pipeline.samplerCount); !result)
            return result;

        ID3D12DescriptorHeap* heaps[2]{};
        UINT count = 0;
        if (pipeline.textureCount)
            heaps[count++] = m_textures.heap;
        if (pipeline.samplerCount)
            heaps[count++] = m_samplers.heap;
        if (count)
            m_commands->SetDescriptorHeaps(count, heaps);

        m_commands->SetPipelineState(pipeline.state.Get());
        if (pipeline.compute)
            m_commands->SetComputeRootSignature(pipeline.root.Get());
        else
            m_commands->SetGraphicsRootSignature(pipeline.root.Get());

        for (UINT index = 0; index < bindings.size(); ++index)
        {
            const auto& binding = bindings[index];
            switch (binding.layout.type)
            {
            case BindingType::AccelerationStructure:
                m_commands->SetComputeRootShaderResourceView(index,
                    static_cast<RayScene&>(*binding.resource).top->GetGPUVirtualAddress());
                break;
            case BindingType::ReadBuffer:
            {
                const auto address = Buffer(*binding.resource)->GetGPUVirtualAddress();
                if (pipeline.compute)
                    m_commands->SetComputeRootShaderResourceView(index, address);
                else
                    m_commands->SetGraphicsRootShaderResourceView(index, address);
                break;
            }
            case BindingType::WriteBuffer:
                m_commands->SetComputeRootUnorderedAccessView(index, Buffer(*binding.resource)->GetGPUVirtualAddress());
                break;
            case BindingType::StorageTexture:
            {
                auto& image = static_cast<Resource&>(*binding.resource);
                D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
                view.Format = image.desc.Format;
                view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                view.Texture2D.MipSlice = image.mip;
                m_device->CreateUnorderedAccessView(image.object.Get(), nullptr, &view, m_textures.cpu);
                m_commands->SetComputeRootDescriptorTable(index, m_textures.gpu);
                m_textures.Advance();
                break;
            }
            case BindingType::SampledTexture:
            {
                const auto base = m_textures.gpu;
                for (UINT i = 0; i < binding.layout.count; ++i)
                {
                    auto* nativeImage = binding.layout.count == 1 ? binding.resource : binding.textures[i];
                    auto& image = static_cast<Resource&>(*nativeImage);
                    D3D12_SHADER_RESOURCE_VIEW_DESC view{};
                    view.Format = image.desc.Format == DXGI_FORMAT_R32_TYPELESS ? DXGI_FORMAT_R32_FLOAT : image.desc.Format;
                    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    view.Texture2D.MipLevels = binding.Levels(i);
                    view.Texture2D.MostDetailedMip = image.mip;
                    m_device->CreateShaderResourceView(image.object.Get(), &view, m_textures.cpu);
                    m_textures.Advance();
                }
                if (pipeline.compute) m_commands->SetComputeRootDescriptorTable(index, base);
                else m_commands->SetGraphicsRootDescriptorTable(index, base);
                break;
            }
            case BindingType::Sampler:
            {
                D3D12_SAMPLER_DESC sampler{};
                sampler.Filter = binding.filter == Filter::Nearest ? D3D12_FILTER_MIN_MAG_MIP_POINT
                                                                   : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                if (binding.sampling.maxAnisotropy > 1) sampler.Filter = D3D12_FILTER_ANISOTROPIC;
                sampler.AddressU = sampler.AddressV = sampler.AddressW = binding.sampling.repeat ?
                    D3D12_TEXTURE_ADDRESS_MODE_WRAP : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                sampler.MaxAnisotropy = binding.sampling.maxAnisotropy;
                sampler.MinLOD = binding.sampling.minLod;
                sampler.MaxLOD = binding.sampling.maxLod;
                m_device->CreateSampler(&sampler, m_samplers.cpu);
                if (pipeline.compute) m_commands->SetComputeRootDescriptorTable(index, m_samplers.gpu);
                else m_commands->SetGraphicsRootDescriptorTable(index, m_samplers.gpu);
                m_samplers.Advance();
                break;
            }
            }
        }
        return {};
    }

    auto CommandEncoder::Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void>
    {
        m_commands->Dispatch(x, y, z);
        return {};
    }

    auto CommandEncoder::DispatchIndirect(NativeResource& args, std::uint64_t offset) -> Result<void>
    {
        m_commands->ExecuteIndirect(m_computeSignature, 1, Buffer(args), offset, nullptr, 0);
        return {};
    }

    auto CommandEncoder::BeginRendering(std::span<const NativeColor> colors, NativeDepth depth) -> Result<void>
    {
        auto& target = static_cast<Resource&>(*(colors.empty() ? depth.target : colors.front().target));
        // CPU descriptor contents are copied during recording and reused on the next pass.
        if (!colors.empty() && !m_storage->rtv)
        {
            const D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, MaxColorAttachments,
                                                  D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
            const HRESULT hr = m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_storage->rtv));
            if (FAILED(hr)) return Failure(hr, "CreateDescriptorHeap RTV");
        }
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        if (!colors.empty())
        {
            rtv = m_storage->rtv->GetCPUDescriptorHandleForHeapStart();
            auto slot = rtv;
            const auto stride = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            for (const auto& color : colors)
            {
                auto& image = static_cast<Resource&>(*color.target);
                D3D12_RENDER_TARGET_VIEW_DESC view{};
                view.Format = image.desc.Format;
                view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                view.Texture2D.MipSlice = image.mip;
                m_device->CreateRenderTargetView(image.object.Get(), &view, slot);
                if (!color.preserve) m_commands->ClearRenderTargetView(slot, color.clearColor.data(), 0, nullptr);
                if (color.discard) m_discard[m_discardCount++] = &image;
                slot.ptr += stride;
            }
        }
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
        if (depth.target)
        {
            if (!m_storage->dsv)
            {
                const D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1,
                                                       D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
                const HRESULT hr = m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_storage->dsv));
                if (FAILED(hr)) return Failure(hr, "CreateDescriptorHeap DSV");
            }
            auto& image = static_cast<Resource&>(*depth.target);
            dsv = m_storage->dsv->GetCPUDescriptorHandleForHeapStart();
            D3D12_DEPTH_STENCIL_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_D32_FLOAT;
            view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipSlice = image.mip;
            if (depth.readOnly) view.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
            m_device->CreateDepthStencilView(image.object.Get(), &view, dsv);
            if (!depth.preserve) m_commands->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, depth.clearDepth, 0, 0, nullptr);
            if (depth.discard) m_discard[m_discardCount++] = &image;
        }
        m_commands->OMSetRenderTargets(UINT(colors.size()), colors.empty() ? nullptr : &rtv, TRUE, depth.target ? &dsv : nullptr);
        const D3D12_VIEWPORT viewport{0, 0, static_cast<float>(target.desc.Width),
                                      static_cast<float>(target.desc.Height), 0, 1};
        m_commands->RSSetViewports(1, &viewport);
        m_commands->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        return Scissor({0, 0, static_cast<UINT>(target.desc.Width), target.desc.Height});
    }

    auto CommandEncoder::Scissor(Rect rect) -> Result<void>
    {
        const D3D12_RECT scissor{static_cast<LONG>(rect.x), static_cast<LONG>(rect.y),
                                 static_cast<LONG>(rect.x + rect.width), static_cast<LONG>(rect.y + rect.height)};
        m_commands->RSSetScissorRects(1, &scissor);
        return {};
    }

    auto CommandEncoder::SetIndexBuffer(NativeResource& native) -> Result<void>
    {
        auto& resource = static_cast<Resource&>(native);
        if (resource.desc.Width > UINT_MAX)
            return Failure(E_INVALIDARG, "index buffer exceeds D3D12 view size");
        const D3D12_INDEX_BUFFER_VIEW view{resource.object->GetGPUVirtualAddress(),
                                           static_cast<UINT>(resource.desc.Width), DXGI_FORMAT_R32_UINT};
        m_commands->IASetIndexBuffer(&view);
        return {};
    }

    auto CommandEncoder::DrawIndexed(const DrawIndexedArguments& args) -> Result<void>
    {
        m_commands->DrawIndexedInstanced(args.indexCount, args.instanceCount, args.firstIndex,
                                         args.vertexOffset, args.firstInstance);
        return {};
    }

    auto CommandEncoder::DrawIndexedIndirectCount(NativeResource& args, NativeResource& count,
                                                  std::uint32_t maxDraws) -> Result<void>
    {
        m_commands->ExecuteIndirect(m_signature, maxDraws, Buffer(args), 0, Buffer(count), 0);
        return {};
    }

    auto CommandEncoder::DispatchMesh(const DispatchMeshArguments& args) -> Result<void>
    {
        m_commands->DispatchMesh(args.x, args.y, args.z);
        return {};
    }

    auto CommandEncoder::DispatchMeshIndirectCount(NativeResource& args, NativeResource& count,
                                                  std::uint32_t maxDraws) -> Result<void>
    {
        m_commands->ExecuteIndirect(m_meshSignature, maxDraws, Buffer(args), 0, Buffer(count), 0);
        return {};
    }

    auto CommandEncoder::EndRendering() -> Result<void>
    {
        m_commands->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        for (UINT i = 0; i < m_discardCount; ++i)
        {
            const auto* image = m_discard[i];
            const D3D12_DISCARD_REGION region{0, nullptr, image->mip, 1};
            m_commands->DiscardResource(image->object.Get(), &region);
        }
        m_discardCount = 0;
        return {};
    }

    auto CommandEncoder::Close() -> Result<void>
    {
        if (m_timed)
        {
            auto* queries = m_storage->timestamps.Get();
            m_commands->EndQuery(queries, D3D12_QUERY_TYPE_TIMESTAMP, 1);
            m_commands->ResolveQueryData(queries, D3D12_QUERY_TYPE_TIMESTAMP, 0, 2,
                                         Buffer(*m_storage->timingReadback), 0);
        }
        const HRESULT hr = m_commands->Close();
        if (FAILED(hr))
            return Failure(hr, "Close command list");
        m_closed = true;
        return {};
    }
}
