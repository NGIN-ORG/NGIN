#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif

#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Graphics;
    using namespace NGIN::RenderGraph;

    template<class T>
    auto Take(Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    void RoundTrip(Device& device, bool reuse)
    {
        std::array<std::byte, 1024> expected{}, actual{};
        for (std::size_t i = 0; i < expected.size(); ++i)
            expected[i] = std::byte((i * 43 + (i >> 5)) & 255);
        const auto src = Take(device.CreateBuffer({expected.size(), Memory::Upload}));
        const auto dst = Take(device.CreateBuffer({expected.size(), Memory::Readback}));
        Take(device.Write(src, 0, expected));
        Graph graph;
        Take(graph.Import(src, Access::CopySource));
        Take(graph.Import(dst, Access::CopyDest));
        // The explicit cross-queue edge after the first download permits
        // recycling its allocation. The second download keeps the first half.
        constexpr auto bytes = expected.size() / 2;
        for (unsigned i = 0; i != 2; ++i)
        {
            const auto temp = Take(graph.CreateBuffer({bytes, Memory::Device, "Copy scratch"}));
            const auto queue = i ? Queue::Graphics : Queue::Transfer;
            graph.Add({"Upload", queue, {{src, Access::CopySource}, {temp, Access::CopyDest}},
                [=](CommandRecorder& cmd, const Resources& resources) {
                    return cmd.CopyBuffer(src, bytes * i, resources[temp], 0, bytes);
                }, false, i ? std::vector<std::size_t>{1} : std::vector<std::size_t>{}});
            graph.Add({"Download", queue, {{temp, Access::CopySource}, {dst, Access::CopyDest, i != 0}},
                [=](CommandRecorder& cmd, const Resources& resources) {
                    return cmd.CopyBuffer(resources[temp], 0, dst, bytes * i, bytes);
                }});
        }
        graph.Add({"Host", Queue::Graphics, {{dst, Access::HostRead}},
            [](CommandRecorder&, const Resources&) -> Result<void> { return {}; }, true});
        const auto plan = Take(graph.Compile({}, reuse));
        if (plan.PhysicalBufferCount() != (reuse ? 1u : 2u)) throw std::runtime_error("Wrong scratch count");
        const auto points = Take(plan.Execute(device));
        // Frame allocations are already out of scope. The native lists keep them alive.
        for (const auto& point : points) Take(device.Wait(point));
        Take(device.Read(dst, 0, actual));
        if (actual != expected) throw std::runtime_error("Transient buffer contents did not survive the copy");
        Take(device.Destroy(src));
        Take(device.Destroy(dst));
    }

    void HistoryReadback(Device& device)
    {
        std::array<std::byte, 1024> expected{}, actual{};
        expected[1] = std::byte{0x42};
        expected[1023] = std::byte{0x64};
        const auto src = Take(device.CreateBuffer({expected.size(), Memory::Upload}));
        const auto persistent = Take(device.CreateBuffer({expected.size()}));
        const auto dst = Take(device.CreateBuffer({expected.size(), Memory::Readback}));
        Take(device.Write(src, 0, expected));
        Graph first;
        Take(first.ImportBuffer(src, expected.size(), Access::CopySource));
        Take(first.ImportBuffer(persistent, expected.size(), Access::Undefined));
        for (unsigned i = 0; i < 2; ++i)
        {
            const BufferRange range{512u * i, 512};
            first.Add({"Publish", i ? Queue::Graphics : Queue::Transfer,
                {{src, Access::CopySource, false, range}, {persistent, Access::CopyDest, false, range}},
                [=](CommandRecorder& cmd, const Resources&) {
                    return cmd.CopyBuffer(src, range.offset, persistent, range.offset, range.size);
                }});
        }
        const auto frame = Take(first.Compile(std::array<ResourceHandle, 1>{persistent}));
        const auto produced = Take(frame.Execute(device));
        Graph next;
        Take(next.ImportHistory(Take(frame.CaptureHistory(persistent, produced))));
        Take(next.Import(dst, Access::CopyDest));
        next.Add({"Consume", Queue::Compute, {{persistent, Access::CopySource}, {dst, Access::CopyDest}},
            [=](CommandRecorder& cmd, const Resources&) {
                return cmd.CopyBuffer(persistent, 0, dst, 0, actual.size());
            }});
        next.Add({"Join", Queue::Compute, {{dst, Access::HostRead}},
            [](CommandRecorder&, const Resources&) -> Result<void> { return {}; }, true});
        // No CPU wait between frames, even if the device exposes separate timelines.
        const auto consumed = Take(Take(next.Compile()).Execute(device));
        Take(device.Wait(consumed.back()));
        Take(device.Read(dst, 0, actual));
        if (actual != expected) throw std::runtime_error("Previous frame spans did not survive reimport");
        Take(device.Destroy(persistent));
        Take(device.Destroy(src));
        Take(device.Destroy(dst));
    }

    void SplitCopies(Device& device)
    {
        std::array<std::byte, 1024> expected{}, actual{};
        for (std::size_t i = 0; i < expected.size(); ++i)
            expected[i] = std::byte((i * 13 + (i >> 7)) & 255);
        const auto src = Take(device.CreateBuffer({expected.size(), Memory::Upload}));
        const auto dst = Take(device.CreateBuffer({expected.size(), Memory::Readback}));
        Graph graph;
        Take(graph.ImportBuffer(src, expected.size(), Access::CopySource));
        Take(graph.ImportBuffer(dst, expected.size(), Access::CopyDest));
        Take(device.Write(src, 0, expected));
        const auto scratch = Take(graph.CreateBuffer({expected.size()}));
        for (unsigned i = 0; i < 2; ++i)
        {
            const BufferRange range{512u * i, 512};
            graph.Add({"Upload half", Queue::Transfer,
                {{src, Access::CopySource, false, range}, {scratch, Access::CopyDest, false, range}},
                [=](CommandRecorder& cmd, const Resources& resources) {
                    if (cmd.CopyBuffer(src, 512 - range.offset, resources[scratch], range.offset, range.size))
                        throw std::runtime_error("Copy read outside declared half");
                    return cmd.CopyBuffer(src, range.offset, resources[scratch], range.offset, range.size);
                }});
            graph.Add({"Read half", Queue::Graphics,
                {{scratch, Access::CopySource, false, range}, {dst, Access::CopyDest, false, range}},
                [=](CommandRecorder& cmd, const Resources& resources) {
                    return cmd.CopyBuffer(resources[scratch], range.offset, dst, range.offset, range.size);
                }});
        }
        graph.Add({"Join", Queue::Compute, {{dst, Access::HostRead}},
            [](CommandRecorder&, const Resources&) -> Result<void> { return {}; }, true});
        const auto plan = Take(graph.Compile());
        if (plan.Passes().size() != 5 || plan.Passes()[2].dependencies.size() != 1 ||
            plan.Passes()[2].dependencies.front().pass != 0)
            throw std::runtime_error("Reader of first half blocked the independent second upload");
        const auto points = Take(plan.Execute(device));
        for (const auto& point : points) Take(device.Wait(point));
        Take(device.Read(dst, 0, actual));
        if (actual != expected) throw std::runtime_error("Byte range readback mismatch");
        Take(device.Destroy(src));
        Take(device.Destroy(dst));
    }
}

int main(int argc, char** argv)
{
    try
    {
        DeviceDesc desc;
        if (argc < 2) throw std::runtime_error("Expected provider");
        for (int i = 2; i < argc; ++i)
        {
            const std::string_view flag(argv[i]);
            if (flag == "--validation") desc.validation = true;
            else if (flag == "--allow-software") desc.allowSoftware = true;
            else throw std::runtime_error("Unexpected option");
        }
        std::unique_ptr<Device> device;
        if (std::string_view(argv[1]) == "Vulkan") device = Take(Vulkan::CreateDevice(desc));
#ifdef _WIN32
        else if (std::string_view(argv[1]) == "D3D12") device = Take(D3D12::CreateDevice(desc));
#endif
        else throw std::runtime_error("Unknown provider");
        RoundTrip(*device, false);
        RoundTrip(*device, true);
        SplitCopies(*device);
        HistoryReadback(*device);
        std::cout << device->Info().adapter << " matched both scratch layouts, split copies and previous frame\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
