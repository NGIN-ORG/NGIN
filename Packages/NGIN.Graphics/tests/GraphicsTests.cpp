#include <NGIN/Graphics/Backend.hpp>
#include <NGIN/Graphics/FrameIntervals.hpp>
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Graphics/TextureTable.hpp>
#include <cstdlib>
#include <iostream>

namespace
{
    using namespace NGIN::Graphics;
    #define CHECK(test) do { if (!(test)) { std::cerr << __LINE__ << ": " #test "\n"; std::abort(); } } while (false)

    template<class T>
    auto Take(Result<T> result) -> T
    {
        if (!result)
        {
            std::cerr << result.error().message << '\n';
            std::abort();
        }
        return std::move(result).value();
    }

    struct Object : NativeResource
    {
        explicit Object(int& live) : m_live(live) { ++m_live; }
        ~Object() override { --m_live; }
        int& m_live;
    };

    class Commands final : public Encoder
    {
    public:
        explicit Commands(Result<NativeTimestamps> timing) : m_timing(std::move(timing)) {}
        auto BeginTiming() -> Result<void> override { m_timed = true; return {}; }
        auto ReadTiming() -> Result<NativeTimestamps> override
        {
            CHECK(m_timed);
            return m_timing;
        }
        auto Barrier(NativeResource&, Access, Access) -> Result<void> override { return {}; }
        auto CopyBuffer(NativeResource&, std::uint64_t, NativeResource&, std::uint64_t, std::uint64_t)
            -> Result<void> override { return {}; }
        auto CopyTexture(NativeResource&, NativeResource&, std::uint32_t, bool, Rect, std::uint64_t)
            -> Result<void> override { return {}; }
        auto Bind(NativeResource&, std::span<const NativeBinding>) -> Result<void> override { return {}; }
        auto Dispatch(std::uint32_t, std::uint32_t, std::uint32_t) -> Result<void> override { return {}; }
        auto DispatchIndirect(NativeResource&, std::uint64_t offset) -> Result<void> override
        {
            CHECK(offset == sizeof(DispatchArguments));
            return {};
        }
        auto BeginRendering(std::span<const NativeColor>, NativeDepth) -> Result<void> override { return {}; }
        auto Scissor(Rect) -> Result<void> override { return {}; }
        auto SetIndexBuffer(NativeResource&) -> Result<void> override { return {}; }
        auto DrawIndexed(const DrawIndexedArguments&) -> Result<void> override { return {}; }
        auto DispatchMesh(const DispatchMeshArguments&) -> Result<void> override { return {}; }
        auto DispatchMeshIndirectCount(NativeResource&, NativeResource&, std::uint32_t) -> Result<void> override { return {}; }
        auto DrawIndexedIndirectCount(NativeResource&, NativeResource&, std::uint32_t) -> Result<void> override { return {}; }
        auto EndRendering() -> Result<void> override { return {}; }
        auto Close() -> Result<void> override { return {}; }
    private:
        bool m_timed = false;
        Result<NativeTimestamps> m_timing;
    };

    struct MockSwapchain final : NativeSwapchain
    {
        int live = 0;
        auto Acquire() -> Result<NativeImage> override
        {
            return NativeImage{std::make_unique<Object>(live), {8, 8, Format::RGBA8, "window"}};
        }
        auto Present() -> Result<void> override { return {}; }
    };

    // Completion advances only when the test says so, independently on each queue.
    class Provider final : public Backend
    {
    public:
        DeviceInfo info{Api::Vulkan, "delayed queues", false, 1, {0, 1, 2}};
        Result<NativeTimestamps> timing = NativeTimestamps{0xfffffff0, 0x200000008, 0.5, 32};
        std::uint64_t completed[3]{};
        bool fail = false;
        bool removed = false;
        std::size_t submissions = 0;
        int live = 0;
        std::vector<NativeWait> waits;
        auto Info() const -> const DeviceInfo& override { return info; }
        auto CreateSwapchain(const SwapchainDesc&) -> Result<std::unique_ptr<NativeSwapchain>> override
        {
            return std::make_unique<MockSwapchain>();
        }
        auto CreateBuffer(const BufferDesc&) -> Result<NativePtr> override { return std::make_unique<Object>(live); }
        auto CreateTexture(const TextureDesc&) -> Result<NativePtr> override { return std::make_unique<Object>(live); }
        auto CreateTextureSet(const TextureDesc&, std::uint32_t mips, std::uint32_t layers)
            -> Result<std::vector<NativePtr>> override
        {
            std::vector<NativePtr> views;
            for (std::uint32_t i = 0; i < mips * layers; ++i) views.push_back(std::make_unique<Object>(live));
            return views;
        }
        auto CreatePipeline(const PipelineDesc&) -> Result<NativePtr> override { return std::make_unique<Object>(live); }
        auto Write(NativeResource&, std::uint64_t, std::span<const std::byte>) -> Result<void> override { return {}; }
        auto Read(NativeResource&, std::uint64_t, std::span<std::byte>) -> Result<void> override { return {}; }
        auto Record(std::uint32_t) -> Result<std::unique_ptr<Encoder>> override { return std::make_unique<Commands>(timing); }
        auto Submit(std::uint32_t, std::span<Encoder* const>, std::span<const NativeWait> dependencies, std::uint64_t)
            -> Result<void> override
        {
            ++submissions;
            if (removed) return std::unexpected(Error{ErrorCode::DeviceLost, "injected removal", -42});
            if (fail) return std::unexpected(Error{ErrorCode::BackendFailure, "injected queue failure"});
            waits.assign(dependencies.begin(), dependencies.end());
            return {};
        }
        auto Completed(std::uint32_t q) -> Result<std::uint64_t> override { return completed[q]; }
        auto Wait(std::uint32_t q, std::uint64_t v) -> Result<void> override { completed[q] = v; return {}; }
    };

