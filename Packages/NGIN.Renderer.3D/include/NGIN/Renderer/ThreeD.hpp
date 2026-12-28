#pragma once

#include <NGIN/Renderer/Pipeline.hpp>

namespace NGIN::ShaderCompiler { struct Shader; }

namespace NGIN::Renderer
{
    /// Lit textured meshes with reversed-Z depth testing and ordered opacity coverage.
    /// Submit uploads on the graphics queue before the first graph. Discard on failure.
    [[nodiscard]] auto Create3D(Graphics::Device&, Graphics::CommandRecorder& uploads, Graphics::Format,
                                const Assets::PackView&, std::span<const Assets::AssetId> meshes)
        -> Graphics::Result<std::unique_ptr<Pipeline>>;

    /// Replace the lighting stage with a compiled shader for this device's API.
    /// See shaders/ThreeD.hlsli for the vertex outputs. Bind the albedo and sampler
    /// at t2 and s3. Adding normal and ORM descriptors at t5 and t6 selects
    /// Surface.vs. This validates resource bindings before creating the pipeline.
    [[nodiscard]] auto Create3DWithFragment(Graphics::Device&, Graphics::CommandRecorder& uploads, Graphics::Format,
                                            const Assets::PackView&, std::span<const Assets::AssetId> meshes,
                                            const ShaderCompiler::Shader& fragment)
        -> Graphics::Result<std::unique_ptr<Pipeline>>;
}
