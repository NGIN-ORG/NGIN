#pragma once

#include <NGIN/Graphics/Types.hpp>
#include <NGIN/ShaderCompiler/Bundle.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace NGIN::ShaderCompiler
{
    [[nodiscard]] constexpr auto FormatFor(Graphics::Api api) -> Format
    {
        switch (api)
        {
        case Graphics::Api::Vulkan: return Format::SpirV;
        case Graphics::Api::D3D12: return Format::Dxil;
        case Graphics::Api::OpenGL: return Format::Glsl;
        }
        throw std::invalid_argument("unknown graphics API");
    }

    /// Checks a graphics pipeline's complete binding layout against the selected
    /// offline variants. This optional adapter requires the NGIN.Graphics headers.
    /// Use it at pipeline creation, outside command recording.
    [[nodiscard]] inline auto ValidatePipeline(const Graphics::PipelineDesc& desc, Graphics::Api api,
                                               std::span<const Shader> bundle = Shaders())
        -> Graphics::Result<void>
    {
        using Type = Graphics::BindingType;
        const auto fail = [&](std::string message)
        {
            return std::unexpected(Graphics::Error{Graphics::ErrorCode::InvalidArgument,
                                                  desc.label.empty() ? message : desc.label + ": " + message});
        };
        const bool compute = !desc.compute.empty();
        const bool mesh = !desc.mesh.empty();
        const bool task = !desc.task.empty();
        const bool depthOnly = desc.colorFormat == Graphics::Format::NoColor;
        if (desc.additionalColors.size() >= Graphics::MaxColorAttachments ||
            (!desc.additionalColors.empty() && (compute || depthOnly)) ||
            (desc.depthReadOnly && desc.depth == Graphics::DepthMode::Disabled) ||
            (task && !mesh) || (mesh && !desc.vertex.empty()) || compute == (mesh || !desc.vertex.empty()) ||
            (desc.maskedDepth && !depthOnly) || (compute && (!desc.fragment.empty() || depthOnly)) ||
            (!compute && (desc.fragment.empty() != (depthOnly && !desc.maskedDepth) ||
                          (depthOnly && desc.depth == Graphics::DepthMode::Disabled))))
            return fail("incompatible shader stages and attachment layout");
        if (mesh && api == Graphics::Api::OpenGL) return fail("OpenGL requires an indexed pipeline");
        if (api != Graphics::Api::Vulkan && api != Graphics::Api::D3D12 && api != Graphics::Api::OpenGL)
            return fail("unknown graphics API");

        const auto format = FormatFor(api);
        std::vector<std::uint32_t> slots;
        slots.reserve(desc.bindings.size());
        const auto validate = [&](std::span<const std::byte> code, std::string_view stage) -> Graphics::Result<void>
        {
            const auto shader = std::ranges::find_if(bundle, [&](const Shader& variant)
            {
                return variant.format == format && variant.name.ends_with(stage) &&
                       variant.bytecode.size() == code.size() &&
                       (variant.bytecode.data() == code.data() || std::ranges::equal(variant.bytecode, code));
            });
            if (shader == bundle.end())
                return fail("missing or mismatched " + std::string(stage) + " shader bytecode");
            const auto colorMask = depthOnly ? 0u : (1u << (1 + desc.additionalColors.size())) - 1;
            if (stage == ".ps" && shader->colorOutputs != colorMask)
                return fail("fragment outputs do not match color attachments");
            for (const auto& resource : shader->bindings)
            {
                const auto detail = [&]
                {
                    return std::string(shader->name) + " resource " + std::string(resource.name) +
                           " at slot " + std::to_string(resource.slot);
                };
                if (resource.space != 0 || !resource.count)
                    return fail(detail() + " requires space zero and a fixed count");
                if (std::ranges::find(slots, resource.slot) != slots.end())
                    return fail(detail() + " overlaps another binding");
                slots.push_back(resource.slot);
                const auto layout = std::ranges::find(desc.bindings, resource.slot, &Graphics::BindingLayout::slot);
                if (layout == desc.bindings.end() || layout->stride != resource.stride || layout->count != resource.count)
                    return fail(detail() + " has no matching slot, stride and descriptor count");
                const bool valid =
                    (stage == ".cs" && layout->type == Type::AccelerationStructure &&
                     resource.kind == BindingKind::AccelerationStructure && !resource.stride && resource.count == 1) ||
                    (stage != ".ps" && layout->type == Type::ReadBuffer && resource.kind == BindingKind::ShaderResource &&
                     resource.stride && resource.count == 1) ||
                    (stage == ".cs" && layout->type == Type::WriteBuffer && resource.kind == BindingKind::UnorderedAccess &&
                     resource.stride && resource.count == 1) ||
                    (stage == ".cs" && layout->type == Type::StorageTexture && resource.kind == BindingKind::UnorderedAccess &&
                     resource.texture2D && !resource.stride && resource.count == 1 &&
                     ((resource.storageFloats == 1 && layout->storageFormat == Graphics::Format::R32Float) ||
                      (resource.storageFloats == 4 && layout->storageFormat == Graphics::Format::RGBA32Float))) ||
                    ((stage == ".ps" || stage == ".cs") && layout->type == Type::SampledTexture && resource.kind == BindingKind::ShaderResource &&
                     resource.texture2D && !resource.stride) ||
                    ((stage == ".ps" || stage == ".cs") && layout->type == Type::Sampler && resource.kind == BindingKind::Sampler &&
                     !resource.stride && resource.count == 1);
                if (!valid) return fail(detail() + " has an incompatible type or stage");
            }
            return {};
        };

        if (compute)
        {
            if (auto result = validate(desc.compute, ".cs"); !result) return result;
        }
        else
        {
            if (task)
                if (auto result = validate(desc.task, ".as"); !result) return result;
            if (auto result = mesh ? validate(desc.mesh, ".ms") : validate(desc.vertex, ".vs"); !result)
                return result;
            if (!desc.fragment.empty())
                if (auto result = validate(desc.fragment, ".ps"); !result) return result;
        }
        if (slots.size() != desc.bindings.size())
            return fail("pipeline layout contains unused or duplicate bindings");
        return {};
    }
}
