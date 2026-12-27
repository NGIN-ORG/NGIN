#include <NGIN/Renderer/Meshlet.hpp>
#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/Assets/Meshlets.hpp>
#include <NGIN/IO/FileView.hpp>
#include <NGIN/Math/Projection.hpp>

#include <array>
#include <cmath>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    namespace G = Graphics;
    namespace RG = RenderGraph;
    namespace R = Renderer;
    using G::Access;

    constexpr UInt32 Size = 128;
    constexpr Assets::AssetId Mesh{104};
    constexpr auto Format = G::Format::RGBA8;
    using Image = std::array<UInt32, Size * Size>;

    void Check(bool success, const char* reason)
    {
        if (!success) throw std::runtime_error(reason);
    }

    template<class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    struct Output
    {
        Image image;
        R::MeshletReport report;
    };

    auto Capture(G::Device& device, R::MeshletPipeline& pipeline, const Math::Matrix4F& camera,
                 std::span<const R::Instance> items, R::MeshletSettings options, R::Pipeline* reference = nullptr)
        -> Output
    {
        RG::Graph graph;
        const auto color = Require(graph.CreateTexture({Size,Size,Format,"Meshlet comparison"}));
        const R::Target target{color,Size,Size};
        std::shared_ptr<R::MeshletReadback> readback;
        if (reference) Require(reference->AddPasses(graph, target, camera, items));
        else
        {
            readback = Require(pipeline.AddPasses(graph, target, camera, items, options));
            Check(bool(readback) == options.inspect, "Unexpected readback on the normal GPU path");
        }
        const auto image = Require(device.CreateBuffer({sizeof(Image),G::Memory::Readback,"Visibility pixels"}));
        Require(graph.Import(image,Access::CopyDest));
        graph.Add({"Copy", G::Queue::Graphics, {{color,Access::CopySource},{image,Access::CopyDest}},
            [=](G::CommandRecorder& cmd, const RG::Resources& resources) {
                return cmd.CopyTexture(resources[color], image, Size * 4, false);
            }});
        graph.Add({"Read", G::Queue::Graphics, {{image,Access::HostRead}},
            [](G::CommandRecorder&, const RG::Resources&) -> G::Result<void> { return {}; }, true});
        const auto plan = Require(graph.Compile());
        Require(device.Wait(Require(plan.Execute(device)).back()));
        Output output{};
        Require(device.Read(image, 0, std::as_writable_bytes(std::span(output.image))));
        Require(device.Destroy(image));
        if (readback) output.report = Require(readback->Read());
        return output;
    }

    auto Place(UInt64 id, float x, float y, float z, float size = 1) -> R::Instance
    {
        return {id, Mesh, Math::AffineMatrix3F{size,0,0,x, 0,size,0,y, 0,0,size,z}};
    }

    // Orthographic reference computed from the fixture, independent of the
    // GPU bounds, matrix extraction, compacted draw order and history.
    void Match(const R::MeshletReport& report, std::span<const R::Instance> items, UInt32 lod, bool cull)
    {
        Check(report.choices.Size() == 2 * items.size(), "Incomplete GPU choice set");
        bool bins[2]{};
        for (UInt32 i = 0; i < items.size(); ++i)
        {
            const auto* model = items[i].transform.Data();
            const auto x = model[3], y = model[7], z = model[11];
            for (UInt32 j = 0; j < 2; ++j)
            {
                const auto center = x + (j ? .65f : -.65f);
                const bool expected = !cull || (std::abs(center) < 4.5f && std::abs(y) < 4.5f && z > -20.1f && z < -.1f);
                const auto& choice = report.choices[i * 2 + j];
                if (choice.instance != items[i].id || choice.meshlet != j || choice.visible != expected)
                    throw std::runtime_error("Incorrect meshlet visibility at instance " + std::to_string(i) +
                        " patch " + std::to_string(j) + " expected ID " + std::to_string(items[i].id) + " got " +
                        std::to_string(choice.instance) + " visibility " + std::to_string(choice.visible));
                Check(choice.level == lod, "Unexpected hysteresis level");
                bins[j] |= expected;
            }
        }
        Check(report.draws == UInt32(bins[0] + bins[1]), "Indirect compaction count");
    }
}

