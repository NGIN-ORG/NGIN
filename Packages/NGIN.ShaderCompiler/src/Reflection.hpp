#pragma once

#include <NGIN/ShaderCompiler/Bundle.hpp>

#include <map>
#include <string>

namespace NGIN::ShaderCompiler
{
    struct Resource
    {
        BindingKind kind;
        std::uint32_t slot;
        std::uint32_t space;
        std::uint32_t count = 1;   ///< Zero denotes a runtime-sized descriptor array.
        std::uint32_t stride = 0;  ///< Structured element size in bytes, or zero when absent.
        bool texture2D = false;    ///< A non-arrayed, single-sample 2D image descriptor.
        std::uint32_t storageFloats = 0;
        auto operator==(const Resource&) const -> bool = default;
    };
    using Resources = std::map<std::string, Resource>;

    [[nodiscard]] auto Reflect(std::string_view listing, Format format) -> Resources;
    [[nodiscard]] auto ColorOutputs(std::string_view listing, Format format) -> std::uint32_t;
    auto VerifyCompatibility(const Resources& spirv, const Resources& dxil) -> void;
}
