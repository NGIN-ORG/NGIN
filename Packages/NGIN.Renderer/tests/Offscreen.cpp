#include <NGIN/Renderer/TwoD.hpp>
#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/IO/FileView.hpp>
#include <NGIN/Math/Projection.hpp>

#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>

void TestMeshlets(NGIN::Graphics::Device& device, const char* path);

namespace
{
    using namespace NGIN;
    namespace G = Graphics;
    namespace RG = RenderGraph;
    using G::Access;

    constexpr UInt32 Size = 128;
    using Pixel = std::array<UInt8, 4>;
    using Image = std::array<Pixel, Size * Size>;
    constexpr Assets::AssetId Quad{101}, Tree{102}, Overlay{103};
    constexpr Pixel Backdrop{64, 128, 191, 255};

    template<class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Place(UInt64 id, Assets::AssetId mesh, float x, float y, float z, float size = 1.f) -> Renderer::Instance
    {
        return {id, mesh, Math::AffineMatrix3F{size, 0, 0, x, 0, size, 0, y, 0, 0, size, z}};
    }

    auto Scene(G::Device& device, const char* path, G::Buffer readback, bool depth, G::Texture imported,
               bool mapped) -> RG::Plan
    {
        IO::FileView file;
        Check(file.Open(IO::Path(path)).has_value(), "Cannot map reference pack");
        const auto pack = Assets::PackView::Open(file.Data());
        Check(pack.has_value(), "Invalid cooked test pack");
        {
            auto discarded = Require(device.Record());
            auto bad = Renderer::Create2D(device, discarded, G::Format::RGBA8, *pack,
                                          std::array{Quad, Assets::AssetId{201}});
            Check(!bad, "Texture accepted as a mesh");
            Check(bad.error().message.contains("201"), bad.error().message.c_str());
        }
        auto uploads = Require(device.Record());
        const std::array meshes{Quad, depth ? Tree : Overlay, mapped ? Assets::AssetId{105} : Quad,
                                mapped ? Assets::AssetId{106} : Quad};
        auto pipeline = Require((depth ? Renderer::Create3D : Renderer::Create2D)(
            device, uploads, G::Format::RGBA8, *pack, meshes));
        Require(device.Submit(Require(uploads.Close())));

        RG::Graph graph;
        const auto preserve = imported != G::Texture{};
        const auto color = preserve ? imported :
            Require(graph.CreateTexture({Size, Size, G::Format::RGBA8, "Reference color"}));
        const Renderer::Target target{color, Size, Size, preserve};
        using namespace Math;
        constexpr auto right = Handedness::Right;
        constexpr auto reversed = ClipDepthRange::OneToZero;
        const auto view = depth ? Perspective(std::numbers::pi_v<float> / 2, 1.f, .1f, 16.f, right, reversed)
                                : Orthographic(-2.f, 2.f, -2.f, 2.f, .1f, 16.f, right, reversed);
        auto missing = pipeline->AddPasses(graph, target, view,
            std::array{Place(74, depth ? Overlay : Tree, 0, 0, -2)});
        Check(!missing && missing.error().message.contains("74"), "Undiagnosed nonresident instance");

        if (preserve)
        {
            RG::Graph missingBackground;
            Require(missingBackground.Import(color, Access::Undefined));
            Require(pipeline->AddPasses(missingBackground, target, view, {}));
            Check(!missingBackground.Compile(std::array<G::ResourceHandle, 1>{color}),
                  "Preserving undefined color should fail graph compilation");

            Require(graph.Import(color, Access::Undefined));
            graph.Add({"Host background", G::Queue::Graphics, {{color, Access::ColorAttachment}},
                [color](G::CommandRecorder& cmd, const RG::Resources&)
                {
                    if (auto r = cmd.BeginRendering(color, {.clearColor = {.25f, .5f, .75f, 1.f}}); !r) return r;
                    return cmd.EndRendering();
                }});
        }

        if (depth)
        {
            // The checker is submitted last, behind the center of the tree.
            const std::array scene{Place(1, Tree, 0, -1.6f, -5), Place(2, Quad, 0, -1.6f, -6, 3.2f)};
            auto instances = std::vector(scene.begin(), scene.end());
            if (mapped)
            {
                instances.push_back(Place(3, {105}, 0, -.5f, -4));
                instances.push_back(Place(4, {106}, 1.5f, -.5f, -4));
            }
            Require(pipeline->AddPasses(graph, target, view, instances));
        }
        else
        {
            // A repeated mesh after the translucent wash must retain painter order.
            const std::array scene{Place(1, Quad, -1, -.5f, -1), Place(2, Quad, 1, -.5f, -1),
                                   Place(3, Overlay, 1, -.5f, -2), Place(4, Quad, 1, -.25f, -3, .5f)};
            Require(pipeline->AddPasses(graph, target, view, scene));
        }
        Require(graph.Import(readback, Access::CopyDest));
        graph.Add({"Read pixels", G::Queue::Graphics, {{color, Access::CopySource}, {readback, Access::CopyDest}},
            [=](G::CommandRecorder& cmd, const RG::Resources& resources)
            {
                return cmd.CopyTexture(resources[color], readback, Size * 4, false);
            }});
        graph.Add({"Host", G::Queue::Graphics, {{readback, Access::HostRead}},
            [](G::CommandRecorder&, const RG::Resources&) -> G::Result<void> { return {}; }, true});
        auto plan = Require(graph.Compile());
        Check(plan.PhysicalTextureCount() == UIntSize(!preserve) + UIntSize(depth), "Unexpected depth allocation");
        return plan;
    }

