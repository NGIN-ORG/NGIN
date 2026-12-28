#pragma once

#include <NGIN/Renderer/Pipeline.hpp>

namespace NGIN::Renderer::Detail
{
    // Cooked v1 XYZ UV vertices, matrix palette, RGBA8 texture and sampler.
    inline constexpr Graphics::BindingLayout CookedBindings[] = {
        {0, Graphics::BindingType::ReadBuffer, 5 * sizeof(F32)},
        {1, Graphics::BindingType::ReadBuffer, sizeof(Math::Matrix4F)},
        {2, Graphics::BindingType::SampledTexture},
        {3, Graphics::BindingType::Sampler}};

    struct Surface
    {
        Assets::MaterialParameters parameters;
        UInt32 shading, hasNormal, hasOrm, reserved;
    };
    static_assert(sizeof(Surface) == 64);

    inline constexpr Graphics::BindingLayout SurfaceBindings[] = {
        CookedBindings[0], CookedBindings[1], CookedBindings[2], CookedBindings[3],
        {4, Graphics::BindingType::ReadBuffer, sizeof(Surface)},
        {5, Graphics::BindingType::SampledTexture},
        {6, Graphics::BindingType::SampledTexture}};

    [[nodiscard]] auto CreateCooked(Graphics::Device&, Graphics::CommandRecorder&, const Graphics::PipelineDesc&,
                                    const Graphics::Rendering&, const Assets::PackView&, std::span<const Assets::AssetId>,
                                    bool surface = false)
        -> Graphics::Result<std::unique_ptr<Pipeline>>;
}
