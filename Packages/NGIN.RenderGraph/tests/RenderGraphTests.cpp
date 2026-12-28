#include <NGIN/RenderGraph/RenderGraph.hpp>
#include <algorithm>
#include <cstdlib>
#include <iostream>

using namespace NGIN::Graphics;
using namespace NGIN::RenderGraph;

#define CHECK(test) do { if (!(test)) { std::cerr << __LINE__ << ": " #test "\n"; std::abort(); } } while (false)

static void CopyIntervals()
{
    const auto record = [](CommandRecorder&, const Resources&) -> Result<void> { return {}; };
    const Buffer buffer{{1, 25, 3}};
    const BufferRange left{0, 64}, right{64, 64}, both{48, 32};
    const auto depends = [](const Plan& plan, std::size_t next, std::size_t prev) {
        const auto& edges = plan.Passes()[next].dependencies;
        return std::ranges::find(edges, prev, &Dependency::pass) != edges.end();
    };
    Graph edits;
    CHECK(!edits.ImportBuffer(buffer, 0, Access::Undefined));
    CHECK(edits.ImportBuffer(buffer, 128, Access::Undefined));
    edits.Add({"Discarded", Queue::Transfer, {{buffer, Access::CopyDest, false, left}}, record});
    edits.Add({"Left", Queue::Transfer, {{buffer, Access::CopyDest, false, left}}, record});
    CHECK(!edits.Compile(std::array<ResourceHandle, 1>{buffer})); // Missing right half.
    edits.Add({"Inspect left", Queue::Graphics, {{buffer, Access::CopySource, false, left}}, record, true});
    edits.Add({"Right", Queue::Compute, {{buffer, Access::CopyDest, false, right}}, record});
    const auto exportPlan = edits.Compile(std::array<ResourceHandle, 1>{buffer});
    CHECK(exportPlan && exportPlan->Passes().size() == 3 && exportPlan->Passes()[0].name == "Left");
    CHECK(depends(*exportPlan, 1, 0) && depends(*exportPlan, 2, 0) && !depends(*exportPlan, 2, 1));
    edits.Add({"Patch", Queue::Transfer, {{buffer, Access::CopyDest, true, both}}, record});
    edits.Add({"Join", Queue::Graphics, {{buffer, Access::IndexRead}}, record, true});
    const auto merged = edits.Compile();
    CHECK(merged && merged->Passes().size() == 5);
    CHECK(depends(*merged, 3, 1) && depends(*merged, 3, 2));
    CHECK(depends(*merged, 4, 1) && depends(*merged, 4, 2) && depends(*merged, 4, 3));
    CHECK(merged->Passes()[3].regions.at(0).range.offset == 48);

    Graph holes;
    const auto scratch = *holes.CreateBuffer({128});
    holes.Add({"Initial", Queue::Graphics, {{scratch, Access::CopyDest, false, left}}, record});
    holes.Add({"Cross uninitialized data", Queue::Transfer, {{scratch, Access::CopySource, false, both}}, record, true});
    CHECK(!holes.Compile());
    for (auto range : {BufferRange{0, 0}, BufferRange{128, 1}, BufferRange{2, UINT64_MAX}})
    {
        Graph bounds;
        CHECK(bounds.ImportBuffer(buffer, 128, Access::CopySource));
        bounds.Add({"Invalid region", Queue::Transfer, {{buffer, Access::CopySource, false, range}}, record, true});
        CHECK(!bounds.Compile());
    }
    Graph invalid;
    CHECK(invalid.Import(buffer, Access::CopySource));
    invalid.Add({"Unsized copy", Queue::Transfer, {{buffer, Access::CopySource, false, left}}, record, true});
    CHECK(!invalid.Compile());

    Graph concurrent;
    CHECK(concurrent.ImportBuffer(buffer, 128, Access::CopySource, QueuePoint{1, 1, 4}));
    concurrent.Add({"Read left", Queue::Graphics, {{buffer, Access::CopySource, false, left}}, record, true, {1}});
    concurrent.Add({"Write right", Queue::Transfer, {{buffer, Access::CopyDest, false, right}}, record, true});
    const auto reordered = concurrent.Compile();
    CHECK(reordered && reordered->Passes()[0].name == "Write right");
    for (const auto& pass : reordered->Passes()) CHECK(pass.externalWaits.at(0).point.value == 4);
    concurrent.Add({"No partial shader views", Queue::Compute, {{buffer, Access::ComputeRead, false, left}}, record, true});
    CHECK(!concurrent.Compile());

    Graph overwritten;
    CHECK(overwritten.ImportBuffer(buffer, 128, Access::Undefined));
    overwritten.Add({"Full", Queue::Transfer, {{buffer, Access::CopyDest}}, record});
    overwritten.Add({"Patch", Queue::Compute, {{buffer, Access::CopyDest, false, right}}, record});
    overwritten.Add({"Only left survives", Queue::Graphics, {{buffer, Access::CopySource, false, left}}, record, true});
    const auto culled = overwritten.Compile();
    CHECK(culled && culled->Passes().size() == 2 && culled->Passes().front().name == "Full");
}