    void Attachments()
    {
        auto provider = std::make_unique<Provider>();
        auto& info = provider->info;
        Device device(std::move(provider));
        const auto color = Take(device.CreateTexture({8, 8, Format::RGBA8}));
        const auto light = Take(device.CreateTexture({8, 8, Format::RGBA16Float}));
        const auto small = Take(device.CreateTexture({4, 8, Format::RGBA8}));
        const auto depth = Take(device.CreateTexture({8, 8, Format::D32Float}));
        const std::array<std::byte, 4> code{};
        std::array targets{ColorTarget{Format::RGBA16Float, true}};
        PipelineDesc draw{.vertex = code, .fragment = code, .depth = DepthMode::GreaterEqual,
                          .additionalColors = targets, .depthReadOnly = true};
        CHECK(!device.CreatePipeline(draw));
        info.maxColorAttachments = 2;
        CHECK(!device.CreatePipeline(draw));
        info.independentBlend = true;
        targets[0].format = Format::D32Float;
        CHECK(!device.CreatePipeline(draw));
        targets[0].format = Format::RGBA16Float;
        const auto read = Take(device.CreatePipeline(draw));
        draw.depthReadOnly = false;
        const auto write = Take(device.CreatePipeline(draw));
        draw.additionalColors = {};
        const auto single = Take(device.CreatePipeline(draw));
        auto cmd = Take(device.Record());
        for (auto texture : {color, light, small}) Take(cmd.Barrier(texture, Access::Undefined, Access::ColorAttachment));
        Take(cmd.Barrier(depth, Access::Undefined, Access::DepthWrite));
        const std::array views{ColorAttachment{color}, ColorAttachment{light}};
        CHECK(!cmd.BeginAttachments(std::array{views[0], views[0]}));
        CHECK(!cmd.BeginAttachments(std::array{views[0], ColorAttachment{small}}));
        Take(cmd.BeginAttachments(views, {depth}));
        CHECK(!cmd.Bind(single, {}));
        CHECK(!cmd.Bind(read, {}));
        Take(cmd.Bind(write, {}));
        Take(cmd.EndRendering());
        Take(cmd.Barrier(depth, Access::DepthWrite, Access::DepthRead));
        CHECK(!cmd.BeginAttachments(views, {.target = depth, .readOnly = true}));
        CHECK(!cmd.BeginAttachments(views, {.target = depth, .preserve = true, .discard = true, .readOnly = true}));
        Take(cmd.BeginAttachments(views, {.target = depth, .preserve = true, .readOnly = true}));
        CHECK(!cmd.Bind(write, {}));
        Take(cmd.Bind(read, {}));
        Take(cmd.EndRendering());
        Take(device.Wait(Take(device.Submit(Take(cmd.Close())))));
        for (auto handle : {color, light, small, depth}) Take(device.Destroy(handle));
        for (auto handle : {read, write, single}) Take(device.Destroy(handle));
    }

    void StorageBindings()
    {
        auto provider = std::make_unique<Provider>();
        auto& info = provider->info;
        Device device(std::move(provider));
        TextureDesc image{8, 8, Format::R32Float, "Storage", true};
        CHECK(!device.CreateTexture(image));
        info.maxStorageTextures = 1;
        CHECK(!device.CreateTexture({8, 8, Format::RGBA8Srgb, "Color", true}));
        const auto target = Take(device.CreateTexture(image));
        const auto sample = Take(device.CreateTexture({8, 8, Format::R32Float}));
        const auto other = Take(device.CreateTexture({8, 8, Format::RGBA32Float, "Light", true}));
        const std::array<std::byte, 4> code{};
        std::array layout{BindingLayout{0, BindingType::StorageTexture}};
        CHECK(!device.CreatePipeline({.compute = code, .bindings = layout}));
        layout[0].storageFormat = Format::R32Float;
        CHECK(!device.CreatePipeline({.vertex = code, .fragment = code, .bindings = layout}));
        const auto pipeline = Take(device.CreatePipeline({.compute = code, .bindings = layout}));
        auto cmd = Take(device.Record());
        CHECK(!cmd.Barrier(sample, Access::Undefined, Access::ComputeWrite));
        Take(cmd.Barrier(target, Access::Undefined, Access::ComputeWrite));
        Take(cmd.Barrier(other, Access::Undefined, Access::ComputeWrite));
        CHECK(!cmd.Bind(pipeline, std::array{Binding{other}}));
        Take(cmd.Bind(pipeline, std::array{Binding{target}}));
        Take(cmd.Dispatch(1));
        Take(cmd.Barrier(target, Access::ComputeWrite, Access::ComputeRead));
        CHECK(!cmd.Bind(pipeline, std::array{Binding{target}}));
        Take(device.Destroy(pipeline));
        for (auto handle : {target, sample, other}) Take(device.Destroy(handle));
    }

