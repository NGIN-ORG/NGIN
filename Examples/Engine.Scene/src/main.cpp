#include "Draw.hpp"
#include "SceneCheck.hpp"
#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/IO/FileView.hpp>
#include "WindowCheck.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <thread>

namespace Player
{
    namespace P = Platform;

    struct Options
    {
        G::DeviceDesc device{.presentation = true};
        std::string_view scene{};
        unsigned frames{};
        bool d3d12{}, verify{}, inspect{};
    };

    auto Parse(int argc, char** argv) -> Options
    {
        Options options;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg = argv[i];
            if (arg == "--validation") options.device.validation = true;
            else if (arg == "--allow-software") options.device.allowSoftware = true;
            else if (arg == "--verify-window") options.verify = true;
            else if (arg == "--verify-scene") options.device.presentation = false;
            else if (arg == "--inspect-scene") options.inspect = true;
            else if (arg == "--scene" && i + 1 < argc)
            {
                options.scene = argv[++i];
                if (options.scene.empty() || options.scene.starts_with("--"))
                    throw std::runtime_error("--scene requires a filename");
            }
            else if (arg == "--vulkan") options.d3d12 = false;
#ifdef _WIN32
            else if (arg == "--d3d12") options.d3d12 = true;
#endif
            else if (arg == "--frames" && i + 1 < argc)
            {
                const std::string_view value = argv[++i];
                const auto end = value.data() + value.size();
                const auto r = std::from_chars(value.data(), end, options.frames);
                if (r.ec != std::errc{} || r.ptr != end || !options.frames)
                    throw std::runtime_error("Expected a positive frame count");
            }
            else throw std::runtime_error("Unknown or incomplete option: " + std::string(arg));
        }
        if (options.inspect && (!options.device.presentation || options.frames || options.verify))
            throw std::runtime_error("--inspect-scene cannot be combined with rendering checks");
        if (!options.device.presentation && (options.frames || options.verify))
            throw std::runtime_error("--verify-scene is an offscreen check");
        if (options.verify)
        {
            if (options.frames) throw std::runtime_error("--verify-window sets its own frame limit");
            options.frames = 12;
        }
        return options;
    }

    void Inspect(const Assets::PackView& pack, const Scene::Document& scene)
    {
        const auto snapshot = World::World(scene).Extract();
        std::cout << "id,mesh,meshRevision,texture,textureRevision,m00,m01,m02,m03,m10,m11,m12,m13,m20,m21,m22,m23,red,green,blue,opacity\n"
                  << std::setprecision(17);
        for (const auto& item : snapshot.objects)
        {
            // Scene validation and PackView::Open already checked these references.
            const auto mesh = pack.Mesh(item.mesh);
            const auto texture = pack.Texture(mesh->texture);
            std::cout << item.id << ',' << item.mesh.value << ',' << mesh->revision << ','
                      << mesh->texture.value << ',' << texture->revision;
            for (UIntSize i = 0; i < 12; ++i) std::cout << ',' << item.current.Data()[i];
            for (const auto channel : item.tint.channels) std::cout << ',' << channel;
            std::cout << '\n';
        }
    }

    auto Device(const Options& options) -> std::unique_ptr<G::Device>
    {
#ifdef _WIN32
        if (options.d3d12) return Require(G::D3D12::CreateDevice(options.device));
#endif
        return Require(G::Vulkan::CreateDevice(options.device));
    }

    void Play(const Options& options, const Assets::PackView& pack, const Scene::Document& scene)
    {
        auto device = Device(options);
        if (!options.device.presentation)
        {
            Check::Scene(*device, pack, scene);
            std::cout << "Verified scene motion and debug origins on " << device->Info().adapter << '\n';
            return;
        }
        World::World world(scene);
#ifdef SCENE_2D
        constexpr auto title = "NGIN 2D  |  Amber checker";
#else
        constexpr auto title = "NGIN 3D  |  Evergreen grove";
#endif
        P::Window window(960, 540, title);
        const auto native = window.Native();
        const G::NativeWindow surface{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                              : G::WindowSystem::Xcb,
                                      native.display, native.window};
        std::unique_ptr<G::Swapchain> chain;
        std::unique_ptr<Drawing> drawing;
        UInt32 width{}, height{};
        unsigned frames{}, acquired{}, presents{}, retries{}, resized{};
        bool paused = false, debug = options.verify;
        auto last = std::chrono::steady_clock::now();
        WindowCheck check;

        const auto retire = [&] {
            if (drawing) drawing->Drain();
            chain.reset();
        };
        const auto changed = [&](const G::Error& error) {
            if (error.code != G::ErrorCode::SurfaceChanged) return false;
            if (++retries > 12) throw std::runtime_error("Presentation surface did not stabilize");
            retire();
            return true;
        };
        while (!options.frames || frames < options.frames)
        {
            const auto input = window.Poll();
            if (input.quit || input.Pressed(P::Key::Escape)) break;
            const auto now = std::chrono::steady_clock::now();
            const auto dt = std::chrono::duration<double>(now - last).count();
            last = now;
            if (options.verify)
            {
                const auto phase = check.phase;
                check.Observe(native, input, frames);
                if (check.phase == WindowCheck::Resizing || check.phase == WindowCheck::Minimizing ||
                    phase == WindowCheck::Minimizing)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(4));
                    continue;
                }
            }
            if (!input.width || !input.height)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                continue;
            }
            if (!chain || width != input.width || height != input.height)
            {
                retire();
                width = input.width;
                height = input.height;
                chain = Require(device->CreateSwapchain({surface, width, height, true}));
                ++resized;
            }

            if (input.Pressed(P::Key::F1)) debug = !debug;
            if (input.Pressed(P::Key::Space)) world.SetPaused(paused = !paused);
            const double x = int(input.Down(P::Key::Right)) - int(input.Down(P::Key::Left));
            const double y = int(input.Down(P::Key::Up)) - int(input.Down(P::Key::Down));
            if (!world.SetVelocity(1, Math::Vector3D{x, y, 0}))
                throw std::runtime_error("Expected a controllable root with ID 1");
            if (paused && input.Pressed(P::Key::Enter)) world.Step();
            else world.Advance(std::min(dt, .1));

            auto next = chain->Acquire();
            if (!next && (next.error().code == G::ErrorCode::Timeout || changed(next.error()))) continue;
            const auto image = Require(std::move(next));
            ++acquired;
            if (!drawing) drawing = std::make_unique<Drawing>(*device, image.desc.format, pack, scene);
            drawing->Render(image, world.Extract(), debug);
            ++presents;
            auto presented = chain->Present();
            if (!presented && changed(presented.error())) continue;
            Require(presented);
            retries = 0;
            ++frames;
        }
        retire();
        if (options.verify && (check.phase != WindowCheck::Restored || resized < 2 || frames != options.frames ||
                               acquired != presents || presents != frames))
            throw std::runtime_error("Expected resize, suspension, restore and exactly one present per frame");
        std::cout << title << " | " << frames << " frames, " << acquired << " acquired, " << presents
                  << " presents" << (options.verify ? ", resized and restored" : "") << '\n';
    }
}

int main(int argc, char** argv)
try
{
    using namespace NGIN;
    const auto options = Player::Parse(argc, argv);
    const auto binary = IO::Path(argv[0]).Parent();
    const auto content = binary.Filename() == "bin" ? binary.Parent() : IO::Path{};
    const auto document = options.scene.empty() ? content.Join("scene.json") : IO::Path(options.scene);
    IO::FileView storage, file;
    if (!storage.Open(content.Join("content.ngap"))) throw std::runtime_error("Cannot map content.ngap");
    const auto pack = Assets::PackView::Open(storage.Data());
    if (!pack) throw std::runtime_error(std::string(pack.error()));
    if (!file.Open(document)) throw std::runtime_error("Cannot map " + std::string(document.View()));
    const auto scene = Scene::Parse({reinterpret_cast<const char*>(file.Data().data()), file.Data().size()});
    if (!scene) throw std::runtime_error(scene.error().CStr());
    if (const auto valid = Scene::Validate(*scene, &*pack); !valid) throw std::runtime_error(valid.error().CStr());
    if (options.inspect) Player::Inspect(*pack, *scene);
    else Player::Play(options, *pack, *scene);
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
