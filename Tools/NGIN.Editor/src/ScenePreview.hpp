#pragma once

#include "Display.hpp"
#include <NGIN/Editor/Preview.hpp>
#include <NGIN/IO/DynamicLibrary.hpp>
#include <optional>

namespace NGIN::Editor
{
    using PreviewModule = std::optional<IO::DynamicLibrary>;

    [[nodiscard]] auto LoadPreviewModule(const Options&) -> PreviewModule;

    // One session follows the Scene tab, including moves between native
    // windows. The provider can retain device objects but never owns the UI.
    class ScenePreview
    {
    public:
        ScenePreview(const PreviewModule&, Controller&, Graphics::Device&, const Options&);
        ~ScenePreview();
        ScenePreview(const ScenePreview&) = delete;
        auto operator=(const ScenePreview&) -> ScenePreview& = delete;

        void Update(F64 seconds);
        [[nodiscard]] auto Draw(const Graphics::AcquiredImage&) -> bool;
        [[nodiscard]] auto SourceIndex() const -> UIntSize { return m_source; }
        void Disable();

    private:
        void Release();
        auto Failed(const char* reason) -> bool;

        Controller& m_app;
        Graphics::Device& m_device;
        const PreviewProvider* m_provider{};
        std::filesystem::path m_module;
        UIntSize m_source{};
        void* m_context{};
        Graphics::Format m_format{};
        F64 m_seconds{}, m_tick{};
        std::optional<Scene::RenderProfile> m_saved;
        std::optional<UInt64> m_revision;
        bool m_strict{}, m_running{};
    };
}
