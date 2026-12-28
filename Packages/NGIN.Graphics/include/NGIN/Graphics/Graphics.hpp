#pragma once

#include <NGIN/Graphics/Types.hpp>

namespace NGIN::Graphics
{
    class Backend;
    class NativeSwapchain;
    namespace Detail
    {
        struct Context;
        struct Recording;
        struct TextureCharge;
    }

    struct ResourceHandle
    {
        std::uint64_t device = 0;
        std::uint32_t slot = 0;
        std::uint32_t generation = 0;
        auto operator==(const ResourceHandle&) const -> bool = default;
    };

    struct Buffer : ResourceHandle {};
    struct Texture : ResourceHandle {};
    struct Pipeline : ResourceHandle {};
    struct AccelerationStructure : ResourceHandle {};
    using ColorAttachment = ColorView<Texture>;
    using DepthAttachment = DepthView<Texture>;

    struct ResourceAccess
    {
        ResourceHandle handle;
        Access access;
    };

    struct BufferRange
    {
        std::uint64_t offset, size;
    };

    /// Restrict one copy declaration to a byte interval. Check the expected
    /// physical size so a stale graph cannot discard an untracked suffix.
    struct BufferRegion
    {
        Buffer buffer;
        BufferRange range;
        std::uint64_t capacity;
    };

    struct Binding
    {
        ResourceHandle resource{};
        Filter filter = Filter::Nearest;
        std::span<const Texture> textures{};
        /// A single sampled texture. Pass every mip from the desired base through the end of one layer.
        std::span<const Texture> mipChain{};
        Sampling sampling{}; // Sampler bindings only.
        /// A descriptor array of independently sized resident mip chains.
        std::span<const std::span<const Texture>> mipChains{};
    };

    struct QueuePoint
    {
        std::uint64_t device = 0;
        std::uint32_t queue = 0;
        std::uint64_t value = 0;
        auto operator==(const QueuePoint&) const -> bool = default;
    };

    struct GpuTiming
    {
        std::string label;
        QueuePoint point;
        double nanoseconds{};
        // Masked native counters. Only comparable within the same device and queue.
        std::uint64_t beginTick{}, endTick{};
        double periodNs{};
        unsigned validBits{};
    };

    struct WaitPoint
    {
        QueuePoint point;
        Access consumer;
    };

    struct AcquiredImage
    {
        Texture texture;
        TextureDesc desc;
        Access initial;
    };

    /// One outstanding acquisition per chain. The host owns the native window.
    class Swapchain
    {
    public:
        ~Swapchain();
        Swapchain(const Swapchain&) = delete;
        auto operator=(const Swapchain&) -> Swapchain& = delete;
        [[nodiscard]] auto Acquire() -> Result<AcquiredImage>;
        /// Requires a graphics submission ending in Access::Present.
        [[nodiscard]] auto Present() -> Result<void>;

    private:
        friend class Device;
        Swapchain(std::shared_ptr<Detail::Context>, std::unique_ptr<NativeSwapchain>);
        std::shared_ptr<Detail::Context> m_context;
        std::shared_ptr<NativeSwapchain> m_chain;
        Texture m_current;
        QueuePoint m_lastUse{};
    };

    /// A closed, single-use list. An unsubmitted list releases all its pins on destruction.
    class CommandList
    {
    public:
        CommandList(CommandList&&) noexcept;
        auto operator=(CommandList&&) noexcept -> CommandList&;
        ~CommandList();

    private:
        friend class CommandRecorder;
        friend class Device;
        explicit CommandList(std::unique_ptr<Detail::Recording>);
        std::unique_ptr<Detail::Recording> m_recording;
    };

    /// Single writer. Separate recorders may be used on separate threads.
    class CommandRecorder
    {
    public:
        CommandRecorder(CommandRecorder&&) noexcept;
        auto operator=(CommandRecorder&&) noexcept -> CommandRecorder&;
        ~CommandRecorder();