    void FilteredMips()
    {
        auto backend = std::make_unique<Provider>();
        backend->info.maxTextureLayers = 2;
        auto& info = backend->info;
        Device device(std::move(backend));
        CHECK(device.CreateTexture({8, 8, Format::BC1}).error().code == ErrorCode::Unsupported);
        info.bcTextures = true;
        CHECK(!device.CreateTexture({8, 7, Format::BC3Srgb}));
        auto levels = Take(device.CreateTextureSet({8, 8, Format::BC1Srgb}, 4, 2));
        auto upload = Take(device.CreateBuffer({512, Memory::Upload}));
        const std::array<std::byte, 4> code{};
        const std::array layout{BindingLayout{0, BindingType::SampledTexture}, BindingLayout{1, BindingType::Sampler}};
        auto pipeline = Take(device.CreatePipeline({.compute = code, .bindings = layout}));
        CHECK(!device.CreatePipeline({.vertex = code, .fragment = code, .colorFormat = Format::BC5}));
        auto cmd = Take(device.Record());
        CHECK(!cmd.Barrier(levels[0], Access::Undefined, Access::ColorAttachment));
        Take(cmd.Barrier(levels[0], Access::Undefined, Access::CopyDest));
        CHECK(!cmd.CopyTexture(levels[0], upload, 256, true, Rect{1, 0, 4, 4}));
        CHECK(!cmd.CopyTexture(levels[0], upload, 256, true, Rect{0, 0, 6, 4}));
        Take(cmd.CopyTexture(levels[0], upload, 256, true));
        for (int i = 1; i < 8; ++i) Take(cmd.Barrier(levels[i], Access::Undefined, Access::ComputeRead));
        auto bind = [&](std::span<const Texture> chain, Sampling sampling = {}) {
            return cmd.Bind(pipeline, std::array{Binding{.mipChain = chain},
                                                Binding{.filter = Filter::Linear, .sampling = sampling}});
        };
        auto all = std::span(levels);
        CHECK(!bind(all.first(4))); // Level zero is being updated.
        CHECK(!bind(all.subspan(1, 2)));
        CHECK(!bind(std::array{levels[1], levels[2], levels[7]}));
        CHECK(!bind(all.last(4), {.maxAnisotropy = 2}));
        CHECK(!bind(all.last(4), {.minLod = 3, .maxLod = 1}));
        Take(bind(all.subspan(1, 3)));
        Take(cmd.Dispatch(1));
        Take(device.Wait(Take(device.Submit(Take(cmd.Close())))));
        Take(device.Destroy(pipeline));
        Take(device.Destroy(upload));
        for (auto texture : levels) Take(device.Destroy(texture));
    }

    void ResidentTextures()
    {
        auto backend = std::make_unique<Provider>();
        auto& delayed = *backend;
        delayed.info.maxSampledTextures = 4;
        delayed.info.maxTextureLayers = 1;
        Device device(std::move(backend));
        TextureTable table(device, {2, 28, 1024});
        TextureTable other(device, {1, 4, 256});
        const auto a = Take(table.Reserve()), b = Take(table.Reserve());
        CHECK(!table.Reserve());
        CHECK(!other.Release(a));
        const TextureDesc desc{2, 2, Format::RGBA8};
        const std::array<std::byte, 16> texels{};
        const auto bytes = std::span<const std::byte>(texels);
        const std::array levels{bytes, bytes.first(4)};
        const auto tail = std::span(levels).last(1);
        CHECK(!table.Snapshot(std::array{a}, 1));
        CHECK(!table.Publish(a, desc, 2, tail));
        CHECK(!table.Publish(a, desc, 0, tail));
        CHECK(!table.Publish(a, desc, 1, levels));
        const auto initial = Take(table.Publish(a, desc, 1, tail));
        CHECK(table.Usage().publishedBytes == 4 && table.Usage().stagingBytes == 256);
        auto first = Take(table.Snapshot(std::array{a, b, a}, 4, a));
        CHECK(first.Views().size() == 1 && first.Entries()[1].descriptor == 0);
        CHECK(first.Entries()[0].firstMip == 1 && first.Entries()[2].revision == 1);
        CHECK(first.Textures().mipChains.size() == 4 && first.Ready(0) == initial);
        CHECK(!table.Snapshot(std::array{a}, 5));
        const auto second = Take(table.Publish(a, desc, 0, levels));
        CHECK(first.Views()[0].size() == 1);
        CHECK(table.Usage().imageBytes == 24 && table.Usage().stagingBytes == 1024);
        CHECK(!table.Publish(b, desc, 1, tail)); // Staging is still pinned.
        Take(device.Wait(initial));
        Take(table.Publish(b, desc, 1, tail));
        CHECK(!table.Snapshot(std::array{a, b}, 1));
        auto current = Take(table.Snapshot(std::array{a}, 1));
        CHECK(current.Entries()[0].revision == 2 && current.Textures().mipChain.size() == 2);
        CHECK(!table.Publish(b, desc, 1, tail)); // Replaced image held by the first snapshot.
        first = {};
        Take(device.Wait(second));
        CHECK(table.Usage().imageBytes == 24);
        delayed.fail = true;
        CHECK(!table.Publish(b, desc, 1, tail));
        delayed.fail = false;
        CHECK(table.Usage().imageBytes == 24 && table.Usage().uploads == 3);
        CHECK(Take(table.Snapshot(std::array{b}, 1)).Entries()[0].revision == 1);
        CHECK(table.Trim(4) == 1); // The sampled B survives.
        CHECK(!table.Snapshot(std::array{a}, 1));
        CHECK(table.Usage().publishedBytes == 4 && table.Usage().imageBytes == 24);
        const auto fallback = Take(table.Snapshot(std::array{a, b}, 1, b));
        CHECK(fallback.Views().size() == 1 && fallback.Entries().size() == 2);
        Take(table.Release(a));
        const auto recycled = Take(table.Reserve());
        CHECK(recycled.slot == a.slot && recycled.generation != a.generation);
        CHECK(!table.Snapshot(std::array{a}, 1, b));
        CHECK(!table.Release(a) && !table.Publish(a, desc, 1, tail));
        CHECK(table.Usage().evictions == 1 && table.Usage().budgetMisses == 2);

        const std::array<std::byte, 4> code{};
        const std::array layout{BindingLayout{0, BindingType::SampledTexture, 0, 2}};
        const auto draw = Take(device.CreatePipeline({.vertex = code, .fragment = code, .bindings = layout}));
        const auto output = Take(device.CreateTexture(desc));
        auto cmd = Take(device.Record());
        Take(cmd.Barrier(output, Access::Undefined, Access::ColorAttachment));
        Take(cmd.BeginRendering(output));
        const auto single = fallback.Views()[0], full = current.Views()[0];
        const auto bind = [&](auto one, auto two) {
            const std::array<std::span<const Texture>, 2> views{one, two};
            return cmd.Bind(draw, std::array{Binding{.mipChains = views}});
        };
        CHECK(!bind(full, single.first(0)));
        CHECK(!bind(single, full.first(1)));
        CHECK(!bind(single, std::array{full[0], single[0]}));
        Take(bind(single, full));
        Take(cmd.EndRendering());
        auto commands = Take(cmd.Close());
        current = {};
        CHECK(table.Usage().imageBytes == 24); // Recording pins survive snapshot release.
        const auto drawn = Take(device.Submit(std::move(commands)));
        CHECK(table.Usage().imageBytes == 24);
        Take(device.Wait(drawn));
        CHECK(table.Usage().imageBytes == 4 && !table.Usage().stagingBytes);
        Take(device.Destroy(draw));
        Take(device.Destroy(output));
    }

