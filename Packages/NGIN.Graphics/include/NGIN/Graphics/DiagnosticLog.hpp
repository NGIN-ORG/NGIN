#pragma once

// Opt-in for applications linking NGIN.Log. Neither the device nor its backends
// depend on this recorder. Supply operational labels only, never raw arguments.
#include <NGIN/Graphics/Types.hpp>
#include <NGIN/Log/Sinks/RotatingFileSink.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>

namespace NGIN::Graphics
{
    class DiagnosticLog
    {
    public:
        using Level = Log::LogLevel;

        static auto Current() -> DiagnosticLog&
        {
            static DiagnosticLog log;
            return log;
        }

        static void Validation(bool error, std::string_view message) noexcept
        {
            try { Current().Record("graphics", error ? Level::Error : Level::Warn, message); }
            catch (...) {} // Never unwind into a driver.
        }

        void Device(const DeviceInfo& info)
        {
            std::scoped_lock lock(m_mutex);
            m_backend = info.api == Api::D3D12 ? "D3D12" : info.api == Api::Vulkan ? "Vulkan" : "OpenGL";
            m_adapter = Safe(info.adapter);
            m_driver = Safe(info.driver);
        }

        // Hash contents once at startup. Never write the executable or scene path.
        static auto FileId(const std::filesystem::path& path) -> std::string
        {
            std::ifstream input(path, std::ios::binary);
            if (!input) return "unknown";
            std::array<char, 32768> block;
            std::uint64_t id = 14695981039346656037ull;
            while (input)
            {
                input.read(block.data(), block.size());
                for (std::streamsize i = 0; i < input.gcount(); ++i)
                    id = (id ^ static_cast<unsigned char>(block[i])) * 1099511628211ull;
            }
            return input.bad() ? "unknown" : std::format("{:016x}", id);
        }

        void Configure(const std::filesystem::path& binary, const std::filesystem::path& scene, std::string_view flags)
        {
            auto build = FileId(binary), content = FileId(scene);
            std::scoped_lock lock(m_mutex);
            m_build = build;
            m_scene = content;
            m_flags = Safe(flags);
        }

        void Scene(const std::filesystem::path& path)
        {
            auto id = FileId(path);
            std::scoped_lock lock(m_mutex);
            m_scene = std::move(id);
            m_frames.clear();
        }

        void Record(std::string_view subsystem, Level level, std::string_view message)
        {
            auto tag = Safe(subsystem), body = Safe(message);
            std::scoped_lock lock(m_mutex);
            const auto time = Now();
            // Validation often alternates the same two warnings every draw.
            // Retain distinct failures and limit synchronous file writes during a burst.
            std::uint64_t count = 1;
            const auto begin = m_events.end() - std::min<std::size_t>(16, m_events.size());
            const auto match = std::find_if(begin, m_events.end(), [&](const Event& e) {
                return time - e.time <= 2'000'000'000ull && e.tag == tag && e.body == body && e.level == level;
            });
            if (match != m_events.end())
            {
                count = match->count + 1;
                m_events.erase(match);
            }
            if (m_sink && std::has_single_bit(count))
            {
                const auto line = count == 1 ? body : std::format("{} ({} occurrences)", body, count);
                m_sink->Write({.timestampEpochNanoseconds = time, .level = level, .loggerName = tag,
                               .message = line, .source = {}});
            }
            if (m_events.size() == 256) m_events.pop_front();
            m_events.push_back({time, level, std::move(tag), std::move(body), count});
        }

        void Frame(std::array<double, 3> eye, std::array<double, 3> forward, unsigned width, unsigned height, double ms)
        {
            if (!(ms > 0) || !std::isfinite(ms)) return;
            for (auto v : {eye, forward})
                for (double c : v) if (!std::isfinite(c)) return;
            std::scoped_lock lock(m_mutex);
            if (m_frames.size() == 120) m_frames.pop_front();
            m_frames.push_back({Now(), eye, forward, width, height, ms});
        }

        auto Events(Level minimum = Level::Info, std::string_view subsystem = {}) const -> std::string
        {
            std::scoped_lock lock(m_mutex);
            return EventList(minimum, subsystem);
        }

