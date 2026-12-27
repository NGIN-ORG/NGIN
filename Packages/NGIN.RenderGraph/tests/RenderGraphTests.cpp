#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <cstdlib>
#include <iostream>

using namespace NGIN::Graphics;
using namespace NGIN::RenderGraph;

#define CHECK(test) do { if (!(test)) { std::cerr << __LINE__ << ": " #test "\n"; std::abort(); } } while (false)

int main()
{
    const ResourceHandle a{1, 1, 1}, b{1, 2, 1}, c{1, 3, 1};
    const auto record = [](CommandRecorder&, const Resources&) -> Result<void> { return {}; };
    Graph graph;
    CHECK(graph.Import(a, Access::Undefined));
    CHECK(!graph.Import(a, Access::CopyDest));
    CHECK(!graph.Import({2, 1, 1}, Access::CopyDest));
    CHECK(graph.Import(b, Access::Undefined));
    CHECK(graph.Import(c, Access::CopySource, QueuePoint{1, 0, 8}));
    graph.Add({"Dead", Queue::Transfer, {{a, Access::CopyDest}}, record});
    graph.Add({"Copy", Queue::Transfer, {{a, Access::CopyDest}, {c, Access::CopySource}}, record});
    graph.Add({"Update", Queue::Compute, {{a, Access::ComputeWrite, true}}, record});
    graph.Add({"Accumulate", Queue::Compute, {{a, Access::ComputeWrite, true}}, record});
    graph.Add({"Draw", Queue::Graphics, {{a, Access::IndirectRead}, {b, Access::ColorAttachment}}, record});
    CHECK(graph.Compile()->Passes().empty());
    auto plan = graph.Compile(std::span(&b, 1));
    CHECK(plan && plan->Passes().size() == 4);
    const auto passes = plan->Passes();
    CHECK(passes.front().name == "Copy" && passes.front().externalWaits.at(0).point.value == 8);
    CHECK(passes[2].barriers.at(0).before == Access::ComputeWrite);
    CHECK(passes[2].barriers.at(0).after == Access::ComputeWrite);
    CHECK(passes[3].dependencies.at(0).pass == 2);
    CHECK(passes[3].barriers.at(0).after == Access::IndirectRead);
    const QueuePoint points[] = {{1, 2, 1}, {1, 1, 1}, {1, 1, 2}, {1, 0, 1}};
    const GpuTiming samples[] = {{"Draw", points[3], 12}, {"Copy", {2, 2, 1}, 99},
                                 {"Update", {1, 1, 3}, 50}, {"Accumulate", points[2], 0}};
    auto times = plan->PassTimings(points, samples);
    CHECK(times && times->size() == 4 && !(*times)[0] && !(*times)[1]);
    CHECK((*times)[2] == 0 && (*times)[3] == 12);
    CHECK(!plan->PassTimings({}, samples));
    const GpuTiming mismatch[] = {{"Draw", points[0], 24}};
    CHECK(!plan->PassTimings(points, mismatch));
    Graph cycle;
    cycle.Add({"A", Queue::Graphics, {}, record, true, {1}});
    cycle.Add({"B", Queue::Graphics, {}, record, false, {0}});
    CHECK(!cycle.Compile());
    Graph missing;
    missing.Add({"Read", Queue::Compute, {{a, Access::ComputeRead}}, record, true});
    CHECK(!missing.Compile());
    CHECK(missing.Import(a, Access::Undefined));
    CHECK(!missing.Compile());
    Graph ambiguous;
    CHECK(ambiguous.Import(a, Access::CopySource));
    ambiguous.Add({"Clash", Queue::Compute, {{a, Access::ComputeRead}, {a, Access::ComputeWrite}}, record, true});
    CHECK(!ambiguous.Compile());

    CHECK(passes[3].dependencies.at(0).consumer == Access::IndirectRead);
    Graph scratch;
    const TextureDesc desc{64, 64, Format::RGBA8};
    CHECK(!scratch.CreateTexture({}));
    auto x = *scratch.CreateTexture(desc);
    auto y = *scratch.CreateTexture(desc);
    auto z = *scratch.CreateTexture(desc);
    auto unused = *scratch.CreateTexture(desc);
    CHECK(scratch.Describe(x)->width == 64 && !scratch.Describe({}));
    scratch.Add({"Initialize", Queue::Graphics, {{x, Access::ColorAttachment}}, record});
    scratch.Add({"Read", Queue::Graphics, {{x, Access::FragmentRead}}, record, true});
    scratch.Add({"Concurrent", Queue::Transfer, {{y, Access::CopyDest}}, record, true});
    scratch.Add({"After read", Queue::Graphics, {{z, Access::ColorAttachment}}, record, true});
    scratch.Add({"Dead", Queue::Graphics, {{unused, Access::ColorAttachment}}, record});
    auto packed = scratch.Compile();
    CHECK(packed && packed->PhysicalTextureCount() == 2);
    const auto lifetimes = packed->TextureLifetimes();
    CHECK(lifetimes.size() == 3 && lifetimes[0].texture == x && lifetimes[2].texture == z);
    CHECK(lifetimes[0].firstPass == 0 && lifetimes[0].lastPass == 1 && lifetimes[2].firstPass == 3);
    CHECK(lifetimes[1].slot != lifetimes[0].slot && lifetimes[0].slot == lifetimes[2].slot);
    CHECK(packed->Passes().back().barriers.at(0).before == Access::FragmentRead);
    CHECK(scratch.Compile({}, false)->PhysicalTextureCount() == 3);
    CHECK(!scratch.Compile(std::array<ResourceHandle, 1>{x}));
    scratch.Add({"Later read", Queue::Graphics, {{x, Access::FragmentRead}}, record, true});
    const auto extended = scratch.Compile();
    CHECK(extended->PhysicalTextureCount() == 3 && extended->TextureLifetimes()[0].lastPass == 4);

    Graph ordered;
    x = *ordered.CreateTexture(desc);
    y = *ordered.CreateTexture(desc);
    ordered.Add({"Source", Queue::Graphics, {{x, Access::ColorAttachment}}, record});
    ordered.Add({"Bridge", Queue::Compute, {}, record, false, {0}});
    ordered.Add({"Destination", Queue::Transfer, {{y, Access::CopyDest}}, record, true, {1}});
    auto cross = ordered.Compile();
    CHECK(cross && cross->PhysicalTextureCount() == 1);
    CHECK(cross->Passes()[2].dependencies.size() == 2);
    CHECK(cross->Passes()[2].barriers.at(0).before == Access::ColorAttachment);

    Graph buffers;
    CHECK(!buffers.CreateBuffer({}));
    CHECK(!buffers.CreateBuffer({32, Memory::Readback}));
    CHECK(!buffers.CreateBuffer({32, Memory::Upload}));
    const auto first = *buffers.CreateBuffer({192, Memory::Device, "first"});
    const auto second = *buffers.CreateBuffer({192, Memory::Device, "second"});
    const auto other = *buffers.CreateBuffer({192, Memory::Device, "concurrent"});
    const auto small = *buffers.CreateBuffer({96});
    const auto dead = *buffers.CreateBuffer({1024});
    CHECK(buffers.DescribeBuffer(first)->size == 192 && !buffers.DescribeBuffer({}));
    buffers.Add({"Seed", Queue::Transfer, {{first, Access::CopyDest}}, record});
    buffers.Add({"Consume", Queue::Graphics, {{first, Access::IndexRead}}, record, true});
    buffers.Add({"Other queue", Queue::Compute, {{other, Access::ComputeWrite}}, record, true});
    buffers.Add({"Reuse", Queue::Transfer, {{second, Access::CopyDest}}, record, true, {1}});
    buffers.Add({"Different extent", Queue::Transfer, {{small, Access::CopyDest}}, record, true});
    buffers.Add({"Unused", Queue::Compute, {{dead, Access::ComputeWrite}}, record});
    const auto bufferPlan = buffers.Compile();
    CHECK(bufferPlan && bufferPlan->PhysicalBufferCount() == 3 && !bufferPlan->PhysicalTextureCount());
    const auto spans = bufferPlan->BufferLifetimes();
    CHECK(spans.size() == 4 && spans[0].buffer == first && spans[2].buffer == second);
    CHECK(spans[0].firstPass == 0 && spans[0].lastPass == 1 && spans[2].firstPass == 3);
    CHECK(spans[0].slot == spans[2].slot && spans[1].slot != spans[0].slot);
    CHECK(bufferPlan->Passes()[3].barriers[0].before == Access::IndexRead);
    CHECK(buffers.Compile({}, false)->PhysicalBufferCount() == 4);
    CHECK(!buffers.Compile(std::array<ResourceHandle, 1>{first}));
    buffers.Add({"Invalid", Queue::Graphics, {{small, Access::ColorAttachment}}, record, true});
    CHECK(!buffers.Compile());
}
