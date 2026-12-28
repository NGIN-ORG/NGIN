#include "../src/Controller.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace
{
    namespace fs = std::filesystem;
    using namespace NGIN;
    using namespace NGIN::Editor;
    using namespace std::chrono_literals;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    // Launch this binary as a CLI fixture to exercise native quoting, pipe
    // observers, exit status, cancellation and ownership without a shell.
    auto Child(int argc, char** argv) -> int
    {
        const std::string_view verb(argv[1]);
        const bool doctor = verb == "doctor";
        const int project = doctor ? 3 : 2;
        Check(argc == (doctor ? 7 : verb == "validate" ? 4 : 8), "Unexpected argument count");
        Check(!doctor || std::string_view(argv[2]) == "build", "Wrong doctor operation");
        Check(std::string_view(argv[project]) == "--project", "Missing project flag");
        Check(fs::path(argv[project+1]) == fs::current_path() / "Grove & Hill.nginproj", "Wrong manifest or cwd");
        if (verb != "validate")
        {
            Check(std::string_view(argv[project+2]) == "--configuration" &&
                  std::string_view(argv[project+3]) == "Release", "Wrong configuration");
            if (!doctor)
                Check(std::string_view(argv[6]) == "--output" && fs::path(argv[7]) == fs::current_path() / "build/player",
                      "Wrong output");
        }
#ifdef _WIN32
        std::size_t length{};
        Check(getenv_s(&length, nullptr, 0, "PATH") == 0 && length > 1, "Developer environment lost");
#else
        Check(std::getenv("PATH") != nullptr, "Developer environment lost");
#endif
        std::cout << "\x1eNGIN {\"kind\":\"NGIN.EditorEvent\",\"event\":\"fixture-start\",\"target\":\"Test\"}\n"
                  << verb << " received\n" << std::flush;
        if (verb == "build")
        {
            for (int i = 0; i < 400; ++i) std::cout << "build " << i << '\n';
            std::cerr << "source.cpp(24) error: diagnostic from compiler\n";
            return 17;
        }
        if (verb == "run") std::this_thread::sleep_for(20s);
        return 0;
    }

    void Wait(ProjectJobs& jobs, std::string& message, bool started = false,
              std::chrono::seconds timeout = 10s)
    {
        const auto limit = std::chrono::steady_clock::now() + timeout;
        while (jobs.Running())
        {
            jobs.Poll(message);
            if (started && std::ranges::contains(jobs.lines, "run received")) return;
            Check(std::chrono::steady_clock::now() < limit, "Timed out waiting for project work");
            std::this_thread::sleep_for(5ms);
        }
    }

    void Test(const fs::path& executable)
    {
        const auto root = fs::current_path() / "job fixture";
        fs::create_directories(root);
        SceneFiles files;
        files.manifest = root / "Grove & Hill.nginproj";
        files.output = root / "build/player";
        files.configuration = "Release";
        std::ofstream(files.manifest) << "<Executable/>";
        std::string message;
        ProjectJobs jobs;
        const auto start = [&](JobAction choice) { jobs.Invoke(UInt64(choice), files, false, message); };
        start(JobAction::Build);
        Check(!jobs.Enabled() && !jobs.Running() && !message.empty(), "Untrusted CLI started");
        jobs.Configure(executable, root);
        jobs.Invoke(UInt64(JobAction::Package), files, true, message);
        Check(!jobs.Running() && message.contains("Save"), "Packaged unsaved changes");
        jobs.Invoke(UInt64(JobAction::Launch), files, true, message);
        Check(!jobs.Running(), "Launched unsaved changes");

        start(JobAction::Validate);
        Wait(jobs, message);
        Check(jobs.state == JobState::Complete && std::ranges::contains(jobs.lines, "validate received") &&
              std::ranges::contains(jobs.lines, "doctor received") &&
              std::ranges::contains(jobs.lines, "fixture start   Test"), "Project validation failed");
        Check(fs::is_regular_file(jobs.log), "No project log");
        const auto previous = jobs.log;
        start(JobAction::Cook);
        Wait(jobs, message);
        Check(jobs.state == JobState::Complete && std::ranges::contains(jobs.lines, "cook received") &&
              jobs.log != previous, "Cook invoked wrong operation or replaced a previous log");
        start(JobAction::Package);
        Wait(jobs, message);
        Check(jobs.state == JobState::Complete && std::ranges::contains(jobs.lines, "publish received"),
              "Package did not invoke publish");
        start(JobAction::Build);
        Wait(jobs, message);
        Check(jobs.state == JobState::Failed && jobs.summary.contains("17") &&
              jobs.diagnostic.contains("source.cpp(24)") && jobs.lines.size() == 300, "Compiler diagnostic lost");
        std::ifstream log(jobs.log);
        const std::string text{std::istreambuf_iterator<char>(log), {}};
        Check(text.contains("build 0\n") || text.contains("build 0\r\n"), "Full log truncated to viewport history");
        jobs.Scroll(500);
        Check(jobs.offset == 299, "Log scroll escaped bounds");
        start(JobAction::Launch);
        Check(jobs.Running(), "Launch blocked editor");
        Wait(jobs, message, true);
        Check(jobs.Running(), "Missing streaming launch output");
        start(JobAction::Package);
        Check(jobs.action == JobAction::Launch && message.contains("running"), "Concurrent CLI operation accepted");
        start(JobAction::Stop);
        Wait(jobs, message);
        Check(jobs.state == JobState::Canceled, "Player was not canceled");

        files.output = root.parent_path();
        start(JobAction::Build);
        Wait(jobs, message);
        Check(jobs.state == JobState::Failed && jobs.diagnostic.contains("outside"), "Escaping output accepted");
        files.output = root / "build/player";
        files.configuration = "--other";
        start(JobAction::Build);
        Wait(jobs, message);
        Check(jobs.state == JobState::Failed && jobs.diagnostic.contains("configuration"), "Option injection accepted");

        files.configuration = "Release";
        const auto at = std::chrono::steady_clock::now();
        {
            ProjectJobs closing;
            closing.Configure(executable, root);
            closing.Invoke(UInt64(JobAction::Launch), files, false, message);
            Wait(closing, message, true);
            Check(closing.Running(), "No running child at shutdown");
        }
        Check(std::chrono::steady_clock::now() - at < 10s, "Shutdown did not stop the child");
    }

    // Optional manual integration with an actual trusted checkout. Use the
    // same product snapshot resolution and command path as the Projects tab.
    void Smoke(const fs::path& cli, const fs::path& root, const fs::path& workspace, const fs::path& product,
               bool publish)
    {
        const auto read = [](const fs::path& path) {
            std::ifstream input(path);
            Check(input.good(), "Cannot read editor snapshot");
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        const auto projects = ReadWorkspace(read(workspace));
        const auto snapshot = read(product);
        const auto& target = ResolveProduct(projects, snapshot);
        const auto files = ResolveScene(target, snapshot);
        Containers::Vector<Source> sources;
        sources.PushBack({target.name.CStr(), files, target.pipeline});
        Controller app(std::move(sources));
        auto& jobs = app.jobs;
        jobs.Configure(cli, root);
        app.Invoke(Action::Show, UInt64(Panel::Projects));
        const auto click = [&](JobAction choice) {
            for (const auto& c : app.controls)
            {
                if (c.action != Action::ProjectJob || !c.enabled || c.id != UInt64(choice)) continue;
                const auto& b = c.box;
                Platform::InputFrame input;
                input.focused = true;
                input.MoveTo(float(b.x + b.width / 2), float(b.y + b.height / 2));
                input.Set(Platform::Key::MouseLeft, true);
                input.Set(Platform::Key::MouseLeft, false);
                app.Update(input, 1. / 60);
                return;
            }
            throw std::runtime_error("Missing control for " + std::string(JobTitle(choice)));
        };
        click(JobAction::Open);
        for (auto action : {JobAction::Validate, JobAction::Cook, JobAction::Build, JobAction::Package})
        {
            if (!publish && action == JobAction::Build) break;
            click(action);
            Check(jobs.Running() && jobs.page == JobPage::Log, "Project control did not start background work");
            Wait(jobs, app.message, false, 600s);
            std::cout << app.message << " · " << jobs.log << '\n';
            Check(jobs.state == JobState::Complete, jobs.diagnostic.c_str());
            app.Reflow();
            click(JobAction::Back);
        }
        click(JobAction::Back);
        Check(jobs.page == JobPage::Projects && !app.Document().Dirty(), "Project actions modified the scene");
        Check(fs::is_regular_file(files.pack), "Cook did not produce the staged pack");
    }
}

int main(int argc, char** argv)
try
{
    if (argc == 6 && (std::string_view(argv[1]) == "--smoke" || std::string_view(argv[1]) == "--publish-smoke"))
        Smoke(argv[2], argv[3], argv[4], argv[5], std::string_view(argv[1]) == "--publish-smoke");
    else if (argc > 1) return Child(argc, argv);
    else Test(fs::canonical(argv[0]));
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