    void BufferRegions()
    {
        auto backend = std::make_unique<Provider>();
        auto& provider = *backend;
        Device device(std::move(backend));
        const auto src = Take(device.CreateBuffer({1024, Memory::Upload}));
        const auto dst = Take(device.CreateBuffer({1024, Memory::Readback}));
        const auto work = Take(device.CreateBuffer({1024}));
        const auto image = Take(device.CreateTexture({16, 2}));
        const std::array declarations{ResourceAccess{src, Access::CopySource}, ResourceAccess{dst, Access::CopyDest}};
        for (auto range : {BufferRange{0, 0}, BufferRange{1023, 2}, BufferRange{UINT64_MAX, 1}})
        {
            auto cmd = Take(device.Record());
            Take(cmd.Barrier(src, Access::CopySource, Access::CopySource));
            CHECK(!cmd.RestrictTo(declarations, std::array{BufferRegion{src, range, 1024}}));
        }
        {
            auto cmd = Take(device.Record());
            Take(cmd.Barrier(src, Access::CopySource, Access::CopySource));
            CHECK(!cmd.RestrictTo(declarations, std::array{BufferRegion{src, {4, 4}, 512}}));
        }
        {
            auto cmd = Take(device.Record());
            Take(cmd.Barrier(src, Access::CopySource, Access::CopySource));
            Take(cmd.Barrier(dst, Access::CopyDest, Access::CopyDest));
            Take(cmd.RestrictTo(declarations, std::array{BufferRegion{src, {128, 128}, 1024},
                                                        BufferRegion{dst, {512, 64}, 1024}}));
            CHECK(!cmd.CopyBuffer(src, 127, dst, 512, 16));
            CHECK(!cmd.CopyBuffer(src, 192, dst, 513, 64));
            Take(cmd.CopyBuffer(src, 192, dst, 512, 64));
        }
        {
            auto cmd = Take(device.Record());
            Take(cmd.Barrier(src, Access::CopySource, Access::CopySource));
            Take(cmd.Barrier(image, Access::Undefined, Access::CopyDest));
            Take(cmd.RestrictTo(std::array{declarations[0], ResourceAccess{image, Access::CopyDest}},
                                std::array{BufferRegion{src, {512, 256}, 1024}}));
            CHECK(!cmd.CopyTexture(image, src, 256, true, {}, 512));
            Take(cmd.CopyTexture(image, src, 256, true, Rect{0, 0, 16, 1}, 512));
        }
        const auto copy = [&](Queue queue, Access before, Access next, BufferRange range) {
            auto cmd = Take(device.Record(queue));
            Take(cmd.Barrier(work, before, next));
            Take(cmd.RestrictTo(std::array{ResourceAccess{work, next}}, std::array{BufferRegion{work, range, 1024}}));
            return Take(cmd.Close());
        };
        auto left = Take(device.Submit(copy(Queue::Transfer, Access::Undefined, Access::CopyDest, {0, 512})));
        auto right = copy(Queue::Compute, Access::CopyDest, Access::CopyDest, {512, 512});
        CHECK(!device.Submit(std::move(right))); // One writer per physical buffer.
        auto other = Take(device.Submit(std::move(right), std::array{WaitPoint{left, Access::CopyDest}}));
        auto read = copy(Queue::Graphics, Access::CopyDest, Access::CopySource, {0, 512});
        CHECK(!device.Submit(std::move(read)));
        auto done = Take(device.Submit(std::move(read), std::array{WaitPoint{left, Access::CopySource}}));
        CHECK(provider.waits.size() == 1 && provider.waits[0].queue == left.queue);
        auto join = Take(device.Record(Queue::Transfer));
        Take(join.Barrier(work, Access::CopySource, Access::IndexRead));
        auto list = Take(join.Close());
        CHECK(!device.Submit(std::move(list), std::array{WaitPoint{done, Access::IndexRead}}));
        provider.fail = true;
        std::array waits{WaitPoint{done, Access::IndexRead}, WaitPoint{other, Access::IndexRead}};
        CHECK(!device.Submit(std::move(list), waits));
        provider.fail = false;
        CHECK(!device.Submit(std::move(list), std::array{WaitPoint{other, Access::IndexRead}}));
        Take(device.Submit(std::move(list), waits));
    }