    void Match(const Image& image, UInt32 x, UInt32 y, Pixel expected, int tolerance = 1)
    {
        const auto& pixel = image[y * Size + x];
        for (UInt32 channel = 0; channel < 4; ++channel)
            if (std::abs(int(pixel[channel]) - int(expected[channel])) > tolerance)
                throw std::runtime_error("Mismatch at (" + std::to_string(x) + "," + std::to_string(y) +
                    ") channel " + std::to_string(channel) + ", expected " + std::to_string(expected[channel]) +
                    ", got " + std::to_string(pixel[channel]));
    }

    auto Checker(UInt32 x, UInt32 y, bool preserve) -> Pixel
    {
        // An orthographic unit square occupies 32x32 pixels. Check all
        // quadrants, both instances, the blend and the final overdraw.
        constexpr Pixel amber{247, 185, 68, 255}, cream{255, 245, 220, 255};
        const auto background = preserve ? Backdrop : Pixel{14, 23, 38, 255};
        if (y < 48 || y >= 80) return background;
        if (x >= 16 && x < 48) return (x < 32) == (y < 64) ? amber : cream;
        if (x >= 88 && x < 104 && y >= 56 && y < 72) return (x < 96) == (y < 64) ? amber : cream;
        if (x >= 80 && x < 112)
            return (x < 96) == (y < 64) ? Pixel{139, 180, 146, 255} : Pixel{143, 210, 222, 255};
        return background;
    }

    auto Grove(UInt32 x, UInt32 y, bool preserve) -> Pixel
    {
        // At 90 degrees the focal length is half the image width. The centered
        // camera sees only the front facets. Project the known silhouette at
        // pixel centers and resolve coverage front-to-back, independent of GPU
        // submission order. Colors are references under the fixed key and sky.
        constexpr float focal = Size / 2.f;
        const float dx = std::abs(float(x) + .5f - focal);
        const float dy = float(y) + .5f - focal;
        constexpr float apex = -1.6f * focal / 5.f;
        constexpr float base = .8f * focal / 4.2f;
        if (dy < base && dx < (dy - apex) * base / (base - apex)) return {43, 143, 79, 255};
        if (dx < .12f * focal / 4.88f && dy >= .6f * focal / 4.88f && dy < 1.6f * focal / 4.88f)
            return {78, 40, 22, 255};
        constexpr float half = 1.6f * focal / 6.f;
        if (dx < half && std::abs(dy) < half)
            return (x < Size / 2) == (y < Size / 2) ? Pixel{216, 162, 59, 255} : Pixel{223, 214, 190, 255};
        return preserve ? Backdrop : Pixel{156, 201, 224, 255};
    }

