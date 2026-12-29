#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace NGIN::Graphics
{
    enum class ErrorCode
    {
        InvalidArgument, InvalidState, Unsupported, Unavailable, OutOfMemory,
        DeviceLost, BackendFailure, Timeout, SurfaceChanged
    };

    struct Error
    {
        ErrorCode code;
        std::string message;
        std::int64_t nativeCode = 0;
    };

    template<class T>
    using Result = std::expected<T, Error>;

    enum class Api { Vulkan, D3D12, OpenGL };
    enum class Queue { Graphics, Compute, Transfer };
    enum class Memory { Device, Upload, Readback };
    enum class BindingType { ReadBuffer, WriteBuffer, SampledTexture, Sampler, StorageTexture, AccelerationStructure };
    enum class Filter { Nearest, Linear };
    enum class Format
    {
        RGBA8, BGRA8, R8, D32Float, RGBA16Float, NoColor,
        RGBA8Srgb, BC1, BC1Srgb, BC3, BC3Srgb, BC5, BC7, BC7Srgb, R32Float, RGBA32Float
    };

    constexpr auto IsCompressed(Format f) -> bool { return f >= Format::BC1 && f <= Format::BC7Srgb; }
    constexpr auto BlockExtent(Format f) -> std::uint32_t { return IsCompressed(f) ? 4u : 1u; }
    constexpr auto BytesPerBlock(Format f) -> std::uint32_t
    {
        if (IsCompressed(f)) return f == Format::BC1 || f == Format::BC1Srgb ? 8u : 16u;
        if (f == Format::RGBA32Float) return 16u;
        return f == Format::R8 ? 1u : f == Format::RGBA16Float ? 8u : f == Format::NoColor ? 0u : 4u;
    }

    constexpr auto IsStorageFormat(Format f) -> bool { return f == Format::R32Float || f == Format::RGBA32Float; }
    constexpr auto IsColorFormat(Format f) -> bool
    {
        return f >= Format::RGBA8 && f <= Format::RGBA32Float && !IsCompressed(f) &&
               f != Format::NoColor && f != Format::D32Float;
    }

    struct Sampling
    {
        std::uint32_t maxAnisotropy = 1;
        bool repeat = false;
        float minLod = 0, maxLod = 32;
        auto operator==(const Sampling&) const -> bool = default;
    };
    enum class DepthMode { Disabled, LessEqual, GreaterEqual };
    enum class Access
    {
        Undefined, CopySource, CopyDest, ComputeRead, ComputeWrite, VertexRead,
        IndexRead, IndirectRead, ColorAttachment, FragmentRead, Present, HostRead, DepthRead, DepthWrite
    };

    struct DeviceDesc
    {
        bool validation = false;
        bool allowSoftware = false;
        bool presentation = false;
        std::span<const std::byte> pipelineCache{};
        // Optional. May run on a driver thread. Do not reenter the device.
        void (*diagnostic)(bool error, std::string_view message) noexcept{};
    };

    enum class WindowSystem { Win32, Xcb, Wayland };
    struct NativeWindow
    {
        WindowSystem system;
        void* display;
        std::uintptr_t window;
    };

    struct SwapchainDesc
    {
        NativeWindow window;
        std::uint32_t width, height;
        bool vsync = true;
        // Explicit Windows HDR experiment. A successful request supplies linear RGBA16Float scRGB.
        bool scRgb = false;
    };

    // Workgroup counts apply to a dispatch. Local sizes apply to one shader group.
    struct GroupLimits
    {
        std::array<std::uint32_t, 3> maxGroups{};
        std::uint32_t maxTotalGroups{};
        std::array<std::uint32_t, 3> maxSize{};
        std::uint32_t maxInvocations{};
    };

    struct DeviceInfo
    {
        Api api{};
        std::string adapter;
        bool software = false;
        std::uint32_t maxDrawCount = 1;
        // Equal indices mean the roles share one native queue and timeline.
        std::array<std::uint32_t, 3> queues{0, 0, 0};
        std::uint32_t maxSampledTextures = 1;
        bool cacheRestored = false;
        std::string driver{};
        // Zero means unreported. Individual formats may impose tighter limits.
        std::uint32_t vendorId = 0, deviceId = 0;
        std::uint32_t maxTextureWidth = 0, maxTextureHeight = 0;
        double graphicsTimestampPeriodNs = 0;
        std::uint32_t graphicsTimestampValidBits = 0;
        // Adapter inventory only. No value means the provider did not query
        // the feature. These flags do not enable a pipeline stage.
        std::optional<bool> nativeMeshShader{}, nativeTaskShader{};
        bool gpuTimestamps = false; // Native query and readback support on all exposed queues.
        bool meshShaders = false, taskShaders = false;
        GroupLimits meshLimits{}, taskLimits{};
        std::uint32_t maxMeshVertices{}, maxMeshPrimitives{}, maxTaskPayloadBytes{};
        std::uint32_t maxTextureLayers{};
        std::optional<bool> nativeRayQuery{};
        std::uint32_t maxAnisotropy = 1;
        bool bcTextures = false;
        std::uint32_t maxStorageTextures = 0;
        std::uint32_t maxColorAttachments = 1;
        bool independentBlend = false;
        bool rayQueries = false; // Inline triangle queries from compute.
    };

    struct MemoryBudget
    {
        std::uint64_t usage = 0;
        std::uint64_t budget = 0;
        bool available = false;
    };

    struct BufferDesc
    {
        std::uint64_t size = 0;
        Memory memory = Memory::Device;
        std::string label;
    };

    struct TextureDesc
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        Format format = Format::RGBA8;
        std::string label;
        bool storage = false; // Opt in to compute reads and writes through a typed RWTexture2D.
    };

    struct BindingLayout
    {
        std::uint32_t slot;
        BindingType type;
        std::uint32_t stride = 0; // structured buffer element size in bytes
        std::uint32_t count = 1; // fixed-size sampled texture array
        Format storageFormat = Format::NoColor; // Required for StorageTexture.
    };

    inline constexpr std::uint32_t MaxColorAttachments = 8;

    struct ColorTarget
    {
        Format format = Format::RGBA8;
        bool premultipliedAlpha = false;
    };

    struct PipelineDesc
    {
        std::span<const std::byte> compute, vertex, fragment;
        std::span<const BindingLayout> bindings;
        Format colorFormat = Format::RGBA8; // NoColor selects a depth-only pipeline.
        bool premultipliedAlpha = false;
        std::string label;
        DepthMode depth = DepthMode::Disabled;
        // A mesh shader replaces the vertex stage. A task shader may feed the mesh stage.
        std::span<const std::byte> mesh{}, task{};
        bool maskedDepth = false; // NoColor with a fragment shader for coverage tests.
        std::span<const ColorTarget> additionalColors{}; // SV_Target1 and above.
        bool depthReadOnly = false;
    };

    template<class Image>
    struct ColorView
    {
        Image target{};
        std::array<float, 4> clearColor{};
        bool preserve = false; // Load instead of clear.
        bool discard = false;  // Discard instead of store.
    };

    template<class Image>
    struct DepthView
    {
        Image target{};
        float clearDepth = 1.f;
        bool preserve = false;
        bool discard = false;
        bool readOnly = false; // Requires preserve and store.
    };

    struct Rendering
    {
        std::array<float, 4> clearColor{};
        bool preserve = false;
        float clearDepth = 1.f;
    };

    struct Rect
    {
        std::uint32_t x, y, width, height;
    };

    struct DrawIndexedArguments
    {
        std::uint32_t indexCount, instanceCount, firstIndex;
        std::int32_t vertexOffset;
        std::uint32_t firstInstance;
    };
    static_assert(sizeof(DrawIndexedArguments) == 20);

    struct DispatchArguments
    {
        std::uint32_t x, y = 1, z = 1;
    };
    static_assert(sizeof(DispatchArguments) == 12);

    struct DispatchMeshArguments
    {
        std::uint32_t x, y = 1, z = 1;
    };
    static_assert(sizeof(DispatchMeshArguments) == 12);

    class Device;
}