    void MipCopies()
    {
        auto backend = std::make_unique<Provider>();
        backend->info.maxTextureLayers = 2;
        auto& provider = *backend;
        Device device(std::move(backend));
        CHECK(!device.CreateTextureSet({9, 7}, 0, 1));
        CHECK(!device.CreateTextureSet({9, 7}, 5, 1));
        CHECK(!device.CreateTextureSet({9, 7}, 1, 0));
        CHECK(!device.CreateTextureSet({9, 7}, 1, 3));
        auto views = Take(device.CreateTextureSet({9, 7}, 4, 2));
        CHECK(views.size() == 8);
        auto upload = Take(device.CreateBuffer({1024, Memory::Upload}));
        auto transfer = Take(device.Record(Queue::Transfer));
        Take(transfer.Barrier(views[5], Access::Undefined, Access::CopyDest));
        CHECK(!transfer.CopyTexture(views[5], upload, 256, true, Rect{3, 2, 2, 1}));
        CHECK(!transfer.CopyTexture(views[5], upload, 256, true, Rect{0, 0, 0, 1}));
        CHECK(!transfer.CopyTexture(views[5], upload, 128, true));
        CHECK(!transfer.CopyTexture(views[5], upload, 256, true, {}, 256));
        CHECK(!transfer.CopyTexture(views[5], upload, 256, true, {}, 512));
        Take(transfer.CopyTexture(views[5], upload, 256, true, Rect{3, 1, 1, 2}, 512));
        auto copy = Take(device.Submit(Take(transfer.Close())));
        auto render = Take(device.Record());
        Take(render.Barrier(views[4], Access::Undefined, Access::ColorAttachment));
        auto draw = Take(device.Submit(Take(render.Close())));
        CHECK(provider.waits.empty());
        auto same = Take(device.Record());
        Take(same.Barrier(views[5], Access::CopyDest, Access::FragmentRead));
        CHECK(!device.Submit(Take(same.Close())));
        for (auto view : views) Take(device.Destroy(view));
        Take(device.Destroy(upload));
        CHECK(provider.live == 3);
        Take(device.Wait(draw));
        CHECK(provider.live == 2);
        Take(device.Wait(copy));
        CHECK(provider.live == 0);
    }

    void ComputeSampling()
    {
        auto backend = std::make_unique<Provider>();
        backend->info.maxSampledTextures = 3;
        Device device(std::move(backend));
        const std::array code{std::byte{1}};
        const std::array layout{BindingLayout{0, BindingType::SampledTexture, 0, 2},
                                BindingLayout{2, BindingType::SampledTexture}, BindingLayout{3, BindingType::Sampler}};
        auto pipeline = Take(device.CreatePipeline({.compute = code, .bindings = layout}));
        const auto depth = Take(device.CreateTexture({8, 8, Format::D32Float}));
        const auto image = Take(device.CreateTexture({8, 8}));
        const std::array table{image, image};
        const std::array bindings{Binding{{}, Filter::Nearest, table}, Binding{depth}, Binding{}};
        auto cmd = Take(device.Record(Queue::Compute));
        CHECK(!cmd.Barrier(depth, Access::Undefined, Access::ComputeWrite));
        Take(cmd.Barrier(depth, Access::Undefined, Access::DepthWrite));
        Take(cmd.Barrier(image, Access::Undefined, Access::FragmentRead));
        CHECK(!cmd.Bind(pipeline, bindings));
        Take(cmd.Barrier(image, Access::FragmentRead, Access::ComputeRead));
        CHECK(!cmd.Bind(pipeline, bindings));
        Take(cmd.Barrier(depth, Access::DepthWrite, Access::ComputeRead));
        Take(cmd.Bind(pipeline, bindings));
        Take(cmd.Dispatch(1));
        Take(device.Wait(Take(device.Submit(Take(cmd.Close())))));
    }

    void IndirectCompute()
    {
        Device device(std::make_unique<Provider>());
        const std::array code{std::byte{1}};
        const auto pipeline = Take(device.CreatePipeline({.compute = code}));
        const auto args = Take(device.CreateBuffer({2 * sizeof(DispatchArguments)}));
        const auto upload = Take(device.CreateBuffer({24, Memory::Upload}));
        const auto shortBuffer = Take(device.CreateBuffer({8}));
        auto invalid = Take(device.Record());
        Take(invalid.Bind(pipeline, {}));
        CHECK(!invalid.DispatchIndirect(upload));
        CHECK(!invalid.DispatchIndirect(shortBuffer));
        Take(device.Destroy(shortBuffer));
        auto cmd = Take(device.Record(Queue::Compute));
        CHECK(!cmd.DispatchIndirect(args));
        Take(cmd.Barrier(args, Access::Undefined, Access::ComputeWrite));
        Take(cmd.Bind(pipeline, {}));
        CHECK(!cmd.DispatchIndirect(args));
        Take(cmd.Barrier(args, Access::ComputeWrite, Access::IndirectRead));
        CHECK(!cmd.DispatchIndirect(args)); // A transition invalidates the prior pipeline binding.
        Take(cmd.Bind(pipeline, {}));
        CHECK(!cmd.DispatchIndirect(shortBuffer));
        CHECK(!cmd.DispatchIndirect(args, 2));
        CHECK(!cmd.DispatchIndirect(args, 16));
        CHECK(!cmd.DispatchIndirect(args, UINT64_MAX - 3));
        Take(cmd.DispatchIndirect(args, sizeof(DispatchArguments)));
        auto list = Take(cmd.Close());
        CHECK(!cmd.DispatchIndirect(args));
        Take(device.Wait(Take(device.Submit(std::move(list)))));

        auto pass = Take(device.Record());
        Take(pass.RestrictTo({}));
        Take(pass.Bind(pipeline, {}));
        CHECK(!pass.DispatchIndirect(args));
        Take(device.Destroy(upload));
        Take(device.Destroy(args));
        Take(device.Destroy(pipeline));
    }

