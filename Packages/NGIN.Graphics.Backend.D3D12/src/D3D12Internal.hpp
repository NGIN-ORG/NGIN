#pragma once

#include <NGIN/Graphics/Backend.hpp>

#include <mutex>
#include <utility>
#include <unordered_set>

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

namespace NGIN::Graphics::D3D12::Detail
{
    using Microsoft::WRL::ComPtr;

    [[nodiscard]] inline auto Failure(HRESULT hr, std::string operation) -> std::unexpected<Error>
    {
        ErrorCode code = ErrorCode::BackendFailure;
        switch (hr)
        {
        case DXGI_ERROR_DEVICE_REMOVED:
        case DXGI_ERROR_DEVICE_RESET:
        case DXGI_ERROR_DEVICE_HUNG:
        case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
            code = ErrorCode::DeviceLost;
            break;
        case E_OUTOFMEMORY: code = ErrorCode::OutOfMemory; break;
        case E_INVALIDARG: code = ErrorCode::InvalidArgument; break;
        case DXGI_ERROR_UNSUPPORTED:
        case E_NOINTERFACE: code = ErrorCode::Unsupported; break;
        }
        return std::unexpected(Error{code, "D3D12: " + operation, hr});
    }

    inline void SetLabel(ID3D12Object* object, const std::string& label)
    {
        if (label.empty())
            return;
        const int length = MultiByteToWideChar(CP_UTF8, 0, label.c_str(), -1, nullptr, 0);
        if (length > 0)
        {
            std::wstring name(static_cast<std::size_t>(length), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, label.c_str(), -1, name.data(), length);
            object->SetName(name.c_str());
        }
    }

    [[nodiscard]] constexpr auto NativeFormat(Format format) -> DXGI_FORMAT
    {
        switch (format)
        {
        case Format::NoColor: return DXGI_FORMAT_UNKNOWN;
        case Format::RGBA8: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case Format::RGBA8Srgb: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case Format::BC1: return DXGI_FORMAT_BC1_UNORM;
        case Format::BC1Srgb: return DXGI_FORMAT_BC1_UNORM_SRGB;
        case Format::BC3: return DXGI_FORMAT_BC3_UNORM;
        case Format::BC3Srgb: return DXGI_FORMAT_BC3_UNORM_SRGB;
        case Format::BC5: return DXGI_FORMAT_BC5_UNORM;
        case Format::BC7: return DXGI_FORMAT_BC7_UNORM;
        case Format::BC7Srgb: return DXGI_FORMAT_BC7_UNORM_SRGB;
        case Format::R32Float: return DXGI_FORMAT_R32_FLOAT;
        case Format::RGBA32Float: return DXGI_FORMAT_R32G32B32A32_FLOAT;
        case Format::BGRA8: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case Format::R8:    return DXGI_FORMAT_R8_UNORM;
        case Format::RGBA16Float: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case Format::D32Float: return DXGI_FORMAT_D32_FLOAT;
        }
        return DXGI_FORMAT_UNKNOWN;
    }

    struct HeapLease;

    struct Resource final : NativeResource
    {
        // Release the native object before returning the placement to its heap.
        std::shared_ptr<HeapLease> lease;
        ComPtr<ID3D12Heap> textureHeap;
        ComPtr<ID3D12Resource> object;
        D3D12_RESOURCE_DESC1 desc{};
        UINT mip{};

        [[nodiscard]] auto IsBuffer() const -> bool { return desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER; }
    };

    [[nodiscard]] auto MakeSwapchain(ID3D12CommandQueue& queue,
                                     IDXGIFactory6& factory, const SwapchainDesc& desc)
        -> Result<std::unique_ptr<NativeSwapchain>>;

    struct Pipeline final : NativeResource
    {
        ComPtr<ID3D12RootSignature> root;
        ComPtr<ID3D12PipelineState> state;
        bool compute = false;
        UINT textureCount = 0;
        UINT samplerCount = 0;
    };

    class PipelineCacheStore
    {
    public:
        auto Initialize(ID3D12Device10& device, std::span<const std::byte> data) -> Result<bool>;
        auto Export() -> Result<std::vector<std::byte>>;
        auto Create(ID3D12Device10& device, const PipelineDesc& desc) -> Result<NativePtr>;

