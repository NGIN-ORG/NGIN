#pragma once

#include "Workspace.hpp"

#include <memory>
#include <string>
#include <vector>

namespace NGIN::Editor
{
    enum class JobAction : UInt64 { Validate, Cook, Build, Launch, Package, Stop, Open, Back, Output, Earlier, Later, Tail };
    enum class JobPage { Projects, Actions, Log };
    enum class JobState { Idle, Running, Stopping, Canceled, Failed, Complete };
    [[nodiscard]] auto JobTitle(JobAction action) -> std::string_view;

    class ProjectJobs
    {
    public:
        ProjectJobs();
        ~ProjectJobs();
        ProjectJobs(const ProjectJobs&) = delete;
        auto operator=(const ProjectJobs&) -> ProjectJobs& = delete;

        void Configure(std::filesystem::path cli, std::filesystem::path root);
        void Invoke(UInt64 id, const SceneFiles& files, bool dirty, std::string& message);
        void Poll(std::string& message);
        void Scroll(int rows);

        [[nodiscard]] auto Enabled() const -> bool { return !m_cli.empty(); }
        [[nodiscard]] auto Running() const -> bool { return state == JobState::Running || state == JobState::Stopping; }

        JobPage page{};
        UInt64 serial{};
        JobState state{};
        JobAction action{};
        std::string project, summary, diagnostic;
        std::filesystem::path log;
        std::vector<std::string> lines;
        UIntSize offset{};

    private:
        struct Work;
        std::unique_ptr<Work> m_work;
        std::filesystem::path m_cli, m_root;
    };
}