    void MeshDispatch()
    {
        const std::array code{std::byte{1}};
        PipelineDesc desc{.fragment = code, .mesh = code};
        auto backend = std::make_unique<Provider>();
        auto& info = backend->info;
        Device device(std::move(backend));
        auto unsupported = device.CreatePipeline(desc);
        CHECK(!unsupported && unsupported.error().code == ErrorCode::Unsupported);
        info.meshShaders = true;
        info.meshLimits = {{65535, 65535, 65535}, 1024, {128, 128, 128}, 128};
        auto mesh = Take(device.CreatePipeline(desc));
        desc.task = code;
        CHECK(!device.CreatePipeline(desc));
        info.taskShaders = true;
        info.taskLimits = {{8, 8, 8}, 32, {128, 128, 128}, 128};
        auto task = Take(device.CreatePipeline(desc));
        desc.vertex = code;
        CHECK(!device.CreatePipeline(desc));
        desc.mesh = {};
        CHECK(!device.CreatePipeline(desc));
        desc.task = {};
        auto indexed = Take(device.CreatePipeline(desc));
        auto output = Take(device.CreateTexture({64, 64}));
        auto args = Take(device.CreateBuffer({12}));
        auto count = Take(device.CreateBuffer({4}));
        auto indices = Take(device.CreateBuffer({12}));
        auto cmd = Take(device.Record());
        CHECK(!cmd.DispatchMesh(1));
        Take(cmd.Barrier(output, Access::Undefined, Access::ColorAttachment));
        Take(cmd.Barrier(args, Access::Undefined, Access::IndirectRead));
        Take(cmd.Barrier(count, Access::Undefined, Access::IndirectRead));
        Take(cmd.Barrier(indices, Access::Undefined, Access::IndexRead));
        Take(cmd.BeginRendering(output));
        Take(cmd.Bind(indexed, {}));
        Take(cmd.SetIndexBuffer(indices));
        CHECK(!cmd.DispatchMesh(1) && !cmd.DispatchMeshIndirectCount(args, count, 1));
        Take(cmd.Bind(mesh, {}));
        CHECK(!cmd.DrawIndexed({3, 1}) && !cmd.DrawIndexedIndirectCount(args, count, 1));
        CHECK(!cmd.DispatchMesh(0) && !cmd.DispatchMesh(32, 32, 2));
        Take(cmd.DispatchMesh(32, 32));
        CHECK(!cmd.DispatchMeshIndirectCount(count, args, 1));
        CHECK(!cmd.DispatchMeshIndirectCount(args, count, 2));
        Take(cmd.DispatchMeshIndirectCount(args, count, 1));
        Take(cmd.Bind(task, {}));
        CHECK(!cmd.DispatchMesh(9) && !cmd.DispatchMesh(4, 4, 3));
        Take(cmd.DispatchMesh(8, 2, 2));
        Take(cmd.EndRendering());
        Take(device.Wait(Take(device.Submit(Take(cmd.Close())))));
    }

    void PresentIntervals()
    {
        FrameIntervals frames;
        CHECK(!frames.Count() && !frames.Milliseconds() && !frames.Fps());
        frames.Record(2);
        frames.Record(18);
        CHECK(frames.Milliseconds() == 10 && frames.Fps() == 100);
        frames.Record(0);
        frames.Record(-1);
        frames.Record(NAN);
        CHECK(frames.Count() == 2 && frames.At(0) == 2 && frames.At(1) == 18);
        frames.Record(982);
        CHECK(frames.Count() == 2 && frames.At(0) == 18 && frames.Fps() == 2);
        frames.Record(1250);
        CHECK(frames.Count() == 1 && frames.At(0) == 1250);
        frames.Reset();
        for (int i = 0; i < 2048; ++i) frames.Record(.25);
        CHECK(frames.Count() == 1024 && frames.Milliseconds() == .25 && frames.Fps() == 4000);
        frames.Reset();
        CHECK(!frames.Count() && !frames.At(0));
    }