        auto Report() const -> std::string
        {
            std::scoped_lock lock(m_mutex);
            auto text = std::format(R"({{"version":1,"backend":"{}","adapter":"{}","driver":"{}","build":"{}","scene":"{}","flags":"{}","events":{},"frames":[)",
                m_backend, m_adapter, m_driver, m_build, m_scene, m_flags, EventList(Level::Trace, {}));
            for (auto& f : m_frames)
            {
                if (&f != &m_frames.front()) text += ',';
                text += std::format(R"({{"ns":{},"ms":{:.4f},"hitch":{},"size":[{},{}],"eye":[{},{},{}],"forward":[{},{},{}]}})",
                    f.time, f.ms, f.ms > 1000.0 / 30, f.width, f.height,
                    f.eye[0], f.eye[1], f.eye[2], f.forward[0], f.forward[1], f.forward[2]);
            }
            return text + "]}";
        }

        static auto ExportOnExit() -> bool { return Environment("NGIN_REPORT_ON_EXIT") == "1"; }

        auto Export() const noexcept -> bool
        {
            try
            {
                const auto dir = Environment("NGIN_REPORT_DIR");
                const auto path = std::filesystem::path(dir.empty() ? "." : dir) / std::format("ngin-issue-{}.json", Now());
                const auto report = Report();
                std::ofstream output(path, std::ios::noreplace);
                output << report << '\n';
                output.close();
                return output.good();
            }
            catch (...) { return false; }
        }

        DiagnosticLog()
        {
            if (const auto dir = Environment("NGIN_LOG_DIR"); !dir.empty())
            {
                const auto path = std::filesystem::path(dir) / "ngin.log";
                m_sink = std::make_unique<Log::RotatingFileSink>(Log::RotatingFileSinkOptions{
                    .path = path.string(), .autoFlush = true, .maxFileBytes = 1u << 20, .maxFiles = 3});
                if (!m_sink->IsOpen()) Record("log", Level::Warn, "Could not open rotating log");
            }
        }

    private:
        struct Event
        {
            std::uint64_t time;
            Level level;
            std::string tag, body;
            std::uint64_t count = 1;
        };
        struct Sample
        {
            std::uint64_t time;
            std::array<double, 3> eye, forward;
            unsigned width, height;
            double ms;
        };

        static auto Environment(const char* key) -> std::string
        {
#ifdef _MSC_VER
            char* raw{};
            std::size_t length{};
            if (_dupenv_s(&raw, &length, key) || !raw) return {};
            std::unique_ptr<char, decltype(&std::free)> value(raw, std::free);
            return value.get();
#else
            const auto* value = std::getenv(key);
            return value ? value : "";
#endif
        }

        static auto Now() -> std::uint64_t
        {
            using namespace std::chrono;
            return duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count();
        }

        static auto Safe(std::string_view text) -> std::string
        {
            if (text.find_first_of("/\\@") != text.npos) return "[redacted]";
            std::string lower(text);
            for (char& c : lower) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            for (auto key : {"password", "passwd", "secret", "token", "bearer", "authorization", "cookie",
                             "key=", "api-key", "api_key", "apikey", "credential", "ghp_", "github_pat_", "sk-"})
                if (lower.contains(key)) return "[redacted]";
            std::string result(text.substr(0, 512));
            for (char& c : result) if (c < 32 || c > 126 || c == '"') c = ' ';
            return result;
        }

        auto EventList(Level minimum, std::string_view subsystem) const -> std::string
        {
            std::string text = "[";
            for (auto& e : m_events)
            {
                if (e.level < minimum || (!subsystem.empty() && e.tag != subsystem)) continue;
                if (text.size() > 1) text += ',';
                text += std::format(R"({{"ns":{},"level":"{}","subsystem":"{}","message":"{}","count":{}}})",
                    e.time, Log::ToString(e.level), e.tag, e.body, e.count);
            }
            return text + ']';
        }

        mutable std::mutex m_mutex;
        std::deque<Event> m_events;
        std::deque<Sample> m_frames;
        std::unique_ptr<Log::RotatingFileSink> m_sink;
        std::string m_backend, m_adapter, m_driver, m_build, m_scene, m_flags;
    };
}
