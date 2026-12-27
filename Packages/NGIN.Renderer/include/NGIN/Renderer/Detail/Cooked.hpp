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

    [[nodiscard]] auto CreateCooked(Graphics::Device&, Graphics::CommandRecorder&, const Graphics::PipelineDesc&,
                                    const Graphics::Rendering&, const Assets::PackView&, std::span<const Assets::AssetId>)
        -> Graphics::Result<std::unique_ptr<Pipeline>>;
}
