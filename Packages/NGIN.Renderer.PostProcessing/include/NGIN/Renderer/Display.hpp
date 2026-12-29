#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Scene/PostProcessing.hpp>
#include <array>
#include <filesystem>
#include <memory>
#include <string_view>

namespace NGIN::Renderer
{
    enum class PostView : unsigned { Scene, Histogram, FalseColor, Calibration };

    struct DisplaySettings
    {
        Scene::PostProcessing post{};
        PostView view{};
        bool freeze{};
        float elapsed{1.f / 60};
        bool cut{};

        // Shared player controls. Returns false if the option belongs to the caller.
        auto Option(std::string_view flag, std::string_view value) -> bool;
    };

    [[nodiscard]] auto ToneName(Scene::ToneMapper tone) -> std::string_view;

    struct DisplayBindings
    {
        Graphics::Buffer parameters;
        Graphics::Texture lut, meter, bloom;
        static constexpr std::array layout{
            Graphics::BindingLayout{5, Graphics::BindingType::ReadBuffer, 48},
            Graphics::BindingLayout{6, Graphics::BindingType::SampledTexture},
            Graphics::BindingLayout{7, Graphics::BindingType::SampledTexture},
            Graphics::BindingLayout{8, Graphics::BindingType::SampledTexture}};
    };

    // One instance per camera. Record after temporal resolve and before the
    // display pass. The caller waits for the specified frame slot before reuse.
    class Display
    {
      public:
        explicit Display(Graphics::Device& device);
        ~Display();
        void SetDirectory(std::filesystem::path directory);
        auto Prepare(Graphics::CommandRecorder& cmd, Graphics::Texture hdr, unsigned width, unsigned height,
                     const DisplaySettings& settings, float baseExposure, unsigned slot) -> DisplayBindings;

      private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