    void MaterialViews(G::Device& device, const char* path, bool depth)
    {
        IO::FileView file;
        Check(file.Open(IO::Path(path)).has_value(), "Cannot map reference pack");
        const auto pack = Assets::PackView::Open(file.Data());
        Check(pack.has_value(), "Invalid cooked test pack");
        auto uploads = Require(device.Record());
        auto pipeline = Require((depth ? Renderer::Create3D : Renderer::Create2D)(
            device, uploads, G::Format::RGBA8, *pack, std::array{Quad}));
        Require(device.Submit(Require(uploads.Close())));
        RG::Graph graph;
        const auto first = Require(graph.CreateTexture({Size, Size, G::Format::RGBA8, "First"}));
        const auto second = Require(graph.CreateTexture({Size, Size, G::Format::RGBA8, "Second"}));
        const auto wrong = Require(graph.CreateTexture({Size, Size, G::Format::BGRA8, "Wrong format"}));
        const auto camera = Math::Orthographic(-2.f, 2.f, -2.f, 2.f, .1f, 16.f, Math::Handedness::Right,
                                               Math::ClipDepthRange::OneToZero);
        std::array items{Place(1, Quad, -1, -.5f, -1), Place(2, Quad, 1, -.5f, -1)};
        auto invisible = items;
        for (auto& item : invisible) item.material.opacity = 0;
        const std::array views{Renderer::View{{first, Size, Size}, camera, items, "Main"},
                               Renderer::View{{second, Size, Size}, camera, invisible, "Detail"}};
        Check(!pipeline->AddViews(graph, {}), "Accepted empty view family");
        Check(!pipeline->AddPasses(graph, {wrong, Size, Size}, camera, items), "Accepted wrong format");
        Check(!pipeline->AddPasses(graph, {first, Size / 2, Size}, camera, items), "Accepted wrong extent");
        invisible[0].material.blue = std::numeric_limits<float>::quiet_NaN();
        Check(!pipeline->AddViews(graph, views), "Accepted non-finite material in second view");
        invisible[0].material.blue = 1;
        items[0].material.red = 1.01f;
        Check(!pipeline->AddViews(graph, views), "Accepted out-of-range tint");
        items[0].material = {1, 0, 0, .5f};
        items[1].material = {0, 1, 0, 1};
        const auto work = Require(pipeline->AddViews(graph, views));
        Check(work.views == 2 && work.instances == 4 && work.draws == 2 && work.uploadBytes == 384,
              "Per-instance materials broke adjacent batching");
        items[0].material = items[1].material = {};
        pipeline.reset();
        std::array<G::Buffer, 2> buffers{};
        for (unsigned i = 0; i < 2; ++i)
        {
            const auto buffer = Require(device.CreateBuffer({sizeof(Image), G::Memory::Readback, "Material pixels"}));
            buffers[i] = buffer;
            Require(graph.Import(buffer, Access::CopyDest));
            const auto target = views[i].target.color;
            graph.Add({"Copy", G::Queue::Graphics, {{target, Access::CopySource}, {buffer, Access::CopyDest}},
                [=](G::CommandRecorder& cmd, const RG::Resources& resources)
                {
                    return cmd.CopyTexture(resources[target], buffer, Size * 4, false);
                }});
            graph.Add({"Read", G::Queue::Graphics, {{buffer, Access::HostRead}},
                [](G::CommandRecorder&, const RG::Resources&) -> G::Result<void> { return {}; }, true});
        }
        const auto plan = Require(graph.Compile());
        Check(plan.Passes().front().name.starts_with("Main / "), "Missing view name");
        Require(device.Wait(Require(plan.Execute(device)).back()));
        Image main{}, detail{};
        Require(device.Read(buffers[0], 0, std::as_writable_bytes(std::span(main))));
        Require(device.Read(buffers[1], 0, std::as_writable_bytes(std::span(detail))));
        for (auto buffer : buffers) Require(device.Destroy(buffer));
        const auto background = depth ? Pixel{156, 201, 224, 255} : Pixel{14, 23, 38, 255};
        unsigned covered{};
        for (UInt32 y = 48; y < 80; ++y)
            for (UInt32 x = 16; x < 48; ++x)
            {
                Match(detail, x, y, background);
                const auto& green = main[y * Size + x + 64];
                Check(!green[0] && green[1] > 100 && !green[2], "Wrong tint for second instance");
                if (!depth)
                    Match(main, x, y, (x < 32) == (y < 64) ? Pixel{131, 12, 19, 255} : Pixel{135, 12, 19, 255});
                else if (main[y * Size + x][1] == 0) ++covered;
                else Match(main, x, y, background);
            }
        if (depth) Check(covered == 512, "Expected 50 percent depth coverage");
    }

