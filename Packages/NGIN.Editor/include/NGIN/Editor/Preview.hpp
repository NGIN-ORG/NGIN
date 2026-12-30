#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Scene/Document.hpp>
#include <NGIN/World/World.hpp>
#include <NGIN/Editor/PreviewQuery.hpp>
#include <cstdint>
#include <span>

namespace NGIN::Editor
{
    // Private to a single toolchain and checkout. Providers and the editor
    // must use the same C++ ABI and package revisions. No ownership of host
    // objects crosses the module boundary. Snapshot spans expire after draw.
    struct PreviewFrame
    {
        Graphics::Texture target;
        unsigned width, height; // Whole target, ColorAttachment on entry and exit.
        unsigned left, top, viewWidth, viewHeight; // View in physical pixels.
        const World::Snapshot& snapshot;
        const Scene::Landscape& landscape;
        std::array<double,3> eye, forward;
        double tanHalfFov, seconds; // In 2D the first value is the orthographic half-height in world units.
        PreviewView view{};
        PreviewDiagnostics* diagnostics{}; // Optional output for this draw only.
        const Assets::PackView* pack{};
        const std::filesystem::path* module{}; // Trusted host selection, borrowed for this call
        PreviewWeather weather{};
        bool streamed{};
        bool secondView{};
        std::array<double,3> secondEye{};
        PreviewLighting lighting{}; // Independent of the tile inspection overlay.
        Scene::PostProcessing postProcessing{};
        bool freezeExposure{};
        unsigned postDebug{}; // 0 off, 1 histogram, 2 false color, 3 calibration
        std::span<const Scene::Light> lights{};
        std::span<const Scene::Object> objects{}; // Includes authored transform-only nodes.
        PreviewRendering rendering{};
        bool playing{};
        const Scene::Document* document{}; // Borrowed for this draw only.
        bool editing{}; // Transient edit, defer expensive geometry uploads to commit.
    };

    struct PreviewProvider
    {
        static constexpr std::uint32_t Version = 16;
        std::uint32_t version;
        // A null return means success. Error strings are borrowed until the
        // next call. The module must stay loaded through destroy.
        const char* (*create)(Graphics::Device&, Graphics::Format, void*& context) noexcept;
        const char* (*draw)(void* context, const PreviewFrame&) noexcept;
        void (*destroy)(void* context) noexcept;
        float (*groundHeight)(float x, float z, const Scene::Landscape&) noexcept;
        // Inspect the last completed draw. Return false to fall back to the
        // cooked mesh, true for a definitive answer (including an empty hit).
        PreviewPick pick{};
        PreviewPlay play{};
        bool supportsWeather{};
        // Optional streamed world within this provider. The project selects its
        // own document, ground query and half-extents in world XZ metres.
        const char* streamAnnotation{}; // Boolean project annotation on the document.
        float (*streamGround)(float x, float z, const Scene::Landscape&) noexcept{};
        std::array<float,2> streamExtent{};
        bool supportsStreamLighting{};
        bool supportsLocalLandscape{true};
        bool supportsSunViews{};
        bool supportsPostProcessing{};
        bool supportsSurfaceGI{}; // Switch between indirect bounce and direct-only.
        bool supportsLights{};
        bool supportsRendering{}; // Independent surface/probe and sampling controls.
        PreviewRendering defaults{};
        PreviewWeather weather{};
        // Only a trusted, already loaded module may select an alternate
        // immutable provider for its own document. No external library lookup.
        const PreviewProvider* (*select)(const Scene::Document&){};
        PreviewStop stop{}; // Also called after a failed begin.
        unsigned indirectMask{PreviewBit(PreviewIndirect::Surface) | PreviewBit(PreviewIndirect::Probes)};
        // A procedural world may require one stationary terrain mesh at the origin.
        std::uint64_t originMesh{};
    };
    using GetPreviewProvider = const PreviewProvider* (*)() noexcept;
    inline constexpr char PreviewEntry[] = "NGIN_GetPreviewProvider";
}
