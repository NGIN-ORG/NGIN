#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <functional>
#include <optional>
#include <unordered_map>

namespace NGIN::RenderGraph
{
    namespace Detail
    {
        struct Layout;

        struct HandleHash
        {
            auto operator()(Graphics::ResourceHandle handle) const noexcept -> std::size_t
            {
                return std::hash<std::uint64_t>{}(handle.device ^
                    (std::uint64_t(handle.generation) << 32) ^ handle.slot);
            }
        };
    }

    /// One frame's physical allocations. The device must outlive these.
    /// Release after workers finish recording. Command lists retain their own pins.
    class Resources
    {
    public:
        ~Resources();
        Resources(const Resources&) = delete;
        auto operator=(const Resources&) -> Resources& = delete;
        [[nodiscard]] auto operator[](Graphics::Texture) const -> Graphics::Texture;
        [[nodiscard]] auto operator[](Graphics::Buffer) const -> Graphics::Buffer;

    private:
        friend class Plan;
        Resources(Graphics::Device&, std::shared_ptr<const Detail::Layout>);
        [[nodiscard]] auto Resolve(Graphics::ResourceHandle) const -> Graphics::ResourceHandle;
        Graphics::Device& m_device;
        std::shared_ptr<const Detail::Layout> m_layout;
        std::vector<Graphics::Texture> m_textures;
        std::vector<Graphics::Buffer> m_buffers;
    };

    struct ResourceUse
    {
        Graphics::ResourceHandle handle;
        Graphics::Access access;
        bool preserve = false; // write needs the previous contents
        std::optional<Graphics::BufferRange> range{}; // byte interval for copies
    };

    using RecordPass = std::function<Graphics::Result<void>(Graphics::CommandRecorder&, const Resources&)>;

    struct Pass
    {
        std::string name;
        Graphics::Queue queue;
        std::vector<ResourceUse> uses;
        RecordPass record;
        bool sideEffect = false;
        std::vector<std::size_t> after;
    };

    struct Barrier
    {
        Graphics::ResourceHandle handle;
        Graphics::Access before;
        Graphics::Access after;
    };

    struct Dependency
    {
        std::size_t pass;
        Graphics::Access consumer; // Undefined waits for all stages
    };

    struct ScheduledPass
    {
        std::string name;
        Graphics::Queue queue;
        std::vector<Graphics::ResourceAccess> resources;
        std::vector<Barrier> barriers;
        std::vector<Dependency> dependencies;
        std::vector<Graphics::WaitPoint> externalWaits;
        RecordPass record;
        std::vector<Graphics::BufferRegion> regions;
    };

    struct TextureLifetime
    {
        Graphics::Texture texture;
        Graphics::TextureDesc desc;
        std::size_t slot, firstPass, lastPass;
    };

    struct BufferLifetime
    {
        Graphics::Buffer buffer;
        Graphics::BufferDesc desc;
        std::size_t slot, firstPass, lastPass;
    };

    /// State of a caller-owned export after a successful frame submission.
    /// One point per physical queue can be needed for disjoint copy regions.
    struct History
    {
        Graphics::ResourceHandle handle;
        Graphics::Access access;
        std::uint64_t capacity;
        std::vector<Graphics::QueuePoint> ready;
    };

    /// Graph-local payload only. The plan allocates all physical slots together.
    /// Imported resources, native heap overhead and alignment are excluded.
    struct FrameReport
    {
        std::uint64_t logicalBytes{}, textureBytes{}, bufferBytes{};
        std::vector<std::optional<double>> passNanoseconds;
        std::string text;
    };