    private:
        // The driver retains a pointer to the input bytes for the lifetime
        // of the library, even when the caller has released its cache.
        std::vector<std::byte> m_blob;
        ComPtr<ID3D12PipelineLibrary1> m_library;
        std::unordered_set<UINT64> m_keys;
        std::mutex m_mutex;
    };

    struct CommandStorage
    {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList7> commands;
        ComPtr<ID3D12DescriptorHeap> rtv;
        ComPtr<ID3D12DescriptorHeap> dsv;
        ComPtr<ID3D12QueryHeap> timestamps;
        NativePtr timingReadback;
        std::array<std::vector<ComPtr<ID3D12DescriptorHeap>>, 2> heaps;
        std::unique_ptr<CommandStorage> next;
    };

    // An encoder returns storage only when its recording has been discarded
    // or the owning device has observed the submission's fence.
    struct RecorderPool
    {
        std::mutex mutex;
        std::unique_ptr<CommandStorage> available;
        std::size_t count = 0;
    };

    class CommandEncoder final : public Encoder
    {
    public:
        CommandEncoder(RecorderPool& pool, Backend& provider, double periodNs)
            : m_pool(pool), m_provider(provider), m_periodNs(periodNs) {}
        ~CommandEncoder() override;
        auto Initialize(ID3D12Device10& device, ID3D12CommandSignature& signature, ID3D12CommandSignature& compute,
                        ID3D12CommandSignature* mesh) -> Result<void>;
        [[nodiscard]] auto List() const -> ID3D12GraphicsCommandList7* { return m_commands; }

        void SetName(const std::string& name) override { SetLabel(m_commands, name); }
        auto BeginTiming() -> Result<void> override;
        auto ReadTiming() -> Result<NativeTimestamps> override;
        auto Barrier(NativeResource&, Access before, Access after) -> Result<void> override;
        auto BuildAccelerationStructure(std::span<const std::array<float, 3>>, bool, const NativeResource*)
            -> Result<NativePtr> override;
        auto CopyBuffer(NativeResource&, std::uint64_t, NativeResource&, std::uint64_t, std::uint64_t) -> Result<void> override;
        auto CopyTexture(NativeResource&, NativeResource&, std::uint32_t, bool, Rect, std::uint64_t) -> Result<void> override;
        auto Bind(NativeResource&, std::span<const NativeBinding>) -> Result<void> override;
        auto Dispatch(std::uint32_t, std::uint32_t, std::uint32_t) -> Result<void> override;
        auto DispatchIndirect(NativeResource&, std::uint64_t) -> Result<void> override;
        auto BeginRendering(std::span<const NativeColor>, NativeDepth) -> Result<void> override;
        auto Scissor(Rect) -> Result<void> override;
        auto SetIndexBuffer(NativeResource&) -> Result<void> override;
        auto DrawIndexed(const DrawIndexedArguments&) -> Result<void> override;
        auto DispatchMesh(const DispatchMeshArguments&) -> Result<void> override;
        auto DispatchMeshIndirectCount(NativeResource&, NativeResource&, std::uint32_t) -> Result<void> override;
        auto DrawIndexedIndirectCount(NativeResource&, NativeResource&, std::uint32_t) -> Result<void> override;
        auto EndRendering() -> Result<void> override;
        auto Close() -> Result<void> override;

    private:
        // Shader-visible pages are private to the recorder. Old pages must stay
        // live through the last GPU use of this list, even after a heap switch.
        struct Page
        {
            ID3D12DescriptorHeap* heap = nullptr;
            D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
            D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
            UINT increment = 0;
            UINT available = 0;
            std::size_t next = 0;

            void Advance()
            {
                cpu.ptr += increment;
                gpu.ptr += increment;
                --available;
            }
        };
        auto Reserve(Page& page, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count) -> Result<void>;

        ID3D12Device10* m_device = nullptr;
        NativePtr m_buildInput, m_buildScratch;
        ID3D12CommandSignature* m_signature = nullptr;
        ID3D12CommandSignature* m_computeSignature = nullptr;
        ID3D12CommandSignature* m_meshSignature = nullptr;
        RecorderPool& m_pool;
        Backend& m_provider;
        double m_periodNs;
        bool m_timed{};
        std::unique_ptr<CommandStorage> m_storage;
        ID3D12GraphicsCommandList7* m_commands = nullptr;
        bool m_closed = false;
        Page m_textures;
        Page m_samplers;
        std::array<Resource*, MaxColorAttachments + 1> m_discard{};
        UINT m_discardCount{};
    };
}
