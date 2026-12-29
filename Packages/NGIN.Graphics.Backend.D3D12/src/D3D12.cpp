#include <NGIN/Graphics/Backend/D3D12.hpp>

#include "D3D12Internal.hpp"
#include "MemoryPool.hpp"

#include <d3d12sdklayers.h>

#include <algorithm>
#include <cstring>
#include <mutex>

namespace NGIN::Graphics::D3D12::Detail
{
    namespace
    {
        auto AdapterName(const DXGI_ADAPTER_DESC1& desc) -> std::string
        {
            const int length = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
            if (length <= 0)
                return "Unnamed DXGI adapter";
            std::string name(static_cast<std::size_t>(length), '\0');
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name.data(), length, nullptr, nullptr);
            name.pop_back();
            return name;
        }

        // Debug-layer enablement is process-wide. Enabling it after creating
        // a D3D12 device invalidates that device.
        auto ConfigureValidation(bool validation) -> Result<void>
        {
            static std::mutex s_lock;
            static bool s_started = false;
            static bool s_enabled = false;
            const std::lock_guard lock(s_lock);
            if (validation && !s_enabled)
            {
                if (s_started)
                    return std::unexpected(Error{ErrorCode::InvalidState,
                        "D3D12: enable validation before creating the first device"});
                ComPtr<ID3D12Debug> debug;
                if (const HRESULT hr = D3D12GetDebugInterface(IID_PPV_ARGS(&debug)); FAILED(hr))
                    return Failure(hr, "validation requested but Windows Graphics Tools are unavailable");
                debug->EnableDebugLayer();
                WCHAR gpuValidation[2]{};
                if (GetEnvironmentVariableW(L"NGIN_D3D12_GPU_VALIDATION", gpuValidation, 2) == 1 &&
                    gpuValidation[0] == L'1')
                {
                    ComPtr<ID3D12Debug1> gpuDebug;
                    if (const HRESULT hr = debug.As(&gpuDebug); FAILED(hr))
                        return Failure(hr, "GPU validation requires ID3D12Debug1");
                    gpuDebug->SetEnableGPUBasedValidation(TRUE);
                }
                ComPtr<ID3D12DeviceRemovedExtendedDataSettings> dred;
                if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dred))))
                {
                    dred->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
                    dred->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
                }
                s_enabled = true;
            }
            s_started = true;
            return {};
        }

        auto CheckAdapter(IDXGIAdapter1& adapter) -> Result<ComPtr<ID3D12Device10>>
        {
            ComPtr<ID3D12Device10> device;
            HRESULT hr = D3D12CreateDevice(&adapter, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device));
            if (FAILED(hr))
                return Failure(hr, "requires ID3D12Device10 and feature level 12.0");
            D3D12_FEATURE_DATA_D3D12_OPTIONS12 features{};
            hr = device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &features, sizeof(features));
            if (FAILED(hr) || !features.EnhancedBarriersSupported)
                return Failure(DXGI_ERROR_UNSUPPORTED, "adapter does not support enhanced barriers");
            return device;
        }
    }

    class NativeDevice final : public Backend
    {
    public:
        auto Initialize(const DeviceDesc& desc) -> Result<void>
        {
            m_diagnostic = desc.diagnostic;
            if (auto result = ConfigureValidation(desc.validation); !result)
                return result;

            ComPtr<IDXGIFactory6> factory;
            HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
            if (FAILED(hr))
                return Failure(hr, "CreateDXGIFactory2");

            Error unavailable{ErrorCode::Unavailable, "D3D12: no matching adapter"};
            for (UINT index = 0;; ++index)
            {
                ComPtr<IDXGIAdapter1> adapter;
                hr = factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                         IID_PPV_ARGS(&adapter));
                if (hr == DXGI_ERROR_NOT_FOUND)
                    break;
                if (FAILED(hr))
                    return Failure(hr, "EnumAdapterByGpuPreference");
                DXGI_ADAPTER_DESC1 info{};
                if (FAILED(hr = adapter->GetDesc1(&info)))
                    return Failure(hr, "IDXGIAdapter1::GetDesc1");
                if (info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
                    continue;
                auto candidate = CheckAdapter(*adapter.Get());
                if (candidate)
                {
                    m_device = std::move(*candidate);
                    static_cast<void>(adapter.As(&m_adapter));
                    m_info.adapter = AdapterName(info);
                    m_info.vendorId = info.VendorId;
                    m_info.deviceId = info.DeviceId;
                    break;
                }
                unavailable = std::move(candidate.error());
                unavailable.message += " (" + AdapterName(info) + ")";
            }

            if (!m_device && desc.allowSoftware)
            {
                ComPtr<IDXGIAdapter1> adapter;
                if (FAILED(hr = factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))))
                    return Failure(hr, "EnumWarpAdapter");
                auto candidate = CheckAdapter(*adapter.Get());
                if (!candidate)
                    return std::unexpected(candidate.error());
                m_device = std::move(*candidate);
                static_cast<void>(adapter.As(&m_adapter));
                m_info.adapter = "Microsoft WARP";
                m_info.software = true;
            }
            if (!m_device)
                return std::unexpected(std::move(unavailable));
            if (desc.validation && FAILED(hr = m_device.As(&m_debug)))
                return Failure(hr, "query validation queue");

            if (desc.presentation)
                m_factory = std::move(factory);
            m_info.api = Api::D3D12;
            LARGE_INTEGER version{};
            if (m_adapter && SUCCEEDED(m_adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version)))
                m_info.driver = std::to_string(HIWORD(version.HighPart)) + "." + std::to_string(LOWORD(version.HighPart)) +
                                "." + std::to_string(HIWORD(version.LowPart)) + "." + std::to_string(LOWORD(version.LowPart));
            m_info.maxDrawCount = UINT_MAX;
            m_info.maxTextureWidth = m_info.maxTextureHeight = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
            m_info.maxTextureLayers = D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION;
            m_info.maxAnisotropy = D3D12_MAX_MAXANISOTROPY;
            m_info.maxColorAttachments = D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT;
            m_info.independentBlend = true;
            m_info.bcTextures = true;
            for (const auto f : {Format::BC1, Format::BC1Srgb, Format::BC3, Format::BC3Srgb,
                                 Format::BC5, Format::BC7, Format::BC7Srgb})
            {
                D3D12_FEATURE_DATA_FORMAT_SUPPORT support{};
                support.Format = NativeFormat(f);
                constexpr auto required = D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE;
                if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
                    (support.Support1 & required) != required)
                    m_info.bcTextures = false;
            }
            D3D12_FEATURE_DATA_D3D12_OPTIONS5 ray{};
            if (SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &ray, sizeof(ray))))
                m_info.nativeRayQuery = ray.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1;
            D3D12_FEATURE_DATA_D3D12_OPTIONS7 mesh{};
            if (SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &mesh, sizeof(mesh))))
            {
                m_info.nativeMeshShader = mesh.MeshShaderTier != D3D12_MESH_SHADER_TIER_NOT_SUPPORTED;
                m_info.nativeTaskShader = m_info.nativeMeshShader;
            }
            D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
            hr = m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options));
            if (FAILED(hr))
                return Failure(hr, "CheckFeatureSupport resource binding tier");
            m_info.maxSampledTextures = options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_2 ? 4096 : 128;
            m_info.maxStorageTextures = options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_2 ? 64 : 8;
            for (const auto f : {Format::R32Float, Format::RGBA32Float})
            {
                D3D12_FEATURE_DATA_FORMAT_SUPPORT support{};
                support.Format = NativeFormat(f);
                constexpr auto required = D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD | D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE;
                if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
                    (support.Support2 & required) != required)
                    m_info.maxStorageTextures = 0;
            }
            auto restored = m_pipelines.Initialize(*m_device.Get(), desc.pipelineCache);
            if (!restored)
                return std::unexpected(restored.error());
            m_info.cacheRestored = *restored;
            // All three queues support the entire portable barrier vocabulary.
            // Driver scheduling decides whether they run concurrently.
            m_info.queues = {0, 1, 2};
            constexpr std::array names{"Graphics", "Compute", "Transfer"};
            D3D12_COMMAND_QUEUE_DESC queue{};
            queue.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            for (std::size_t i = 0; i < m_queues.size(); ++i)
            {
                auto& state = m_queues[i];
                if (FAILED(hr = m_device->CreateCommandQueue(&queue, IID_PPV_ARGS(&state.queue))))
                    return Failure(hr, "CreateCommandQueue");
                SetLabel(state.queue.Get(), names[i]);
                if (FAILED(hr = m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state.fence))))
                    return Failure(hr, "CreateFence");
                UINT64 frequency{};
                if (SUCCEEDED(state.queue->GetTimestampFrequency(&frequency)) && frequency)
                    state.timestampPeriodNs = 1e9 / static_cast<double>(frequency);
            }

            m_info.graphicsTimestampPeriodNs = m_queues[0].timestampPeriodNs;
            if (m_info.graphicsTimestampPeriodNs > 0) m_info.graphicsTimestampValidBits = 64;
            m_info.gpuTimestamps = std::ranges::all_of(m_queues, [](const auto& state) {
                return state.timestampPeriodNs > 0;
            });

            static_assert(sizeof(DrawIndexedArguments) == sizeof(D3D12_DRAW_INDEXED_ARGUMENTS));
            static_assert(offsetof(DrawIndexedArguments, vertexOffset) == offsetof(D3D12_DRAW_INDEXED_ARGUMENTS, BaseVertexLocation));
            D3D12_INDIRECT_ARGUMENT_DESC draw{};
            draw.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
            const D3D12_COMMAND_SIGNATURE_DESC signature{sizeof(DrawIndexedArguments), 1, &draw, 0};
            if (FAILED(hr = m_device->CreateCommandSignature(&signature, nullptr, IID_PPV_ARGS(&m_signature))))
                return Failure(hr, "CreateCommandSignature");
            static_assert(sizeof(DispatchArguments) == sizeof(D3D12_DISPATCH_ARGUMENTS));
            draw.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
            const D3D12_COMMAND_SIGNATURE_DESC compute{sizeof(DispatchArguments), 1, &draw, 0};
            if (FAILED(hr = m_device->CreateCommandSignature(&compute, nullptr, IID_PPV_ARGS(&m_computeSignature))))
                return Failure(hr, "CreateCommandSignature for Dispatch");
            D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_5};
            const bool sm65 = SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) &&
                              model.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
            m_info.rayQueries = sm65 && m_info.nativeRayQuery.value_or(false);
            if (m_info.nativeMeshShader.value_or(false) && sm65)
            {
                static_assert(sizeof(DispatchMeshArguments) == sizeof(D3D12_DISPATCH_MESH_ARGUMENTS));
                draw.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH;
                const D3D12_COMMAND_SIGNATURE_DESC dispatch{sizeof(DispatchMeshArguments), 1, &draw, 0};
                if (FAILED(hr = m_device->CreateCommandSignature(&dispatch, nullptr, IID_PPV_ARGS(&m_meshSignature))))
                    return Failure(hr, "CreateCommandSignature for DispatchMesh");
                m_info.meshShaders = m_info.taskShaders = true;
                m_info.meshLimits = {{65535, 65535, 65535}, 1u << 22, {128, 128, 128}, 128};
                m_info.taskLimits = m_info.meshLimits;
                m_info.maxMeshVertices = m_info.maxMeshPrimitives = 256;
                m_info.maxTaskPayloadBytes = 16 * 1024;
            }
            return {};
        }

        auto Info() const -> const DeviceInfo& override { return m_info; }

        auto Budget() const -> MemoryBudget override
        {
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (!m_adapter || FAILED(m_adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
                return {};
            return {info.CurrentUsage, info.Budget, true};
        }

        auto PipelineCache() -> Result<std::vector<std::byte>> override
        {
            return m_pipelines.Export();
        }

        auto CreateSwapchain(const SwapchainDesc& desc) -> Result<std::unique_ptr<NativeSwapchain>> override
        {
            if (!m_factory)
                return std::unexpected(Error{ErrorCode::InvalidState, "D3D12: enable presentation at device creation"});
            return MakeSwapchain(*m_queues[0].queue.Get(), *m_factory.Get(), desc);
        }

        auto CreateBuffer(const BufferDesc& desc) -> Result<NativePtr> override
        {
            D3D12_RESOURCE_DESC1 buffer{};
            buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width = desc.size;
            buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
            buffer.SampleDesc.Count = 1;
            buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            D3D12_HEAP_TYPE heap = D3D12_HEAP_TYPE_DEFAULT;
            switch (desc.memory)
            {
            case Memory::Device: buffer.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; break;
            case Memory::Upload: heap = D3D12_HEAP_TYPE_UPLOAD; break;
            case Memory::Readback: heap = D3D12_HEAP_TYPE_READBACK; break;
            }
            return m_memory.Allocate(*m_device.Get(), buffer, heap, desc.label);
        }

        static auto TextureLayout(const TextureDesc& desc, UINT16 mips) -> D3D12_RESOURCE_DESC1
        {
            D3D12_RESOURCE_DESC1 texture{};
            texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texture.Width = desc.width;
            texture.Height = desc.height;
            texture.DepthOrArraySize = 1;
            texture.MipLevels = mips;
            // The same depth allocation is viewed as D32_FLOAT for writing
            // and R32_FLOAT when sampled by a later pass.
            const bool depth = desc.format == Format::D32Float;
            texture.Format = depth ? DXGI_FORMAT_R32_TYPELESS : NativeFormat(desc.format);
            texture.SampleDesc.Count = 1;
            if (!IsCompressed(desc.format))
                texture.Flags = depth ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            if (desc.storage) texture.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            return texture;
        }

        auto CreateTexture(const TextureDesc& desc) -> Result<NativePtr> override
        {
            return m_memory.Allocate(*m_device.Get(), TextureLayout(desc, 1), D3D12_HEAP_TYPE_DEFAULT, desc.label);
        }

        auto CreateTextureSet(const TextureDesc& desc, std::uint32_t mips, std::uint32_t layers)
            -> Result<std::vector<NativePtr>> override
        {
            // A D3D12 array SRV would require Texture2DArray in the shader. Place independent 2D
            // mip chains in a common heap so every layer keeps the ordinary Texture2D interface.
            const auto layout = TextureLayout(desc, static_cast<UINT16>(mips));
            const auto size = m_device->GetResourceAllocationInfo2(0, 1, &layout, nullptr);
            if (!size.SizeInBytes || size.SizeInBytes > UINT64_MAX / layers || size.SizeInBytes == UINT64_MAX)
                return Failure(E_INVALIDARG, "Invalid texture set allocation requirements");
            D3D12_HEAP_DESC heapDesc{};
            heapDesc.SizeInBytes = size.SizeInBytes * layers;
            heapDesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
            heapDesc.Properties.CreationNodeMask = heapDesc.Properties.VisibleNodeMask = 1;
            heapDesc.Flags = IsCompressed(desc.format) ? D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES
                                                       : D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES;
            ComPtr<ID3D12Heap> heap;
            auto hr = m_device->CreateHeap(&heapDesc, IID_PPV_ARGS(&heap));
            if (FAILED(hr)) return Failure(hr, "Create texture set heap " + desc.label);
            SetLabel(heap.Get(), desc.label);
            std::vector<NativePtr> views;
            views.reserve(std::size_t(mips) * layers);
            for (UINT layer = 0; layer < layers; ++layer)
            {
                ComPtr<ID3D12Resource> image;
                hr = m_device->CreatePlacedResource2(heap.Get(), size.SizeInBytes * layer, &layout,
                    D3D12_BARRIER_LAYOUT_UNDEFINED, nullptr, 0, nullptr, IID_PPV_ARGS(&image));
                if (FAILED(hr)) return Failure(hr, "Place texture set layer " + desc.label);
                SetLabel(image.Get(), desc.label + " layer " + std::to_string(layer));
                for (UINT mip = 0; mip < mips; ++mip)
                {
                    auto view = std::make_unique<Resource>();
                    view->textureHeap = heap;
                    view->object = image;
                    view->mip = mip;
                    view->desc = layout;
                    view->desc.Width = std::max(1u, desc.width >> mip);
                    view->desc.Height = std::max(1u, desc.height >> mip);
                    views.push_back(std::move(view));
                }
            }
            return views;
        }

        auto CreatePipeline(const PipelineDesc& desc) -> Result<NativePtr> override
        {
            return m_pipelines.Create(*m_device.Get(), desc);
        }

        auto Write(NativeResource& native, std::uint64_t offset, std::span<const std::byte> bytes) -> Result<void> override
        {
            auto* buffer = static_cast<Resource&>(native).object.Get();
            void* mapped = nullptr;
            const D3D12_RANGE empty{};
            if (const HRESULT hr = buffer->Map(0, &empty, &mapped); FAILED(hr))
                return Failure(hr, "Map upload buffer");
            std::memcpy(static_cast<std::byte*>(mapped) + offset, bytes.data(), bytes.size());
            const D3D12_RANGE written{offset, offset + bytes.size()};
            buffer->Unmap(0, &written);
            return {};
        }

        auto Read(NativeResource& native, std::uint64_t offset, std::span<std::byte> bytes) -> Result<void> override
        {
            auto* buffer = static_cast<Resource&>(native).object.Get();
            void* mapped = nullptr;
            const D3D12_RANGE read{offset, offset + bytes.size()};
            if (const HRESULT hr = buffer->Map(0, &read, &mapped); FAILED(hr))
                return Failure(hr, "Map readback buffer");
            std::memcpy(bytes.data(), static_cast<std::byte*>(mapped) + offset, bytes.size());
            const D3D12_RANGE empty{};
            buffer->Unmap(0, &empty);
            return {};
        }

        auto Record(std::uint32_t queue) -> Result<std::unique_ptr<Encoder>> override
        {
            auto encoder = std::make_unique<CommandEncoder>(m_pool, *this, m_queues[queue].timestampPeriodNs);
            if (auto result = encoder->Initialize(*m_device.Get(), *m_signature.Get(), *m_computeSignature.Get(),
                                                  m_meshSignature.Get()); !result)
                return std::unexpected(result.error());
            return encoder;
        }

        auto Submit(std::uint32_t queue, std::span<Encoder* const> lists, std::span<const NativeWait> waits,
                    std::uint64_t signal) -> Result<void> override
        {
            std::vector<ID3D12CommandList*> native;
            native.reserve(lists.size());
            for (auto* encoder : lists)
                native.push_back(static_cast<CommandEncoder*>(encoder)->List());
            auto& target = m_queues[queue];
            // D3D12 fence waits apply to the queue, not a particular consuming stage.
            for (const auto& wait : waits)
            {
                const HRESULT hr = target.queue->Wait(m_queues[wait.queue].fence.Get(), wait.value);
                if (FAILED(hr))
                    return QueueFailure(hr, "ID3D12CommandQueue::Wait");
            }
            target.queue->ExecuteCommandLists(static_cast<UINT>(native.size()), native.data());
            if (const HRESULT hr = target.queue->Signal(target.fence.Get(), signal); FAILED(hr))
            {
                // ExecuteCommandLists already accepted the batch. We have no safe
                // retirement point and must prevent a retry or premature reuse.
                if (SUCCEEDED(m_device->GetDeviceRemovedReason()))
                    m_device->RemoveDevice();
                return QueueFailure(hr, "ID3D12CommandQueue::Signal");
            }
            return {};
        }

        auto Completed(std::uint32_t queue) -> Result<std::uint64_t> override
        {
            const auto value = m_queues[queue].fence->GetCompletedValue();
            if (value == UINT64_MAX)
                return QueueFailure(DXGI_ERROR_DEVICE_REMOVED, "device removed waiting for GPU");
            return value;
        }

        auto Wait(std::uint32_t queue, std::uint64_t value) -> Result<void> override
        {
            auto completed = Completed(queue);
            if (!completed)
                return std::unexpected(completed.error());
            if (*completed < value)
            {
                // A null event makes SetEventOnCompletion block this thread.
                if (const HRESULT hr = m_queues[queue].fence->SetEventOnCompletion(value, nullptr); FAILED(hr))
                    return QueueFailure(hr, "ID3D12Fence::SetEventOnCompletion");
                if (auto result = Completed(queue); !result)
                    return std::unexpected(result.error());
            }
            return CheckDiagnostics();
        }

    private:
        auto QueueFailure(HRESULT hr, std::string operation) const -> std::unexpected<Error>
        {
            const HRESULT reason = m_device->GetDeviceRemovedReason();
            if (SUCCEEDED(reason))
                return Failure(hr, std::move(operation));

            ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
            if (SUCCEEDED(m_device.As(&dred)))
            {
                D3D12_DRED_PAGE_FAULT_OUTPUT1 fault{};
                if (SUCCEEDED(dred->GetPageFaultAllocationOutput1(&fault)) && fault.PageFaultVA)
                {
                    operation += ", DRED page fault GPU VA " + std::to_string(fault.PageFaultVA);
                    auto* allocation = fault.pHeadRecentFreedAllocationNode;
                    if (allocation && allocation->ObjectNameA)
                        operation.append(", recently freed ").append(allocation->ObjectNameA);
                }
                D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 data{};
                if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput1(&data)))
                {
                    for (auto* node = data.pHeadAutoBreadcrumbNode; node; node = node->pNext)
                    {
                        if (!node->pLastBreadcrumbValue || *node->pLastBreadcrumbValue >= node->BreadcrumbCount)
                            continue;
                        operation += ", DRED breadcrumb " + std::to_string(*node->pLastBreadcrumbValue)
                                   + "/" + std::to_string(node->BreadcrumbCount);
                        if (node->pCommandQueueDebugNameA)
                            operation.append(" on ").append(node->pCommandQueueDebugNameA);
                        break;
                    }
                }
            }
            if (m_diagnostic) m_diagnostic(true, operation);
            return std::unexpected(Error{ErrorCode::DeviceLost, "D3D12: " + operation, reason});
        }

        auto CheckDiagnostics() -> Result<void>
        {
            if (!m_debug)
                return {};
            const std::lock_guard lock(m_diagnosticLock);
            const auto count = m_debug->GetNumStoredMessagesAllowedByRetrievalFilter();
            for (; m_nextMessage < count; ++m_nextMessage)
            {
                SIZE_T size = 0;
                if (FAILED(m_debug->GetMessage(m_nextMessage, nullptr, &size)))
                    continue;
                std::vector<std::byte> data(size);
                auto* message = reinterpret_cast<D3D12_MESSAGE*>(data.data());
                if (SUCCEEDED(m_debug->GetMessage(m_nextMessage, message, &size)) &&
                    message->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
                {
                    // The pipeline library handles these specific cache misses
                    // synchronously and falls back to the original shaders.
                    if (message->ID == D3D12_MESSAGE_ID_CREATEPIPELINELIBRARY_INVALIDLIBRARYBLOB ||
                        message->ID == D3D12_MESSAGE_ID_CREATEPIPELINELIBRARY_DRIVERVERSIONMISMATCH ||
                        message->ID == D3D12_MESSAGE_ID_CREATEPIPELINELIBRARY_ADAPTERVERSIONMISMATCH ||
                        message->ID == D3D12_MESSAGE_ID_CREATEPIPELINELIBRARY_UNSUPPORTED)
                        continue;
                    const bool error = message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR;
                    if (m_diagnostic) m_diagnostic(error, message->pDescription);
                    if (!error) continue;
                    ++m_nextMessage;
                    return Failure(E_FAIL, message->pDescription);
                }
            }
            return {};
        }

        decltype(DeviceDesc::diagnostic) m_diagnostic{};
        DeviceInfo m_info;
        ComPtr<IDXGIFactory6> m_factory;
        ComPtr<IDXGIAdapter3> m_adapter;
        ComPtr<ID3D12Device10> m_device;
        struct QueueState
        {
            ComPtr<ID3D12CommandQueue> queue;
            ComPtr<ID3D12Fence> fence;
            double timestampPeriodNs{};
        };
        std::array<QueueState, 3> m_queues;
        ComPtr<ID3D12CommandSignature> m_signature;
        ComPtr<ID3D12CommandSignature> m_computeSignature;
        ComPtr<ID3D12CommandSignature> m_meshSignature;
        ComPtr<ID3D12InfoQueue> m_debug;
        RecorderPool m_pool;
        MemoryPool m_memory;
        PipelineCacheStore m_pipelines;
        std::mutex m_diagnosticLock;
        UINT64 m_nextMessage = 0;
    };
}

namespace NGIN::Graphics::D3D12
{
    auto CreateDevice(const DeviceDesc& desc) -> Result<std::unique_ptr<Device>>
    {
        auto backend = std::make_unique<Detail::NativeDevice>();
        if (auto result = backend->Initialize(desc); !result)
            return std::unexpected(result.error());
        return std::make_unique<Device>(std::move(backend));
    }
}