    /// Passes are indexed in execution order. Each Record call can run on a different worker.
    class Plan
    {
    public:
        [[nodiscard]] auto Passes() const -> std::span<const ScheduledPass> { return m_passes; }
        [[nodiscard]] auto PhysicalTextureCount() const -> std::size_t;
        [[nodiscard]] auto PhysicalBufferCount() const -> std::size_t;
        /// Live graph-local textures in first-use order. The pass interval is inclusive.
        /// Sharing a slot means the same physical allocation backs multiple textures.
        [[nodiscard]] auto TextureLifetimes() const -> std::span<const TextureLifetime> { return m_textures; }
        [[nodiscard]] auto BufferLifetimes() const -> std::span<const BufferLifetime> { return m_buffers; }
        [[nodiscard]] auto Allocate(Graphics::Device&) const -> Graphics::Result<std::unique_ptr<Resources>>;
        [[nodiscard]] auto Record(Graphics::Device&, std::size_t pass, const Resources&) const
            -> Graphics::Result<Graphics::CommandList>;
        [[nodiscard]] auto Submit(Graphics::Device&, std::span<Graphics::CommandList>) const
            -> Graphics::Result<std::vector<Graphics::QueuePoint>>;
        [[nodiscard]] auto Execute(Graphics::Device&) const -> Graphics::Result<std::vector<Graphics::QueuePoint>>;
        [[nodiscard]] auto CaptureHistory(Graphics::ResourceHandle, std::span<const Graphics::QueuePoint>) const
            -> Graphics::Result<History>;
        /// Match a Submit/Execute result to drained timings in execution order.
        /// Missing samples stay empty. Values are per-pass GPU intervals in nanoseconds.
        [[nodiscard]] auto PassTimings(std::span<const Graphics::QueuePoint> points,
                                       std::span<const Graphics::GpuTiming> samples) const
            -> Graphics::Result<std::vector<std::optional<double>>>;
        /// Describe the compiled schedule, dependencies, lifetimes and transient peak.
        /// Supply submission points and drained samples for per-pass GPU intervals.
        [[nodiscard]] auto Inspect(std::span<const Graphics::QueuePoint> points = {},
                                   std::span<const Graphics::GpuTiming> samples = {}) const
            -> Graphics::Result<FrameReport>;

    private:
        friend class Graph;
        explicit Plan(std::shared_ptr<const Detail::Layout> layout) : m_layout(std::move(layout)) {}
        std::shared_ptr<const Detail::Layout> m_layout;
        std::vector<ScheduledPass> m_passes;
        std::vector<TextureLifetime> m_textures;
        std::vector<BufferLifetime> m_buffers;
        std::vector<History> m_exports;
    };

    /// Each write defines a new version of its declared interval.
    class Graph
    {
    public:
        [[nodiscard]] auto Import(Graphics::ResourceHandle, Graphics::Access initial,
                                  std::optional<Graphics::QueuePoint> ready = {}) -> Graphics::Result<void>;
        /// Declare the actual byte capacity for range-aware copies.
        [[nodiscard]] auto ImportBuffer(Graphics::Buffer, std::uint64_t bytes, Graphics::Access initial,
                                        std::optional<Graphics::QueuePoint> ready = {}) -> Graphics::Result<void>;
        [[nodiscard]] auto ImportHistory(const History&) -> Graphics::Result<void>;
        /// Graph-local handle. Resolve it through Resources inside a pass.
        [[nodiscard]] auto CreateTexture(Graphics::TextureDesc) -> Graphics::Result<Graphics::Texture>;
        /// Frame-local device memory. Import host-visible buffers instead.
        [[nodiscard]] auto CreateBuffer(Graphics::BufferDesc) -> Graphics::Result<Graphics::Buffer>;
        /// Imported and unknown handles have no graph-local descriptor.
        [[nodiscard]] auto Describe(Graphics::Texture) const -> std::optional<Graphics::TextureDesc>;
        [[nodiscard]] auto DescribeBuffer(Graphics::Buffer) const -> std::optional<Graphics::BufferDesc>;
        auto Add(Pass pass) -> std::size_t;
        /// Export imported resources only. Transients cannot escape the frame.
        [[nodiscard]] auto Compile(std::span<const Graphics::ResourceHandle> outputs = {},
                                   bool reuseTransients = true) const -> Graphics::Result<Plan>;

    private:
        struct Input
        {
            Graphics::ResourceHandle handle;
            Graphics::Access initial;
            std::vector<Graphics::QueuePoint> ready;
            std::optional<Graphics::TextureDesc> texture;
            std::optional<Graphics::BufferDesc> buffer;
            std::uint64_t capacity = 0;
        };
        std::uint64_t m_device = 0;
        std::unordered_map<Graphics::ResourceHandle, std::size_t, Detail::HandleHash> m_indices;
        std::vector<Input> m_inputs;
        std::vector<Pass> m_passes;
    };
}
