#pragma once

#include <NGIN/Graphics/Types.hpp>

namespace NGIN::Graphics
{
    // Private provider interface. The public device keeps all referenced objects
    // and encoders alive until their last queue point has completed.
    struct NativeResource
    {
        virtual ~NativeResource() = default;
    };
    using NativePtr = std::unique_ptr<NativeResource>;
    using NativeColor = ColorView<NativeResource*>;
    using NativeDepth = DepthView<NativeResource*>;

    struct NativeImage
    {
        NativePtr resource;
        TextureDesc desc;
        Access initial = Access::Present;
    };

    class NativeSwapchain
    {
    public:
        virtual ~NativeSwapchain() = default;
        virtual auto Acquire() -> Result<NativeImage> = 0;
        virtual auto Present() -> Result<void> = 0;
    };

    struct NativeBinding
    {
        BindingLayout layout;
        NativeResource* resource; // null for samplers
        Filter filter = Filter::Nearest;
        std::span<NativeResource* const> textures{};
        std::uint32_t mips = 1;
        Sampling sampling{};
        std::span<const std::uint32_t> mipCounts{};
        auto Levels(std::uint32_t index) const -> std::uint32_t
        {
            return mipCounts.empty() ? mips : mipCounts[index];
        }
    };

    struct NativeWait
    {
        std::uint32_t queue;
        std::uint64_t value;
        Access consumer;
    };

    struct NativeTimestamps
    {
        std::uint64_t begin, end;
        double periodNs;
        std::uint32_t validBits;
    };

    class Encoder
    {
    public:
        virtual ~Encoder() = default;
        virtual void SetName(const std::string&) {}
        // A successful start requires an end timestamp at Close. Read only after queue completion.
        virtual auto BeginTiming() -> Result<void>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "GPU timestamp queries unavailable"});
        }
        virtual auto ReadTiming() -> Result<NativeTimestamps>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "GPU timestamp queries unavailable"});
        }
        virtual auto Barrier(NativeResource&, Access before, Access after) -> Result<void> = 0;
        /// A dedicated graphics recording owns all temporary input and scratch allocations.
        virtual auto BuildAccelerationStructure(std::span<const std::array<float, 3>>, bool, const NativeResource*)
            -> Result<NativePtr>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "Inline ray queries unavailable"});
        }
        virtual auto CopyBuffer(NativeResource& src, std::uint64_t srcOffset, NativeResource& dst,
                                std::uint64_t dstOffset, std::uint64_t bytes) -> Result<void> = 0;
        virtual auto CopyTexture(NativeResource& texture, NativeResource& buffer,
                                 std::uint32_t rowPitch, bool toTexture, Rect region, std::uint64_t offset) -> Result<void> = 0;
        virtual auto Bind(NativeResource& pipeline, std::span<const NativeBinding>) -> Result<void> = 0;
        virtual auto Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void> = 0;
        virtual auto DispatchIndirect(NativeResource& args, std::uint64_t byteOffset) -> Result<void> = 0;
        virtual auto BeginRendering(std::span<const NativeColor>, NativeDepth) -> Result<void> = 0;
        virtual auto Scissor(Rect) -> Result<void> = 0;
        virtual auto SetIndexBuffer(NativeResource&) -> Result<void> = 0; // uint32
        virtual auto DrawIndexed(const DrawIndexedArguments&) -> Result<void> = 0;
        virtual auto DispatchMesh(const DispatchMeshArguments&) -> Result<void>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "Mesh dispatch unavailable"});
        }
        virtual auto DispatchMeshIndirectCount(NativeResource&, NativeResource&, std::uint32_t) -> Result<void>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "Indirect mesh dispatch unavailable"});
        }
        virtual auto DrawIndexedIndirectCount(NativeResource& args, NativeResource& count,
                                              std::uint32_t maxDraws) -> Result<void> = 0;
        virtual auto EndRendering() -> Result<void> = 0;
        virtual auto Close() -> Result<void> = 0;
    };

    class Backend
    {
    public:
        virtual ~Backend() = default;
        virtual auto Info() const -> const DeviceInfo& = 0;
        virtual auto Budget() const -> MemoryBudget { return {}; }
        virtual auto PipelineCache() -> Result<std::vector<std::byte>>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "No native pipeline cache"});
        }
        virtual auto CreateSwapchain(const SwapchainDesc&) -> Result<std::unique_ptr<NativeSwapchain>>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "Presentation unavailable on this device"});
        }
        virtual auto CreateBuffer(const BufferDesc&) -> Result<NativePtr> = 0;
        virtual auto CreateTexture(const TextureDesc&) -> Result<NativePtr> = 0;
        virtual auto CreateTextureSet(const TextureDesc&, std::uint32_t, std::uint32_t) -> Result<std::vector<NativePtr>>
        {
            return std::unexpected(Error{ErrorCode::Unsupported, "Texture sets unavailable"});
        }
        virtual auto CreatePipeline(const PipelineDesc&) -> Result<NativePtr> = 0;
        virtual auto Write(NativeResource&, std::uint64_t offset, std::span<const std::byte>) -> Result<void> = 0;
        virtual auto Read(NativeResource&, std::uint64_t offset, std::span<std::byte>) -> Result<void> = 0;
        virtual auto Record(std::uint32_t queue) -> Result<std::unique_ptr<Encoder>> = 0;
        virtual auto Submit(std::uint32_t queue, std::span<Encoder* const> lists,
                            std::span<const NativeWait> waits, std::uint64_t signal) -> Result<void> = 0;
        virtual auto Completed(std::uint32_t queue) -> Result<std::uint64_t> = 0;
        virtual auto Wait(std::uint32_t queue, std::uint64_t value) -> Result<void> = 0;
    };
}
