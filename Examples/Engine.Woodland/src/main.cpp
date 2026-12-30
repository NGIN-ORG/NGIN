#include "Drawing.hpp"
#include "Checks.hpp"
#include "Devices.hpp"

#include <NGIN/Graphics/Backend/Vulkan.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/IO/FileView.hpp>
#include <NGIN/Platform/Window.hpp>
#include <NGIN/Renderer/FrameHud.hpp>

#include <charconv>
#include <iostream>
#include <thread>

namespace Moss
{
    namespace P = Platform;
    using K = P::Key;

    struct Options
    {
        G::DeviceDesc device{};
        bool d3d{}, verify{}, edit{}, hidden{}, zoom{}, headless{};
        const char* level{};
        const char* scene{};
        IO::Path content;
        const char* save = "workshop.map";
        const char* capture{};
        const char* replay{};
        unsigned frames{}, tick{}, benchmark{};
    };

    auto Parse(int argc, char** argv) -> Options
    {
        Options o;
        const auto binary = IO::Path(argv[0]).Parent();
        if (binary.Filename() == "bin") o.content = binary.Parent();
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view flag = argv[i];
            const auto next = [&] {
                if (++i >= argc || !*argv[i]) throw std::runtime_error("Missing option value");
                return argv[i];
            };
            const auto count = [&] {
                const std::string_view value = next();
                unsigned n{};
                const auto end = value.data() + value.size();
                const auto r = std::from_chars(value.data(), end, n);
                if (r.ptr != end || r.ec != std::errc{} || !n) throw std::runtime_error("Expected a positive count");
                return n;
            };
            if (flag == "--vulkan") o.d3d = false;
#ifdef _WIN32
            else if (flag == "--d3d12") o.d3d = true;
#endif
            else if (flag == "--validation") o.device.validation = true;
            else if (flag == "--allow-software") o.device.allowSoftware = true;
            else if (flag == "--level") o.level = next();
            else if (flag == "--scene") o.scene = next();
            else if (flag == "--save-level") o.save = next();
            else if (flag == "--capture") o.capture = next();
            else if (flag == "--replay") o.replay = next();
            else if (flag == "--frames") o.frames = count();
            else if (flag == "--tick") o.tick = count();
            else if (flag == "--edit") o.edit = true;
            else if (flag == "--zoom") o.zoom = true;
            else if (flag == "--no-hud") o.hidden = true;
            else if (flag == "--verify") o.verify = true;
            else if (flag == "--headless") o.headless = true;
            else if (flag == "--benchmark") o.benchmark = count();
            else throw std::runtime_error("Unknown flag " + std::string(flag));
        }
        if (bool(o.capture) + o.verify + bool(o.benchmark) + bool(o.frames) + o.headless > 1)
            throw std::runtime_error("Choose capture, verify, benchmark, headless or window frames");
        if (o.level && o.scene) throw std::runtime_error("Choose --scene or --level");
        if (o.headless && !o.replay) throw std::runtime_error("Headless mode requires --replay");
        if (o.tick && (!o.replay || (!o.capture && !o.headless)))
            throw std::runtime_error("Use --tick with --replay and --capture or --headless");
        if (o.replay && (o.edit || o.verify || o.benchmark))
            throw std::runtime_error("Replay requires play, capture or headless mode");
        o.device.presentation = !o.capture && !o.verify && !o.benchmark && !o.headless;
        return o;
    }

    auto Device(const Options& o) -> std::unique_ptr<G::Device>
    {
#ifdef _WIN32
        if (o.d3d) return Require(G::D3D12::CreateDevice(o.device));
#endif
        return Require(G::Vulkan::CreateDevice(o.device));
    }

    auto Shot(const Game& game, const Options& o) -> Screen
    {
        const auto h = game.Hero();
        Screen view;
        view.camera.Follow(h.foot.x - (o.zoom ? 138 : 180), h.foot.y - 156, o.zoom);
        view.hidden = o.hidden;
        view.editing = o.edit;
        view.brush = {h.foot.x / Tile, h.foot.y / Tile - 1};
        return view;
    }

    void Play(G::Device& device, const Assets::PackView& pack, const Level& level, const Options& o, const Replay& run)
    {
        P::Window window(1024, 576, "Mosslight  |  Twilight Glen");
        const auto native = window.Native();
        const G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                            : G::WindowSystem::Xcb,
                                     native.display, native.window};
        std::unique_ptr<G::Swapchain> chain;
        std::unique_ptr<Drawing> drawing;
        auto game = std::make_unique<Game>(level);
        Workshop edit(level);
        auto view = Shot(*game, o);
        using NGIN::Renderer::StatsView;
        NGIN::Renderer::FrameHud hud(device, o.replay || o.hidden ? StatsView::Off : StatsView::Compact);
        bool active{};
        Pad pad;
        bool pending{}, zoom = o.zoom, preview = run.Size() != 0;
        unsigned width{}, height{}, presented{}, retries{}, cursor{};
        double lastPress{}, note{}, accumulator{};
        using Clock = std::chrono::steady_clock;
        auto last = Clock::now();
        const auto retire = [&] {
            if (drawing) drawing->Drain();
            chain.reset();
        };
        const auto recover = [&](const G::Error& e) {
            if (e.code != G::ErrorCode::SurfaceChanged) throw std::runtime_error(e.message);
            if (++retries > 12) throw std::runtime_error("Mosslight surface did not stabilize");
            retire();
        };
        while (!o.frames || presented < o.frames)
        {
            const auto input = window.Poll();
            const auto now = Clock::now();
            const auto dt = std::clamp(std::chrono::duration<double>(now - last).count(), 0., .1);
            last = now;
            if (input.quit || input.Pressed(K::Escape)) break;
            if (!o.replay && input.Pressed(K::F3)) hud.Cycle();
            if (!input.width || !input.height)
            {
                hud.Reset();
                std::this_thread::sleep_for(std::chrono::milliseconds(12));
                continue;
            }
            if (!chain || width != input.width || height != input.height)
            {
                hud.Reset();
                retire();
                width = input.width;
                height = input.height;
                chain = Require(device.CreateSwapchain({handle, width, height, true}));
            }

            const auto& controller = pad.Poll(input.focused);
            const auto pressed = [&](K k) { return input.Pressed(k) || controller.Pressed(k); };
            const auto down = [&](K k) { return input.Down(k) || controller.Down(k); };
            if (!input.Presses().empty()) view.pad = false;
            if (!controller.Presses().empty()) view.pad = true;
            const int dx = (down(K::Right) || down(K::D)) - (down(K::Left) || down(K::A));
            const int dy = (down(K::Down) || down(K::S)) - (down(K::Up) || down(K::W));
            if (pressed(K::F) || input.wheel) zoom = input.wheel ? input.wheel > 0 : !zoom;
            if (pressed(K::M)) view.muted = !view.muted;
            if (pressed(K::H)) view.hidden = !view.hidden;
            note -= dt;
            if (note <= 0) view.message = {};
            const auto tell = [&](std::string_view text) { view.message = text; note = 2.; };
            if (pressed(K::Tab))
            {
                preview = view.paused = pending = false;
                accumulator = 0;
                if (!view.editing)
                {
                    view.editing = true;
                    view.brush = {game->Hero().foot.x / Tile, game->Hero().foot.y / Tile - 1};
                    view.brush.y = std::clamp(view.brush.y, 0, Rows - 1);
                }
                else
                {
                    edit.Commit();
                    try
                    {
                        const auto checked = Level::Parse(edit.Map().Serialize().View());
                        game = std::make_unique<Game>(checked);
                        view.editing = false;
                        view.message = {};
                    }
                    catch (const std::runtime_error&) { tell("CHECK SPAWN AND SHRINE"); }
                }
            }
            if (view.editing)
            {
                if (pressed(K::Z) || pressed(K::Y)) edit.History(pressed(K::Y));
                const int next = int(pressed(K::E)) - int(pressed(K::Q));
                if (next)
                {
                    edit.Commit();
                    view.tile = Brushes[(Brushes.find(view.tile) + Brushes.size() + next) % Brushes.size()];
                }
                lastPress -= dt;
                if (dx || dy)
                {
                    if (lastPress <= 0)
                    {
                        view.brush.x = std::clamp(view.brush.x + dx, 0, Columns - 1);
                        view.brush.y = std::clamp(view.brush.y + dy, 0, Rows - 1);
                        lastPress = .095;
                    }
                }
                else lastPress = 0;
                const auto mouse = view.camera.Pick(input.mouseX, input.mouseY, width, height);
                const auto active = [&](K key) { return pressed(key) || down(key); };
                const bool pointing = input.deltaX || input.deltaY || active(K::MouseLeft) || active(K::MouseRight);
                if (pointing && mouse.x >= 0) view.brush = mouse;
                const bool erase = active(K::Delete) || (active(K::MouseRight) && mouse.x >= 0);
                if (!pressed(K::Tab) && (erase || active(K::Space) || (active(K::MouseLeft) && mouse.x >= 0)))
                    edit.Paint(view.brush, erase ? '.' : view.tile);
                else edit.Commit();
                if (pressed(K::F5))
                {
                    try { edit.Map().Save(IO::Path(o.save)); tell("LEVEL SAVED"); }
                    catch (const std::runtime_error&) { tell("SAVE FAILED   CHECK PATH OR FOX SPAWN"); }
                }
                if (pressed(K::F9))
                {
                    try { edit = Workshop(Level::Load(IO::Path(o.save))); tell("SAVED LEVEL OPENED"); }
                    catch (const std::runtime_error&) { tell("NO VALID SAVED LEVEL"); }
                }
                const int bw = zoom ? 384 : 512, bh = zoom ? 216 : 288;
                const auto px = view.brush.x * Tile, py = view.brush.y * Tile;
                const int margin = pointing ? 0 : 36;
                view.camera.Follow(std::clamp(view.camera.x, px + margin + Tile - bw, px - margin),
                                   std::clamp(view.camera.y, py + margin + Tile - bh, py - margin), zoom);
            }
            else
            {
                if (pressed(K::P)) view.paused = !view.paused;
                if (pressed(K::R) || (game->Hero().won && pressed(K::Enter)))
                {
                    preview = view.paused = pending = false;
                    game->Reset();
                }
                if (!view.paused)
                {
                    pending |= pressed(K::Space) || pressed(K::W) || pressed(K::Up);
                    accumulator += preview && o.frames ? 1. / Ticks : dt;
                    while (accumulator >= 1. / Ticks)
                    {
                        Action action{dx, pending || down(K::Space) || down(K::W) || down(K::Up)};
                        if (preview)
                        {
                            action = run[cursor++];
                            preview = cursor < run.Size();
                        }
                        const auto cue = game->Step(action);
                        if (!view.muted && !o.frames && !o.replay) Sound(cue);
                        pending = false;
                        accumulator -= 1. / Ticks;
                    }
                }
                const auto foot = game->Hero().foot;
                const int edge = zoom ? 130 : 180;
                const int left = std::clamp(view.camera.x, foot.x - edge - 40, foot.x - edge);
                const int top = std::clamp(view.camera.y, foot.y - 167, foot.y - 80);
                view.camera.Follow(left, top, zoom);
            }
            auto image = chain->Acquire();
            if (!image)
            {
                if (image.error().code != G::ErrorCode::Timeout) recover(image.error());
                continue;
            }
            if (!drawing) drawing = std::make_unique<Drawing>(device, image->desc.format, pack, level);
            drawing->Paint(edit.Map());
            drawing->Present(*image, *game, view);
            if (active != (input.focused && !view.paused)) hud.Reset();
            active = input.focused && !view.paused;
            hud.Draw(*image);
            const auto result = chain->Present();
            if (!result) { recover(result.error()); continue; }
            if (!o.replay) hud.Presented();
            retries = 0;
            ++presented;
        }
        retire();
        std::cout << presented << " frames, " << game->Count() << " embers, " << game->Hero().deaths << " falls\n";
    }

    void Run(const Options& o)
    {
        const auto level = o.level ? Level::Load(IO::Path(o.level)) :
            Level::LoadScene(o.scene ? IO::Path(o.scene) : o.content.Join("glen.scene.json"));
        Game game(level);
        const auto input = o.replay ? ReadReplay(IO::Path(o.replay)) : Replay{};
        if (o.tick > input.Size()) throw std::runtime_error("Replay ends before requested tick");
        if (!o.device.presentation)
            for (UIntSize i = 0; i < (o.tick ? o.tick : input.Size()); ++i) game.Step(input[i]);
        if (o.headless)
        {
            const auto& hero = game.Hero();
            std::cout << "tick=" << game.Time() << " x=" << hero.foot.x << " y=" << hero.foot.y
                      << " jumps=" << hero.jumps << " embers=" << game.Count() << " falls=" << hero.deaths
                      << " won=" << hero.won << '\n';
            return;
        }
        IO::FileView storage;
        if (!storage.Open(o.content.Join("content.ngap"))) throw std::runtime_error("Cannot open content.ngap");
        const auto pack = Assets::PackView::Open(storage.Data());
        if (!pack) throw std::runtime_error(std::string(pack.error()));
        auto device = Device(o);
        std::cout << "Mosslight | " << device->Info().adapter << '\n';
        if (o.device.presentation) return Play(*device, *pack, level, o, input);
        if (o.verify) return Verify(*device, *pack, level);
        if (o.benchmark) return Benchmark(*device, *pack, o.benchmark);
        Drawing drawing(*device, G::Format::RGBA8, *pack, level);
        if (o.capture) drawing.Capture(game, Shot(game, o), 1024, 576).Save(o.capture);
    }
}

int main(int argc, char** argv)
try
{
    Moss::Run(Moss::Parse(argc, argv));
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << "Mosslight: " << e.what() << '\n';
    return 1;
}