    void Test(G::Device& device, const char* path, bool depth, bool preserve, bool mapped = false)
    {
        auto buffer = Require(device.CreateBuffer({sizeof(Image), G::Memory::Readback, "Reference readback"}));
        G::Texture imported{};
        if (preserve) imported = Require(device.CreateTexture({Size, Size, G::Format::RGBA8, "Host color"}));
        // Pack mapping, pipeline, graph and input matrices have already expired
        // when Execute records the plan. Release the plan before waiting too.
        const auto points = Require(Scene(device, path, buffer, depth, imported, mapped).Execute(device));
        Require(device.Wait(points.back()));
        if (preserve) Require(device.Destroy(imported));
        Image image{};
        Require(device.Read(buffer, 0, std::as_writable_bytes(std::span(image))));
        Require(device.Destroy(buffer));

        for (UInt32 y = 0; y < Size; ++y)
            for (UInt32 x = 0; x < Size; ++x)
                // The normal points away from the key and ORM occludes the sky.
                // Only emission should remain in front of the palette-shaded scene.
                if (mapped && x >= 56 && x < 72 && y >= 56 && y < 72)
                    Match(image, x, y, {51, 26, 77, 255});
                // Large UV gradients must sample the checkerboard's 1x1 tail.
                else if (mapped && x >= 80 && x < 96 && y >= 56 && y < 72)
                    Match(image, x, y, {251, 215, 144, 255});
                else Match(image, x, y, depth ? Grove(x, y, preserve) : Checker(x, y, preserve));
    }
}

int main(int argc, char** argv)
try
{
    Check(argc >= 3, "Missing renderer API or pack");
    G::DeviceDesc desc{};
    for (int i = 3; i < argc; ++i)
    {
        const std::string_view option(argv[i]);
        if (option == "--validation") desc.validation = true;
        else if (option == "--allow-software") desc.allowSoftware = true;
        else throw std::runtime_error("Unknown renderer test flag");
    }
    const std::string_view api(argv[1]);
    std::unique_ptr<G::Device> device;
    if (api == "Vulkan") device = Require(G::Vulkan::CreateDevice(desc));
#ifdef _WIN32
    if (api == "D3D12") device = Require(G::D3D12::CreateDevice(desc));
#endif
    Check(bool(device), "Unsupported renderer API");
    MaterialViews(*device, argv[2], false);
    MaterialViews(*device, argv[2], true);
    Test(*device, argv[2], true, false, true);
    TestMeshlets(*device, argv[2]);
    for (bool preserve : {false, true})
    {
        Test(*device, argv[2], false, preserve);
        Test(*device, argv[2], true, preserve);
    }
    std::cout << device->Info().adapter << " passed cooked 2D and 3D reference checks\n";
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
