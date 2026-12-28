#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/World/World.hpp>
#include <array>
#include <cstdint>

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
        double tanHalfFov, seconds;
    };

    struct PreviewProvider
    {
        static constexpr std::uint32_t Version = 1;
        std::uint32_t version;
        // A null return means success. Error strings are borrowed until the
        // next call. The module must stay loaded through destroy.
        const char* (*create)(Graphics::Device&, Graphics::Format, void*& context) noexcept;
        const char* (*draw)(void* context, const PreviewFrame&) noexcept;
        void (*destroy)(void* context) noexcept;
        float (*groundHeight)(float x, float z, const Scene::Landscape&) noexcept;
    };
    using GetPreviewProvider = const PreviewProvider* (*)() noexcept;
    inline constexpr char PreviewEntry[] = "NGIN_GetPreviewProvider";
}
