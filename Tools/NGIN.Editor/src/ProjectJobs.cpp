#include "ProjectJobs.hpp"

#include <NGIN/IO/Process.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <NGIN/Text/Unicode/Utf8.hpp>

#include <algorithm>
#include <chrono>
#include <deque>
#include <format>
#include <fstream>
#include <mutex>
#include <thread>

namespace NGIN::Editor
{
    namespace
    {
        namespace fs = std::filesystem;
        constexpr UIntSize History = 300;
        constexpr UIntSize MaxLine = 2048;

        auto Bytes(const fs::path& path) -> std::string
        {
            const auto utf8 = path.generic_u8string();
            return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
        }

        auto Inside(const fs::path& root, const fs::path& path) -> bool
        {
            const auto relative = path.lexically_relative(root);
            return !relative.empty() && relative != "." && *relative.begin() != "..";
        }

        auto Verb(JobAction action) -> std::string
        {
            switch (action)
            {
            case JobAction::Validate: return "validate";
            case JobAction::Cook: return "cook";
            case JobAction::Build: return "build";
            case JobAction::Launch: return "run";
            case JobAction::Package: return "publish";
            default: throw std::invalid_argument("Unknown project operation");
            }
        }

        auto Event(std::string_view line) -> std::string
        {
            if (!line.starts_with("\x1eNGIN ")) return {};
            const auto doc = Serialization::JSON::Parse(line.substr(6));
            if (!doc) return {};
            const auto object = doc->Root().TryObject();
            if (!object) return {};
            const auto kind = object->Find("kind"), event = object->Find("event");
            if (!kind || kind->TryString() != "NGIN.EditorEvent" || !event || !event->TryString()) return {};
            std::string text(*event->TryString());
            std::ranges::replace(text, '-', ' ');
            if (const auto target = object->Find("target"); target && target->TryString())
                text += "   " + std::string(*target->TryString());
            return text;
        }

        struct Request
        {
            fs::path cli, root, manifest, output, log;
            std::string configuration;
            JobAction action;
        };
    }

    auto JobTitle(JobAction action) -> std::string_view
    {
        switch (action)
        {
        case JobAction::Validate: return "Validate";
        case JobAction::Cook: return "Cook";
        case JobAction::Build: return "Build";
        case JobAction::Launch: return "Launch";
        case JobAction::Package: return "Package";
        case JobAction::Stop: return "Stop";
        case JobAction::Open: return "Project tools";
        case JobAction::Back: return "Back";
        case JobAction::Output: return "Output";
        case JobAction::Earlier: return "Earlier";
        case JobAction::Later: return "Later";
        case JobAction::Tail: return "Latest";
        }
        return {};
    }

    struct ProjectJobs::Work
    {
        std::mutex mutex;
        std::deque<std::string> pending;
        std::string result, problem;
        JobState state{JobState::Running};
        // Only the worker touches the stream and incomplete lines. Keep each
        // channel separate so interleaved stdout/stderr cannot split a line.
        std::ofstream file;
        std::string partial[2], failure;
        std::jthread worker;

        explicit Work(Request request)
            : worker([this, job = std::move(request)](std::stop_token token) { Run(job, token); }) {}

        void Emit(std::string line, bool error = false)
        {
            if (line.empty()) return;
            if (auto event = Event(line); !event.empty()) line = std::move(event);
            // A compiler can write local-encoding paths or binary fragments.
            // Keep the original in the log and give the text renderer UTF-8.
            for (UIntSize i = 0; i < line.size();)
            {
                const auto decoded = Text::Unicode::DecodeUtf8(line, i);
                if (decoded.error != Text::Unicode::EncodingError::None) line[i++] = '?';
                else
                {
                    if (static_cast<unsigned char>(line[i]) < 32) line[i] = ' ';
                    i += decoded.unitsConsumed;
                }
            }
            if (line.contains("error:") || line.contains("FAIL") || line.contains("Error"))
            {
                if (failure.empty() || !failure.contains("error:")) failure = line;
            }
            else if (error && failure.empty()) failure = line;
            const std::lock_guard lock(mutex);
            if (pending.size() >= History) pending.pop_front();
            pending.push_back(std::move(line));
        }

