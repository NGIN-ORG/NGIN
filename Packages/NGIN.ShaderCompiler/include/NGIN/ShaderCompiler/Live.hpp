#pragma once

#include <NGIN/ShaderCompiler/Bundle.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace NGIN::ShaderCompiler
{
    struct Revision
    {
        std::uint64_t number{};
        std::shared_ptr<const Shader> shader;
        std::string diagnostic;
    };

    /// Compile one trusted absolute stage path on a worker thread. Monitor its
    /// last successful transitive includes for edits. Destruction joins the worker.
    class Live
    {
    public:
        Live(std::filesystem::path source, Format format);
        ~Live();

        /// Coalesce requests and suppress results of superseded builds.
        void Reload();

        /// Consume the newest completed build without waiting for the compiler.
        /// Pin the previous shader until the candidate pipeline is accepted.
        [[nodiscard]] auto Poll() -> std::optional<Revision>;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
