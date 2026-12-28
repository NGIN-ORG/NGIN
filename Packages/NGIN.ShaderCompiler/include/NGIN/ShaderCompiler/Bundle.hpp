#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace NGIN::ShaderCompiler
{
    /// Artifact format of an offline shader variant.
    enum class Format { SpirV, Dxil, Glsl };

    /// Register classes are distinct in DXIL and share a namespace in SPIR-V.
    enum class BindingKind { ConstantBuffer, ShaderResource, UnorderedAccess, Sampler, AccelerationStructure };

    /// A reflected binding in the backend's own register or descriptor space.
    struct Binding
    {
        std::string_view name;
        BindingKind kind;
        std::uint32_t slot;
        std::uint32_t space;
        std::uint32_t count = 1;   ///< Zero denotes a runtime-sized descriptor array.
        std::uint32_t stride = 0;  ///< Structured element size in bytes, or zero when absent.
        bool texture2D = false;    ///< A non-arrayed, single-sample 2D image descriptor.
        std::uint32_t storageFloats = 0; ///< Components of a typed RWTexture2D of 32-bit floats.
    };

    /// Borrowed artifact. GLSL bytecode is source text with an explicit length.
    /// The generated translation unit or a live revision owns the storage.
    struct Shader
    {
        std::string_view name;
        Format format;
        std::span<const std::byte> bytecode;
        std::span<const Binding> bindings;
        std::uint64_t buildFingerprint;
        std::uint32_t colorOutputs = 0; ///< Bit i denotes a fragment output at location i.
    };

    /// Returns every variant built for this product. Safe to share across threads.
    [[nodiscard]] auto Shaders() noexcept -> std::span<const Shader>;

    /// Find a shader by filename without its final .hlsl suffix, e.g. "Scene.vs".
    /// A missing variant returns an empty span.
    [[nodiscard]] inline auto FindShader(std::string_view name, Format format,
                                         std::span<const Shader> bundle = Shaders()) noexcept
        -> std::span<const std::byte>
    {
        for (const auto& shader : bundle)
            if (shader.name == name && shader.format == format)
                return shader.bytecode;
        return {};
    }
}
