#include "../src/Drawing.hpp"
#include <NGIN/Editor/Preview.hpp>
#include <NGIN/Platform/Input.hpp>
#include <cstdio>

namespace
{
    using namespace Moss;
    using namespace NGIN::Editor;

    struct Preview
    {
        G::Device& gpu;
        G::Format format;
        std::unique_ptr<Drawing> drawing;
        Game draft{Level{}};
        std::unique_ptr<Game> game;
        std::array<UInt64, 11> revisions{};
        UInt64 tick{}, serial{};
        Screen screen;
        bool jump{}, restart{};

        void Step(PreviewStep& call)
        {
            if (call.begin)
            {
                game = std::make_unique<Game>(Level::FromTiles(call.snapshot, true));
                tick = call.snapshot.tick;
                screen = {};
                jump = restart = false;
            }
            if (!game || call.snapshot.tick < tick || call.snapshot.tick - tick > World::World::MaxCatchUpSteps)
                throw std::runtime_error("Mosslight play timeline changed");
            using K = Platform::Key;
            const auto& input = call.input;
            const int dx = (input.Down(K::Right) || input.Down(K::D)) - (input.Down(K::Left) || input.Down(K::A));
            const bool held = input.Down(K::Space) || input.Down(K::W) || input.Down(K::Up);
            jump |= input.Pressed(K::Space) || input.Pressed(K::W) || input.Pressed(K::Up);
            restart |= input.Pressed(K::R);
            // The game integrates twice per editor world tick, including single-step.
            static_assert(Ticks * World::World::FixedSeconds == 2);
            while (tick < call.snapshot.tick)
            {
                game->Step({dx, jump || held, restart});
                game->Step({dx, held});
                jump = restart = false;
                ++tick;
            }
            const auto foot = game->Hero().foot;
            screen.camera.Follow(std::clamp(screen.camera.x, foot.x - 220, foot.x - 180),
                                 std::clamp(screen.camera.y, foot.y - 167, foot.y - 80), false);
            screen.paused = call.paused;
            screen.muted = true;
            screen.hosted = true;
            call.eye = {(screen.camera.x + 256.f) / Tile - .5f, Rows - (screen.camera.y + 144.f) / Tile, 6};
            call.forward = {0, 0, -1};
            call.fov = 2 * std::atan(9.f / 6);
            call.status = "Mosslight   /   A D move   Space jump   R restart";
            for (auto& item : call.snapshot.objects)
                if (item.mesh.value == 7509)
                    item.current.SetTranslation(Math::Vector3D{double(foot.x) / Tile - .5, Rows - double(foot.y) / Tile, 0});
        }

        void Draw(const PreviewFrame& frame)
        {
            if (!frame.pack || (frame.playing && !game)) throw std::runtime_error("Missing Mosslight scene");
            const auto level = frame.playing ? game->Terrain() : Level::FromTiles(frame.snapshot, false);
            std::array<UInt64, 11> current{};
            for (unsigned i = 0; i < current.size(); ++i)
            {
                const Assets::AssetId id{7400 + i};
                if (i == 0)
                {
                    if (const auto texture = frame.pack->Texture(id)) current[i] = texture->revision;
                }
                else if (const auto mesh = frame.pack->Mesh(id)) current[i] = mesh->revision;
            }
            if (!drawing) drawing = std::make_unique<Drawing>(gpu, format, *frame.pack, level);
            else if (revisions != current) drawing->Load(*frame.pack);
            revisions = current;
            drawing->Paint(level);
            const R::Target target{frame.target, frame.width, frame.height, true};
            const G::Rect viewport{frame.left, frame.top, frame.viewWidth, frame.viewHeight};
            if (frame.playing) drawing->Preview(target, viewport, *game, screen);
            else
            {
                // Tile meshes use the editor brush's bottom-center pivot.
                // Match the editor's orthographic projection and native picking.
                Screen edit{.camera = {0, 0, Width, Height}, .brush = {-1, -1}, .editing = true, .hidden = true,
                            .grid = frame.view == PreviewView::TileGrid};
                drawing->Preview(target, viewport, draft, edit, float((frame.eye[0] + .5) * Tile),
                                 float((Rows - frame.eye[1]) * Tile),
                                 float(frame.viewHeight / (2 * Tile * frame.tanHalfFov)));
            }
            if (frame.diagnostics)
            {
                frame.diagnostics->provider = "Mosslight";
                frame.diagnostics->frame = ++serial;
            }
        }
    };

    auto Guard(auto op) noexcept -> const char*
    {
        try { op(); return nullptr; }
        catch (const std::exception& e)
        {
            thread_local char message[512];
            std::snprintf(message, sizeof(message), "%s", e.what());
            return message;
        }
        catch (...) { return "Unknown Mosslight preview error"; }
    }
}

#if defined(_WIN32)
extern "C" __declspec(dllexport)
#else
extern "C" __attribute__((visibility("default")))
#endif
const NGIN::Editor::PreviewProvider* NGIN_GetPreviewProvider() noexcept
{
    using Provider = NGIN::Editor::PreviewProvider;
    static constexpr Provider provider{
        .version = Provider::Version,
        .create = [](G::Device& gpu, G::Format format, void*& out) noexcept {
            out = nullptr;
            return Guard([&] { out = new Preview{gpu, format}; });
        },
        .draw = [](void* ctx, const PreviewFrame& frame) noexcept {
            return Guard([&] { static_cast<Preview*>(ctx)->Draw(frame); });
        },
        .destroy = [](void* ctx) noexcept {
            auto* preview = static_cast<Preview*>(ctx);
            if (preview && preview->drawing) Guard([&] { preview->drawing->Drain(); });
            delete preview;
        },
        .groundHeight = [](float, float, const NGIN::Scene::Landscape&) noexcept { return 0.f; },
        .play = [](void* ctx, PreviewStep& step) noexcept {
            return Guard([&] { static_cast<Preview*>(ctx)->Step(step); });
        },
        .supportsLocalLandscape = false,
        .stop = [](void* ctx) noexcept { static_cast<Preview*>(ctx)->game.reset(); }};
    return &provider;
}
