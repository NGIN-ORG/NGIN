#pragma once
#include <NGIN/Graphics/DiagnosticLog.hpp>

#include "Display.hpp"

#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <NGIN/ShaderCompiler/Live.hpp>

#include <chrono>
#include <iostream>
#include <thread>
#include <utility>

namespace NGIN::Editor
{
    // One watcher follows the scene viewport across all native windows.
    class LiveLighting
    {
    public:
        LiveLighting(const Options& options, Graphics::Device& device)
            : m_device(device), m_windowed(options.device.presentation)
        {
            if (options.shaderPath.empty()) return;
            m_live.emplace(options.shaderPath, ShaderCompiler::FormatFor(device.Info().api));
            // Captures must not race the initial compile. The interactive path
            // always starts with the embedded shader and never waits on DXC.
            if (m_windowed) return;
            using namespace std::chrono_literals;
            const auto deadline = std::chrono::steady_clock::now() + 30s;
            while (!(m_candidate = m_live->Poll()))
            {
                if (std::chrono::steady_clock::now() >= deadline)
                    throw std::runtime_error("Timed out waiting for the initial shader build");
                std::this_thread::sleep_for(10ms);
            }
        }

        void Update(Controller& app)
        {
            if (std::exchange(app.reloadShaders, false))
            {
                if (!m_live)
                {
                    app.message = "Launch with --shader-path to enable live 3D lighting";
                    return;
                }
                m_candidate.reset();
                m_live->Reload();
                app.message = "Compiling 3D lighting";
            }
            if (m_live && m_windowed)
                if (auto latest = m_live->Poll()) m_candidate = std::move(latest);
            if (m_candidate && !m_candidate->shader)
            {
                Reject(app, m_candidate->diagnostic);
                m_candidate.reset();
            }
        }

        [[nodiscard]] auto Pending() const -> bool { return m_candidate.has_value(); }
        [[nodiscard]] auto Active() const -> const std::shared_ptr<const ShaderCompiler::Shader>& { return m_active; }

        auto TryInstall(Controller& app, Graphics::Format format, std::span<const Assets::AssetId> meshes)
            -> std::unique_ptr<Renderer::Pipeline>
        {
            auto revision = std::exchange(m_candidate, std::nullopt);
            // A rejected upload may already contain partial copies. Discard
            // its entire recorder independently of UI and scene commands.
            auto uploads = m_device.Record();
            if (!uploads) return Reject(app, uploads.error().message);
            auto candidate = Renderer::Create3DWithFragment(m_device, *uploads, format, app.Scene().pack, meshes,
                                                            *revision->shader);
            if (!candidate) return Reject(app, candidate.error().message);
            auto commands = uploads->Close();
            if (!commands) return Reject(app, commands.error().message);
            auto point = m_device.Submit(std::move(*commands));
            if (!point) return Reject(app, point.error().message);
            m_active = std::move(revision->shader);
            std::cout << "Installed shader " << m_active->name << " revision " << revision->number << '\n';
            if (m_windowed) app.message = "Updated 3D lighting · " + std::string(m_active->name);
            return std::move(*candidate);
        }

    private:
        auto Reject(Controller& app, const std::string& diagnostic) -> std::unique_ptr<Renderer::Pipeline>
        {
            std::cerr << "Shader rejected. Keeping previous lighting. " << diagnostic << '\n';
            auto where = diagnostic.find("error:");
            if (where == std::string::npos) where = 0;
            const auto message = diagnostic.substr(where, diagnostic.find_first_of("\r\n", where) - where);
            Graphics::DiagnosticLog::Current().Record("shader", Log::LogLevel::Error, message);
            if (m_windowed)
            {
                app.message = "Shader rejected · " + message;
            }
            return {};
        }

        Graphics::Device& m_device;
        bool m_windowed;
        std::optional<ShaderCompiler::Live> m_live;
        std::optional<ShaderCompiler::Revision> m_candidate;
        std::shared_ptr<const ShaderCompiler::Shader> m_active;
    };
}
