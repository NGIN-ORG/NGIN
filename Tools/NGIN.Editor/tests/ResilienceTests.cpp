#include "../src/Controller.hpp"
#include "../src/ProcessMemory.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace NGIN::Editor;
    namespace fs = std::filesystem;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Read(const fs::path& path) -> std::string
    {
        std::ifstream in(path, std::ios::binary);
        Check(in.good(), "Cannot read test file");
        return {std::istreambuf_iterator<char>(in), {}};
    }

    auto Sources(const fs::path& scene, const fs::path& pack, Pipeline pipeline) -> Containers::Vector<Source>
    {
        Source source{"Draft", {scene, pack}, pipeline};
        source.files.manifest = "project.nginproj";
        source.files.output = "test-output";
        Containers::Vector<Source> projects;
        projects.PushBack(std::move(source));
        return projects;
    }

    void Restart(const fs::path& scene, const fs::path& pack)
    {
        const auto first = scene.parent_path() / "draft.recovered-1.scene.json";
        const auto copy = scene.parent_path() / "draft.recovered-2.scene.json";
        const auto backup = scene.parent_path() / ".draft.scene.json.ngin-recovery";
        const auto original = Read(first), bytes = Read(backup);
        Check(Read(scene) == original && !fs::exists(copy), "Original or collision changed before opt-in");
        Controller app(Sources(scene, pack, Pipeline::ThreeD));
        Check(!app.Prompt(), "Recovery enabled in a bounded or offscreen host");
        app.EnableRecovery();
        Check(app.Recovering() && !app.RecoveryConflict() && app.Snapshot().objects.Size() == 1, "Draft auto-loaded");
        Platform::InputFrame input;
        input.focused = true;
        input.Set(Platform::Key::Escape, true);
        app.Update(input, 0);
        Check(!app.Prompt() && Read(backup) == bytes && !fs::exists(copy), "Declining recovery altered files");
        app.Invoke(Action::Duplicate);
        Check(Read(backup) == bytes, "Skipped recovery overwritten by new edits");
        app.Invoke(Action::Reload);
        app.Invoke(Action::Discard);
        Check(app.Recovering() && Read(backup) == bytes, "Discarding new changes removed prior draft");
        const auto open = std::ranges::find(app.controls, Action::OpenCopy, &Control::action);
        Check(open != app.controls.end() && open->enabled, "No recovery control");
        input = {};
        input.focused = true;
        input.MoveTo(float(open->box.x + 10), float(open->box.y + 10));
        input.Set(Platform::Key::MouseLeft, true);
        app.Update(input, 0);
        Check(app.active == 1 && app.sources[1].files.scene == copy && app.sources[1].files.manifest.empty() &&
              app.sources[1].files.output.empty() && app.Snapshot().objects.Size() == 2 &&
              !app.Document().Dirty() && !fs::exists(backup), "Did not open a separate recovered copy");
        app.Invoke(Action::Duplicate);
        app.Invoke(Action::Save);
        Check(!app.Document().Dirty() && Read(scene) == original && Read(first) == original &&
              Read(copy) != original, "Saving recovered work overwrote the source or a prior recovery");
        app.Invoke(Action::Project, 0);
        app.Invoke(Action::Duplicate);
        const auto latest = Read(backup);
        const auto external = R"({"version":1,"objects":[{"id":9,"mesh":102}]})";
        std::ofstream(scene) << external;
        app.Invoke(Action::Save);
        Check(app.Document().Dirty() && Read(scene) == external && Read(backup) == latest,
              "Concurrent save lost an external edit or recovery");
        Controller conflict(Sources(scene, pack, Pipeline::ThreeD));
        conflict.EnableRecovery();
        Check(conflict.Recovering() && conflict.RecoveryConflict() && conflict.Document().Find(9),
              "Changed original did not show a conflict");
        conflict.Invoke(Action::ForgetDraft);
        Check(!conflict.Prompt() && !fs::exists(backup) && Read(scene) == external, "Discard affected original");
        conflict.Invoke(Action::Duplicate);
        conflict.Invoke(Action::Close);
        conflict.Invoke(Action::Discard);
        Check(conflict.quit && !fs::exists(backup), "Ordinary discard left a stale draft");
    }

    void PlayStress(Controller& app)
    {
        app.Invoke(Action::Duplicate);
        const auto edited = app.Snapshot();
        Check(edited.objects.Size() == 513 && app.Document().Dirty(), "Play fixture missing");
        const auto id = app.Document().Selected();
        Platform::InputFrame input;
        input.focused = true;
        input.Set(Platform::Key::Right, true);
        const auto cycle = [&] {
            app.Invoke(Action::Play);
            for (int i = 0; i < 4; ++i) app.Update(input, World::World::FixedSeconds);
            Check(app.Playing() && app.Snapshot().tick == 4 && app.Snapshot().objects[512].current !=
                  edited.objects[512].current, "Play failed to move the selected object");
            app.Invoke(Action::Play);
            Check(!app.Playing() && app.Snapshot() == edited && app.Document().Dirty() &&
                  app.Document().Selected() == id, "Play leaked state into the edit world");
        };
        for (int i = 0; i < 8; ++i) cycle();
        const auto baseline = PrivateBytes();
        auto peak = baseline, final = baseline;
        for (int i = 0; i < 100; ++i)
        {
            cycle();
            final = PrivateBytes();
            peak = std::max(peak, final);
        }
        std::cout << (app.camera.orthographic ? "2D" : "3D") << " 100 play/stop cycles, 513 instances";
#ifdef _WIN32
        std::cout << ", post-stop private bytes baseline " << baseline << ", peak " << peak
                  << ", final " << final;
        Check(peak - baseline <= 8 * 1024 * 1024, "Private bytes grew over 8 MiB after warm-up");
#endif
        std::cout << '\n';
        app.Invoke(Action::Undo);
        Check(!app.Document().Dirty() && !app.Document().CanUndo(), "Play appended undo history");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 4 && fs::path(argv[3]).filename() == "draft.scene.json", "Expected an isolated fixture");
    const std::string_view mode(argv[1]);
    if (mode == "restart") Restart(argv[3], argv[2]);
    else
    {
        Controller app(Sources(argv[3], argv[2], mode == "play-101" ? Pipeline::TwoD : Pipeline::ThreeD));
        if (mode == "interrupt")
        {
            app.EnableRecovery();
            app.Invoke(Action::Duplicate);
            Check(app.Document().Dirty() && app.message.empty(), "Checkpoint failed");
            std::_Exit(77); // No window-close event or object destructors.
        }
        PlayStress(app);
    }
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