        void Observe(std::string_view bytes, bool error)
        {
            file.write(bytes.data(), std::streamsize(bytes.size()));
            file.flush();
            auto& line = partial[error];
            for (const auto c : bytes)
            {
                if (c == '\r' || c == '\n' || line.size() >= MaxLine)
                {
                    Emit(std::move(line), error);
                    line.clear();
                }
                if (c != '\r' && c != '\n') line += c;
            }
        }

        void Finish(JobState terminal, std::string status, std::string reason = {})
        {
            if (file.is_open())
            {
                file << '\n' << status << '\n';
                file.close();
            }
            const std::lock_guard lock(mutex);
            state = terminal;
            result = std::move(status);
            problem = std::move(reason);
        }

        auto Execute(const Request& job, std::stop_token token, std::vector<std::string> args) -> bool
        {
            if (token.stop_requested())
            {
                Finish(JobState::Canceled, "Canceled");
                return false;
            }
            std::string command = "ngin";
            for (const auto& arg : args) command += arg.contains(' ') ? " \"" + arg + "\"" : " " + arg;
            file << command << '\n';
            Emit(command);

            IO::ProcessOptions options;
            options.executable = IO::Path(Bytes(job.cli));
            options.workingDirectory = IO::Path(Bytes(job.root));
            options.arguments = std::move(args);
            options.standardInput.mode = IO::ProcessStreamMode::Discard;
            options.standardOutput.mode = options.standardError.mode = IO::ProcessStreamMode::Capture;
            options.standardOutputObserver = [this](std::string_view bytes) { Observe(bytes, false); };
            options.standardErrorObserver = [this](std::string_view bytes) { Observe(bytes, true); };
            options.maximumOutputBytes = 32 * 1024 * 1024;
            options.cancellationProbe = [token] { return token.stop_requested(); };
            options.isolateProcessTree = true;

            auto exit = IO::RunProcess(std::move(options));
            Observe("\n", false);
            Observe("\n", true);
            if (!exit) throw std::runtime_error(exit.error().message.CStr());
            if (exit->canceled) Finish(JobState::Canceled, "Canceled");
            else if (exit->outputLimitExceeded) Finish(JobState::Failed, "Output exceeded 32 MiB");
            else if (exit->terminationSignal)
                Finish(JobState::Failed, std::format("Terminated by signal {}", *exit->terminationSignal), failure);
            else if (exit->exitCode)
                Finish(JobState::Failed, std::format("Failed · exit {}", exit->exitCode), failure);
            else if (!file) Finish(JobState::Failed, "Could not write project log");
            else return true;
            return false;
        }

        void Run(const Request& job, std::stop_token token)
        try
        {
            // Snapshot paths supply data, never a program or an argument list.
            const auto project = fs::canonical(job.manifest);
            const auto output = fs::weakly_canonical(job.output);
            const auto logs = fs::weakly_canonical(job.log.parent_path());
            if (!Inside(job.root, project) || project.extension() != ".nginproj" || !fs::is_regular_file(project) ||
                !Inside(job.root, output) || Inside(output, project) || !Inside(job.root, logs) ||
                job.configuration.empty() || job.configuration.starts_with('-') ||
                job.configuration.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") !=
                    std::string::npos)
                throw std::runtime_error("Invalid project configuration or paths outside the trusted workspace");

            fs::create_directories(logs);
            file.open(job.log, std::ios::out | std::ios::binary | std::ios::noreplace);
            if (!file) throw std::runtime_error("Cannot create project log at " + Bytes(job.log));
            const auto path = Bytes(project);
            if (job.action == JobAction::Validate)
            {
                if (!Execute(job, token, {"validate", "--project", path})) return;
                if (!Execute(job, token, {"doctor", "build", "--project", path, "--configuration", job.configuration}))
                    return;
            }
            else if (!Execute(job, token, {Verb(job.action), "--project", path, "--configuration", job.configuration,
                                           "--output", Bytes(output)})) return;
            Finish(JobState::Complete, "Complete");
        }
        catch (const std::exception& e)
        {
            Emit(e.what());
            Finish(JobState::Failed, "Failed", e.what());
        }
    };