        [[nodiscard]] auto Barrier(ResourceHandle, Access before, Access after) -> Result<void>;
        /// After initial barriers, pin the declared resources and prohibit other
        /// buffers, textures and transitions for the rest of this list.
        /// Ranged copies require an initial barrier, even for CopySource -> CopySource.
        [[nodiscard]] auto RestrictTo(std::span<const ResourceAccess>,
                                      std::span<const BufferRegion> regions = {}) -> Result<void>;
        [[nodiscard]] auto CopyBuffer(Buffer src, std::uint64_t srcOffset, Buffer dst,
                                      std::uint64_t dstOffset, std::uint64_t bytes) -> Result<void>;
        /// A copy uses the selected 2D view. Row pitch aligns to 256 bytes, buffer offset to 512.
        [[nodiscard]] auto CopyTexture(Texture, Buffer, std::uint32_t rowPitch, bool toTexture,
                                       std::optional<Rect> region = {}, std::uint64_t bufferOffset = 0) -> Result<void>;
        [[nodiscard]] auto Bind(Pipeline, std::span<const Binding>) -> Result<void>;
        [[nodiscard]] auto Dispatch(std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1) -> Result<void>;
        /// Read one DispatchArguments at a four-byte aligned offset in an IndirectRead device buffer.
        /// The producer must bound all three counts to at most 65,535 groups per axis.
        [[nodiscard]] auto DispatchIndirect(Buffer args, std::uint64_t byteOffset = 0) -> Result<void>;
        /// Pass an empty color handle and a D32Float depth texture for a depth-only pass.
        [[nodiscard]] auto BeginRendering(Texture target, const Rendering& = {}, Texture depth = {}) -> Result<void>;
        /// Explicit load/store per target, ordered by shader output location.
        [[nodiscard]] auto BeginAttachments(std::span<const ColorAttachment>, DepthAttachment = {}) -> Result<void>;
        [[nodiscard]] auto Scissor(Rect) -> Result<void>;
        [[nodiscard]] auto SetIndexBuffer(Buffer) -> Result<void>;
        [[nodiscard]] auto DrawIndexed(const DrawIndexedArguments&) -> Result<void>;
        [[nodiscard]] auto DrawIndexedIndirectCount(Buffer args, Buffer count, std::uint32_t maxDraws) -> Result<void>;
        [[nodiscard]] auto DispatchMesh(std::uint32_t x, std::uint32_t y = 1, std::uint32_t z = 1) -> Result<void>;
        /// Both buffers use IndirectRead. Each DispatchMeshArguments record starts a separate grid.
        [[nodiscard]] auto DispatchMeshIndirectCount(Buffer args, Buffer count, std::uint32_t maxDraws) -> Result<void>;
        [[nodiscard]] auto EndRendering() -> Result<void>;
        [[nodiscard]] auto Close() -> Result<CommandList>;

    private:
        friend class Device;
        explicit CommandRecorder(std::unique_ptr<Detail::Recording>);
        std::unique_ptr<Detail::Recording> m_recording;
    };

    class Device
    {
    public:
        explicit Device(std::unique_ptr<Backend>);
        ~Device();
        Device(const Device&) = delete;
        auto operator=(const Device&) -> Device& = delete;

        [[nodiscard]] auto Info() const -> const DeviceInfo&;
        [[nodiscard]] auto Budget() const -> MemoryBudget;
        [[nodiscard]] auto PipelineCache() -> Result<std::vector<std::byte>>;
        [[nodiscard]] auto CreateSwapchain(const SwapchainDesc&) -> Result<std::unique_ptr<Swapchain>>;
        [[nodiscard]] auto CreateBuffer(const BufferDesc&) -> Result<Buffer>;
        /// Opaque triangle list in world space. Copies vertices and submits the immutable
        /// build on Graphics. Pass ready to capture a dependency for another queue.
        [[nodiscard]] auto CreateAccelerationStructure(std::span<const std::array<float, 3>> vertices,
                                                       QueuePoint* ready = nullptr, bool allowUpdate = false)
            -> Result<AccelerationStructure>;
        /// Requires an update-enabled source and the same triangle order and count.
        /// Builds into separate storage. Both handles remain queryable and refittable.
        [[nodiscard]] auto RefitAccelerationStructure(AccelerationStructure source,
                                                      std::span<const std::array<float, 3>> vertices,
                                                      QueuePoint* ready = nullptr) -> Result<AccelerationStructure>;
        [[nodiscard]] auto CreateTexture(const TextureDesc&) -> Result<Texture>;
        /// Disjoint single-mip 2D views in mip + layer * mips order. Destroy each handle independently.
        [[nodiscard]] auto CreateTextureSet(const TextureDesc& base, std::uint32_t mips, std::uint32_t layers = 1)
            -> Result<std::vector<Texture>>;
        [[nodiscard]] auto CreatePipeline(const PipelineDesc&) -> Result<Pipeline>;
        [[nodiscard]] auto Destroy(ResourceHandle) -> Result<void>;
        [[nodiscard]] auto Write(Buffer, std::uint64_t offset, std::span<const std::byte>) -> Result<void>;
        [[nodiscard]] auto Read(Buffer, std::uint64_t offset, std::span<std::byte>) -> Result<void>;
        [[nodiscard]] auto Record(Queue role = Queue::Graphics, const std::string& label = {})
            -> Result<CommandRecorder>;
        /// On success every list is consumed. All lists must use the same physical queue.
        [[nodiscard]] auto Submit(std::span<CommandList>, std::span<const WaitPoint> waits = {}) -> Result<QueuePoint>;
        [[nodiscard]] auto Submit(CommandList&&, std::span<const WaitPoint> waits = {}) -> Result<QueuePoint>;
        [[nodiscard]] auto Poll(QueuePoint) -> Result<bool>;
        [[nodiscard]] auto Wait(QueuePoint) -> Result<void>;
        [[nodiscard]] auto Collect() -> Result<void>;
        /// Opt in before recording. Changing this flag affects only later recorders.
        [[nodiscard]] auto SetGpuTiming(bool enabled) -> Result<void>;
        /// Poll for completion and take the latest 2048 completed list samples. Never waits for the GPU.
        [[nodiscard]] auto DrainGpuTimings() -> Result<std::vector<GpuTiming>>;

    private:
        friend class TextureTable;
        auto BuildAccelerationStructure(std::span<const std::array<float, 3>>, QueuePoint*, bool,
                                        const AccelerationStructure*) -> Result<AccelerationStructure>;
        void Account(ResourceHandle, const std::shared_ptr<Detail::TextureCharge>&);
        std::shared_ptr<Detail::Context> m_context;
    };
}