    void Timing()
    {
        Device unsupported(std::make_unique<Provider>());
        auto denied = unsupported.SetGpuTiming(true);
        CHECK(!denied && denied.error().code == ErrorCode::Unsupported);
        Take(unsupported.SetGpuTiming(false));

        auto backend = std::make_unique<Provider>();
        backend->info.gpuTimestamps = true;
        auto& provider = *backend;
        Device device(std::move(backend));
        auto untimed = Take(device.Record());
        Take(device.SetGpuTiming(true));
        Take(device.Wait(Take(device.Submit(Take(untimed.Close())))));
        CHECK(Take(device.DrainGpuTimings()).empty());

        std::string name = "Cull";
        auto command = Take(device.Record(Queue::Compute, name));
        name.clear();
        Take(device.SetGpuTiming(false));
        auto list = Take(command.Close());
        provider.fail = true;
        CHECK(!device.Submit(std::move(list)));
        provider.fail = false;
        auto point = Take(device.Submit(std::move(list)));
        Take(device.Wait(Take(device.Submit(Take(Take(device.Record()).Close())))));
        CHECK(Take(device.DrainGpuTimings()).empty());
        CHECK(provider.completed[point.queue] == 0);
        provider.completed[point.queue] = point.value;
        auto samples = Take(device.DrainGpuTimings());
        CHECK(samples.size() == 1 && samples[0].point == point && samples[0].label == "Cull");
        CHECK(samples[0].nanoseconds == 12); // 24 ticks across a 32-bit wrap with undefined high bits.
        CHECK(samples[0].beginTick == 0xfffffff0 && samples[0].endTick == 8);
        CHECK(samples[0].periodNs == 0.5 && samples[0].validBits == 32);
        CHECK(Take(device.DrainGpuTimings()).empty());

        Take(device.SetGpuTiming(true));
        auto submit = [&] { return Take(device.Submit(Take(Take(device.Record()).Close()))); };
        provider.timing = NativeTimestamps{0xffffffffffffffff, 0, 1, 64};
        for (int i = 0; i < 2049; ++i) Take(device.Wait(submit()));
        samples = Take(device.DrainGpuTimings());
        CHECK(samples.size() == 2048 && samples.back().nanoseconds == 1);
        CHECK(samples.back().beginTick == UINT64_MAX && samples.back().endTick == 0);
        CHECK(samples.back().periodNs == 1 && samples.back().validBits == 64);
        CHECK(samples.front().point.value + 2047 == samples.back().point.value);

        provider.timing = NativeTimestamps{0, 0, 1, 65};
        Take(device.Wait(submit()));
        const auto invalid = device.DrainGpuTimings();
        CHECK(!invalid && invalid.error().code == ErrorCode::BackendFailure);
        CHECK(Take(device.DrainGpuTimings()).empty());

        provider.timing = std::unexpected(Error{ErrorCode::DeviceLost, "lost reading timestamp", -42});
        auto lost = device.Wait(submit());
        CHECK(!lost && lost.error().nativeCode == -42);
        CHECK(!device.DrainGpuTimings() && !device.SetGpuTiming(true));
    }

    void TextureLimits()
    {
        auto backend = std::make_unique<Provider>();
        backend->info.maxTextureWidth = 128;
        backend->info.maxTextureHeight = 64;
        Device device(std::move(backend));
        CHECK(!device.Info().nativeMeshShader.has_value());
        const auto width = device.CreateTexture({129, 1});
        const auto height = device.CreateTexture({1, 65});
        CHECK(!width && width.error().code == ErrorCode::Unsupported &&
              width.error().message.contains("maxTextureWidth 128"));
        CHECK(!height && height.error().code == ErrorCode::Unsupported &&
              height.error().message.contains("maxTextureHeight 64"));
        Take(device.Destroy(Take(device.CreateTexture({128, 64}))));
    }

    void Lifetime()
    {
        auto backend = std::make_unique<Provider>();
        auto& provider = *backend;
        Device device(std::move(backend));
        Device other(std::make_unique<Provider>());
        auto b = Take(device.CreateBuffer({64}));
        CHECK(!other.Destroy(b));
        CHECK(!device.CreateBuffer({0}));
        CHECK(!device.Record(static_cast<Queue>(-1)));
        CHECK(!device.CreateTexture({1, 1, static_cast<Format>(-1)}));
        {
            auto discarded = Take(device.Record());
            Take(discarded.Barrier(b, Access::Undefined, Access::ComputeWrite));
            Take(device.Destroy(b));
            CHECK(provider.live == 1);
            CHECK(!discarded.Barrier(b, Access::ComputeWrite, Access::VertexRead));
        }
        CHECK(provider.live == 0);
        auto replacement = Take(device.CreateBuffer({64}));
        CHECK(replacement.slot == b.slot && replacement.generation != b.generation);
        CHECK(!device.Destroy(b));
        auto compute = Take(device.Record(Queue::Compute));
        Take(compute.Barrier(replacement, Access::Undefined, Access::ComputeWrite));
        auto recorded = Take(compute.Close());
        CHECK(!compute.Close());
        provider.fail = true;
        CHECK(!device.Submit(std::move(recorded)));
        provider.fail = false;
        auto done = Take(device.Submit(std::move(recorded)));
        CHECK(done.value == 1 && done.queue == 1);
        CHECK(!device.Submit(std::move(recorded)));
        CHECK(!other.Wait(done));
        CHECK(!Take(device.Poll(done)));
        auto graphics = Take(device.Record());
        Take(graphics.Barrier(replacement, Access::ComputeWrite, Access::VertexRead));
        auto draw = Take(graphics.Close());
        Take(device.Destroy(replacement));
        CHECK(!device.Submit(std::move(draw)));
        const std::array deps{WaitPoint{done, Access::VertexRead}, WaitPoint{done, Access::IndirectRead}};
        auto finish = Take(device.Submit(std::move(draw), deps));
        CHECK(provider.waits.size() == 1 && provider.waits[0].consumer == Access::Undefined);
        Take(device.Wait(done));
        CHECK(provider.live == 1);
        Take(device.Wait(finish));
        CHECK(provider.live == 0);
    }