    ProjectJobs::ProjectJobs() = default;
    ProjectJobs::~ProjectJobs() = default;

    void ProjectJobs::Configure(fs::path cli, fs::path root)
    {
        if (Running() || !cli.is_absolute() || !root.is_absolute() || !fs::is_regular_file(cli) || !fs::is_directory(root))
            throw std::runtime_error("--project-tools requires an absolute trusted CLI executable and workspace directory");
        m_cli = fs::canonical(cli);
        m_root = fs::canonical(root);
    }

    void ProjectJobs::Scroll(int rows)
    {
        offset = UIntSize(std::clamp(int(offset) + rows, 0, std::max(0, int(lines.size()) - 1)));
    }

    void ProjectJobs::Invoke(UInt64 id, const SceneFiles& files, bool dirty, std::string& message)
    {
        const auto choice = JobAction(id);
        switch (choice)
        {
        case JobAction::Open: page = Running() ? JobPage::Log : JobPage::Actions; return;
        case JobAction::Back: page = page == JobPage::Log ? JobPage::Actions : JobPage::Projects; return;
        case JobAction::Output: page = JobPage::Log; return;
        case JobAction::Earlier: Scroll(4); return;
        case JobAction::Later: Scroll(-4); return;
        case JobAction::Tail: offset = 0; return;
        case JobAction::Stop:
            if (Running())
            {
                state = JobState::Stopping;
                summary = "Stopping";
                m_work->worker.request_stop();
            }
            return;
        default: break;
        }
        if (choice > JobAction::Package) return;
        if (!Enabled() || !files.manifest.is_absolute() || !files.output.is_absolute())
        {
            message = "Project actions need a trusted workspace product";
            return;
        }
        if (Running()) { message = "A project task is still running"; return; }
        if (dirty && (choice == JobAction::Launch || choice == JobAction::Package))
        {
            message = "Save your scene before launching or packaging";
            return;
        }
        try
        {
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            const auto file = m_root / "build/editor/logs" / std::format("{}-{}.log", Verb(choice), stamp);
            m_work = std::make_unique<Work>(Request{m_cli, m_root, files.manifest, files.output, file,
                                                     files.configuration.CStr(), choice});
            project = Bytes(files.manifest.stem());
            log = file;
            action = choice;
            state = JobState::Running;
            ++serial;
            page = JobPage::Log;
            summary = "Running";
            lines.clear();
            diagnostic.clear();
            message.clear();
            offset = 0;
        }
        catch (const std::exception& e) { message = e.what(); }
    }

    void ProjectJobs::Poll(std::string& message)
    {
        if (!m_work) return;
        std::deque<std::string> latest;
        {
            const std::lock_guard lock(m_work->mutex);
            latest.swap(m_work->pending);
            if (m_work->state != JobState::Running)
            {
                state = m_work->state;
                summary = std::move(m_work->result);
                diagnostic = std::move(m_work->problem);
            }
        }
        if (offset) offset += latest.size();
        for (auto& line : latest) lines.push_back(std::move(line));
        if (lines.size() > History) lines.erase(lines.begin(), lines.end() - History);
        Scroll(0);
        if (!Running())
        {
            m_work.reset();
            if (message.empty())
            {
                message = std::format("{} · {} · {}", project, JobTitle(action), summary);
                if (!diagnostic.empty()) message += " · " + diagnostic;
            }
        }
    }
}