void TestMeshlets(NGIN::Graphics::Device& device, const char* path)
{
    IO::FileView storage;
    Check(storage.Open(IO::Path(path)).has_value(), "Cannot open meshlet test pack");
    const auto pack = Assets::PackView::Open(storage.Data());
    Check(bool(pack), "Missing meshlet test pack");
    const auto recipe = Assets::CookMeshlets(*pack, Mesh);
    Check(bool(recipe), "Could not cook meshlet fixture");
    const std::span sidecar(recipe->data(), recipe->Size());
    const auto set = Assets::ReadMeshlets(*pack, Mesh, sidecar);
    Check(set && set->meshlets.Size() == 2 && set->levels.Size() == 4, "Expected two separate fans with two levels");
    auto cmd = Require(device.Record());
    Check(!R::CreateMeshlet3D(device,cmd,Format,*pack,Mesh,UINT32_MAX,sidecar), "Invalid GPU capacity accepted");
    Check(!R::CreateMeshlet3D(device,cmd,Format,*pack,{102},1,sidecar), "Accepted wrong meshlet recipe");
    constexpr unsigned count = 71;
    auto pipeline = Require(R::CreateMeshlet3D(device,cmd,Format,*pack,Mesh,count,sidecar));
    auto other = Require(R::CreateMeshlet3D(device,cmd,Format,*pack,Mesh,count));
    auto reference = Require(R::Create3D(device,cmd,Format,*pack,std::array{Mesh}));
    Require(device.Submit(Require(cmd.Close())));

    const auto camera = Math::Orthographic(-4.f,4.f,-4.f,4.f,.1f,20.f,Math::Handedness::Right,
                                            Math::ClipDepthRange::OneToZero);
    std::array<R::Instance, count> items;
    for (UInt32 i = 0; i < count; ++i) items[i] = Place(0x100000000ull + i, 20 + float(i), 0, -5);
    items[0] = Place(0x10000000101ull, 0, 0, -5);
    items[1] = Place(1, -4, 1.5f, -3);
    items[2] = Place(2, 4, -1.5f, -2);
    items[3] = Place(3, 0, -3.1f, -3);
    items[4] = Place(4, 0, 8, -3);
    items[5] = Place(5, 0, 0, 3);
    items[6] = Place(6, 0, 0, -24);
    items[7] = Place(7, 0, 0, -7);
    items[7].material = {1,0,0,1}; // Behind the first fan, submitted later.
    items[70] = Place(70, 0, 2.4f, -5);
    items[70].material = {.3f,1,.6f,1};

    RG::Graph bad;
    const auto color = Require(bad.CreateTexture({Size,Size,Format,"Bad"}));
    Check(!pipeline->AddPasses(bad,{color,Size,Size},camera,items,{.hysteresis = 1}), "Invalid hysteresis accepted");
    Check(!pipeline->AddPasses(bad,{color,Size,Size},camera,items,{.errorPixels = -1}), "Negative threshold accepted");
    Check(!pipeline->AddPasses(bad,{color,Size / 2,Size},camera,items), "Wrong extent accepted");
    Check(!pipeline->AddPasses(bad,{color,Size,Size,true},camera,items,{.sharedDepth=color}),
          "Accepted color texture for shared depth");
    const auto base = Capture(device, *pipeline, camera, items, {}, reference.get()).image;
    const auto threshold = std::sqrt(2.f) * 16.f * set->levels[1].error;
    const auto render = [&](R::MeshletPipeline& renderer, float ratio, UInt32 lod, bool culling = true) {
        const auto out = Capture(device, renderer, camera, items, {.errorPixels=threshold*ratio,
                                   .hysteresis=.2f,.culling=culling,.inspect=true});
        Match(out.report, items, lod, culling);
        return out.image;
    };
    Check(render(*pipeline, .9f, 0) == base, "Full-detail pixels differ from the stock indexed pipeline");
    Check(render(*pipeline, 1.1f, 0) == base, "Fine level changed within hysteresis band");
    const auto coarse = render(*pipeline, 1.3f, 1);
    Check(coarse != base, "Coarser normals did not reach the framebuffer");
    for (UIntSize i = 0; i < coarse.size(); ++i)
        Check((coarse[i] == base[0]) == (base[i] == base[0]), "Meshlet perimeter coverage changed");
    Check(render(*pipeline, .9f, 1) == coarse, "Coarse level changed inside hysteresis band");
    Check(render(*other, .9f, 0) == base, "Camera histories interfered");
    Check(render(*pipeline, .9f, 1, false) == coarse, "Coarse culling changed visible pixels");
    Check(render(*pipeline, .79f, 0) == base, "Refinement did not restore full resolution");
    Check(render(*pipeline, .9f, 0, false) == base, "Fine culling changed visible pixels");
    Check(Capture(device, *pipeline, camera, items, {.errorPixels=0}).image == base, "No-readback frame differs");

    // Both patches miss a narrow frustum in the gap between them. The real
    // camera and its error threshold still select coarse detail.
    const auto frozen = Math::Orthographic(-.05f,.05f,-1.f,1.f,.1f,20.f,Math::Handedness::Right,
                                             Math::ClipDepthRange::OneToZero);
    auto one = std::span(items).first(1);
    const auto gap = Capture(device, *pipeline, camera, one, {.errorPixels=threshold*1.1f, .resetHistory=true,
                             .inspect=true, .cullingProjection=frozen});
    Check(gap.report.draws == 0 && !gap.report.choices[0].visible && !gap.report.choices[1].visible &&
          gap.report.choices[0].level == 1, "Frozen culling matrix affected projection or LOD");
    // A replacement in the same slot must ignore the prior object's history.
    const auto previous = items[0].id;
    items[0].id += UInt64{1} << 32;
    const auto swapped = Capture(device, *pipeline, camera, one, {.errorPixels=threshold*.95f, .inspect=true});
    Match(swapped.report, one, 0, true);
    Check(swapped.report.uploadBytes == 176 + 80 + 4 * 4 + 4, "Unexpected per-frame upload work");
    items[0].id = previous;

    std::array overlap{items[0],items[7]};
    const auto layer = Capture(device, *pipeline, camera, one, {.overdraw=true});
    const auto twice = Capture(device, *pipeline, camera, overlap, {.overdraw=true});
    const auto sample = 64 * Size + 54;
    Check((twice.image[sample] & 255) > (layer.image[sample] & 255) + 15,
          "Overdraw did not accumulate a hidden surface");
    overlap[1].material.opacity = 0;
    Check(Capture(device, *pipeline, camera, overlap, {.overdraw=true}).image == layer.image,
          "Overdraw ignored alpha clipping");

    // One instance per bin at different scales exercises simultaneous levels.
    const std::array scaled{Place(101,-2,0,-2,.5f), Place(102,1,0,-3,1.5f)};
    const auto mixed = Capture(device, *pipeline, camera, scaled, {.errorPixels=threshold, .inspect=true});
    Check(mixed.report.draws == 4 && mixed.report.choices[0].level == 1 && mixed.report.choices[2].level == 0,
          "Incorrect concurrent level bins");
    const auto hidden = std::span(items).subspan(8, 62);
    const auto empty = Capture(device, *pipeline, camera, hidden, {.inspect=true});
    Match(empty.report, hidden, 0, true);
    for (const auto pixel : empty.image) Check(pixel == base[0], "All-culled frame left geometry behind");
}