    void DeviceRemoval()
    {
        auto backend = std::make_unique<Provider>();
        auto& provider = *backend;
        Device device(std::move(backend));
        auto resource = Take(device.CreateBuffer({64}));
        auto first = Take(device.Record());
        Take(first.Barrier(resource, Access::Undefined, Access::CopyDest));
        auto done = Take(device.Submit(Take(first.Close())));
        auto list = Take(Take(device.Record()).Close());
        provider.removed = true;
        auto failure = device.Submit(std::move(list));
        CHECK(!failure && failure.error().code == ErrorCode::DeviceLost);
        provider.removed = false;
        CHECK(!device.Submit(std::move(list)) && provider.submissions == 2);
        CHECK(!device.Poll(done));
        CHECK(!device.Wait(done));
        CHECK(!device.Collect());
        CHECK(!device.CreateBuffer({64}));
        auto record = device.Record();
        CHECK(!record && record.error().message == "injected removal" && record.error().nativeCode == -42);
        Take(device.Destroy(resource));
    }

    void DepthOnly()
    {
        Device device(std::make_unique<Provider>());
        auto map = Take(device.CreateTexture({64, 64, Format::D32Float}));
        CHECK(!device.CreateTexture({64, 64, Format::NoColor}));
        const std::array code{std::byte{1}};
        PipelineDesc desc{.vertex = code, .colorFormat = Format::NoColor};
        CHECK(!device.CreatePipeline(desc));
        desc.depth = DepthMode::LessEqual;
        auto pipeline = Take(device.CreatePipeline(desc));
        desc.fragment = code;
        CHECK(!device.CreatePipeline(desc));
        desc.colorFormat = Format::RGBA8;
        auto opaque = Take(device.CreatePipeline(desc));
        auto cmd = Take(device.Record());
        CHECK(!cmd.BeginRendering({}));
        Take(cmd.Barrier(map, Access::Undefined, Access::DepthWrite));
        Take(cmd.BeginRendering({}, {}, map));
        CHECK(!cmd.Bind(opaque, {}));
        Take(cmd.Bind(pipeline, {}));
        Take(cmd.Scissor({0, 0, 64, 64}));
        Take(cmd.EndRendering());
        Take(cmd.Barrier(map, Access::DepthWrite, Access::FragmentRead));
        Take(device.Wait(Take(device.Submit(Take(cmd.Close())))));
        Take(device.Destroy(pipeline));
        Take(device.Destroy(opaque));
        Take(device.Destroy(map));
    }

    void HostAndScopes()
    {
        Device device(std::make_unique<Provider>());
        std::array<std::byte, 12> bytes{};
        auto upload = Take(device.CreateBuffer({12, Memory::Upload}));
        CHECK(!device.Write(upload, UINT64_MAX, bytes));
        Take(device.Write(upload, 0, bytes));
        auto readback = Take(device.CreateBuffer({12, Memory::Readback}));
        {
            auto pass = Take(device.Record());
            const std::array uses{ResourceAccess{upload, Access::CopySource}};
            Take(pass.RestrictTo(uses));
            CHECK(!pass.CopyBuffer(upload, 0, readback, 0, 12));
            CHECK(!pass.Barrier(upload, Access::CopySource, Access::CopySource));
            CHECK(!pass.RestrictTo(uses));
        }
        auto cmd = Take(device.Record());
        CHECK(!cmd.Dispatch(1));
        CHECK(!cmd.EndRendering());
        CHECK(!cmd.CopyBuffer(upload, 0, readback, 8, 12));
        Take(cmd.CopyBuffer(upload, 0, readback, 0, 12));
        CHECK(!device.Write(upload, 0, bytes));
        Take(cmd.Barrier(readback, Access::CopyDest, Access::HostRead));
        auto point = Take(device.Submit(Take(cmd.Close())));
        CHECK(!device.Read(readback, 0, bytes));
        Take(device.Wait(point));
        Take(device.Read(readback, 0, bytes));
        Take(device.Write(upload, 0, bytes));

        auto chain = Take(device.CreateSwapchain({{WindowSystem::Xcb, nullptr, 1}, 8, 8}));
        CHECK(!chain->Present());
        auto image = Take(chain->Acquire());
        CHECK(!chain->Acquire());
        CHECK(!device.Destroy(image.texture));
        auto frame = Take(device.Record());
        CHECK(!frame.Barrier(image.texture, image.initial, Access::CopyDest));
        Take(frame.Barrier(image.texture, image.initial, Access::ColorAttachment));
        Take(frame.BeginRendering(image.texture));
        CHECK(!frame.Scissor({0, 0, 9, 8}));
        CHECK(!frame.Close());
        Take(frame.EndRendering());
        Take(frame.Barrier(image.texture, Access::ColorAttachment, Access::Present));
        auto stale = Take(device.Record());
        Take(stale.Barrier(image.texture, Access::Present, Access::ColorAttachment));
        CHECK(!chain->Present());
        Take(device.Submit(Take(frame.Close())));
        Take(chain->Present());
        CHECK(!chain->Present());
        CHECK(!device.Submit(Take(stale.Close())));
    }
}

int main()
{
    BufferRegions();
    Attachments();
    StorageBindings();
    FilteredMips();
    ResidentTextures();
    MipCopies();
    ComputeSampling();
    IndirectCompute();
    MeshDispatch();
    PresentIntervals();
    Timing();
    TextureLimits();
    Lifetime();
    DeviceRemoval();
    DepthOnly();
    HostAndScopes();
}