static void FrameHistory()
{
    const auto record = [](CommandRecorder&, const Resources&) -> Result<void> { return {}; };
    const Buffer buffer{{1, 25, 3}};
    Graph first;
    CHECK(first.ImportBuffer(buffer, 128, Access::CopySource, QueuePoint{1, 1, 9}));
    first.Add({"Update", Queue::Transfer, {{buffer, Access::CopyDest, false, BufferRange{0, 64}}}, record});
    first.Add({"Read", Queue::Graphics, {{buffer, Access::CopySource, false, BufferRange{0, 64}}}, record, true});
    const auto plan = first.Compile(std::array<ResourceHandle, 1>{buffer});
    CHECK(plan);
    const QueuePoint points[] = {{1, 2, 1}, {1, 0, 3}};
    CHECK(!plan->CaptureHistory(buffer, {}));
    CHECK(!plan->CaptureHistory({}, points));
    CHECK(!plan->CaptureHistory(buffer, std::array{points[0], QueuePoint{2, 0, 4}}));
    CHECK(!plan->CaptureHistory(buffer, std::array{points[0], points[0]}));
    const auto history = plan->CaptureHistory(buffer, points);
    CHECK(history && history->ready.size() == 3 && history->access == Access::CopySource);
    CHECK(history->capacity == 128 && history->ready[0].value == 9);
    Graph next;
    CHECK(!next.ImportHistory({buffer, Access::CopySource, 128, {points[0], points[0]}}));
    CHECK(next.ImportHistory(*history) && !next.ImportHistory(*history));
    next.Add({"Reuse history", Queue::Compute, {{buffer, Access::CopySource}}, record, true});
    const auto join = next.Compile();
    CHECK(join && join->Passes().front().externalWaits.size() == 3);
    CHECK(join->Passes().front().barriers.at(0).before == Access::CopySource);
}

static void TextureUses()
{
    const auto record = [](CommandRecorder&, const Resources&) -> Result<void> { return {}; };
    Graph images;
    CHECK(!images.CreateTexture({16, 16, Format::NoColor}));
    CHECK(!images.CreateTexture({16, 15, Format::BC1}));
    CHECK(!images.CreateTexture({16, 16, Format::RGBA8, "invalid", true}));
    const auto storage = *images.CreateTexture({16, 16, Format::R32Float, "storage", true});
    const auto ordinary = *images.CreateTexture({16, 16, Format::R32Float});
    const auto packed = *images.CreateTexture({16, 16, Format::BC7Srgb});
    const auto color = *images.CreateTexture({16, 16, Format::RGBA8Srgb});
    const auto depth = *images.CreateTexture({16, 16, Format::D32Float});
    images.Add({"Store", Queue::Graphics, {{storage, Access::ComputeWrite}}, record, true});
    images.Add({"Update", Queue::Graphics, {{ordinary, Access::CopyDest}, {packed, Access::CopyDest}}, record});
    images.Add({"Depth", Queue::Graphics, {{depth, Access::DepthWrite}}, record});
    images.Add({"Shade", Queue::Graphics, {{ordinary, Access::FragmentRead}, {packed, Access::FragmentRead},
        {color, Access::ColorAttachment}, {depth, Access::DepthRead}}, record, true});
    const auto plan = images.Compile();
    CHECK(plan && plan->PhysicalTextureCount() == 5 && plan->Passes().size() == 4);
    CHECK(plan->Passes().back().barriers.back().before == Access::DepthWrite);
    images.Add({"Invalid formats", Queue::Graphics, {{packed, Access::ColorAttachment}}, record, true});
    CHECK(!images.Compile());
    Graph bad;
    const auto tex = *bad.CreateTexture({16, 16, Format::R32Float});
    bad.Add({"No storage", Queue::Compute, {{tex, Access::ComputeWrite}}, record, true});
    CHECK(!bad.Compile());
}

int main()
{
    CopyIntervals();
    FrameHistory();
    TextureUses();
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
    CHECK(!plan->Inspect(points, mismatch) && !plan->Inspect({}, samples));
    const auto report = plan->Inspect(points, samples);
    CHECK(report && report->passNanoseconds == *times && report->logicalBytes == 0);
    CHECK(report->text.contains("wait q0@8") && report->text.contains("GPU 0 us"));
    CHECK(report->text.contains("[3] graphics \"Draw\"") && report->text.contains("after 2"));
    CHECK(!report->text.contains("Dead"));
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
    const auto packedReport = packed->Inspect();
    CHECK(packedReport && packedReport->logicalBytes == 3 * 16384 && packedReport->textureBytes == 2 * 16384);
    CHECK(packedReport->bufferBytes == 0 && !packedReport->text.contains("GPU"));
    CHECK(scratch.Compile({}, false)->Inspect()->textureBytes == 3 * 16384);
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
    const auto bufferReport = bufferPlan->Inspect();
    CHECK(bufferReport && bufferReport->bufferBytes == 480 && bufferReport->logicalBytes == 672);
    CHECK(bufferReport->text.contains("B0 \"second\" passes [3,3] 192 bytes"));
    CHECK(!buffers.Compile(std::array<ResourceHandle, 1>{first}));
    buffers.Add({"Invalid", Queue::Graphics, {{small, Access::ColorAttachment}}, record, true});
    CHECK(!buffers.Compile());

    Graph blocks;
    const auto bc = *blocks.CreateTexture({16, 8, Format::BC1, "Compressed"});
    blocks.Add({"Load", Queue::Transfer, {{bc, Access::CopyDest}}, record, true});
    CHECK(blocks.Compile()->Inspect()->textureBytes == 64);
    const auto huge = *blocks.CreateTexture({UINT32_MAX, UINT32_MAX, Format::RGBA32Float});
    blocks.Add({"Too large", Queue::Graphics, {{huge, Access::ColorAttachment}}, record, true});
    CHECK(!blocks.Compile()->Inspect());
}
