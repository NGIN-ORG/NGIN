#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Scene/Landscape.hpp>
#include <NGIN/Scene/Light.hpp>
#include <NGIN/Scene/PostProcessing.hpp>
#include <NGIN/Scene/SurfaceQuality.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Math/AffineMatrix.hpp>
#include <NGIN/Text/String.hpp>
#include <array>
#include <optional>
#include <string>

namespace NGIN::Scene
{
    // Opaque optional JSON members follow their owner through edits and copies.
    class AuthoringData
    {
    public:
        [[nodiscard]] auto Name() const noexcept -> std::string_view { return m_name.View(); }

        [[nodiscard]] auto Annotation(std::string_view key) const -> std::string_view;

    private:
        friend struct DocumentCodec;
        friend struct Object;
        friend struct Document;
        auto Replace(std::string_view key, std::string_view json) -> Utilities::Expected<void, Text::String>;
        Text::String m_members;
        Text::String m_name;
        UIntSize m_nameOffset{}, m_nameLength{};
    };

    // Linear color multiplier and unassociated opacity in [0, 1].
    struct Tint
    {
        std::array<F32, 4> channels{1, 1, 1, 1};
        auto operator==(const Tint&) const -> bool = default;
        [[nodiscard]] auto Valid() const -> bool;
    };

    struct Object
    {
        UInt64 id{};
        UInt64 parent{}; // zero denotes a root
        Assets::AssetId mesh{}; // zero denotes a transform-only node
        Math::AffineMatrix3D local{};
        AuthoringData authoring;
        Tint tint{};

        [[nodiscard]] auto Name() const noexcept -> std::string_view { return authoring.Name(); }
        [[nodiscard]] auto SetName(std::string_view name) -> Utilities::Expected<void, Text::String>;
        /// Raw JSON for an optional authoring member. Empty means absent. Borrows this object.
        [[nodiscard]] auto Annotation(std::string_view key) const -> std::string_view;
        /// Supply one valid JSON value, or an empty view to remove the annotation.
        [[nodiscard]] auto SetAnnotation(std::string_view key, std::string_view json)
            -> Utilities::Expected<void, Text::String>;
    };

    // Optional stable technique IDs. Device compatibility is decided by the selected provider.
    struct RenderProfile
    {
        std::string indirect, aa;
        bool fixedResolution{};
        unsigned shadowSize{1024}, shadowBudget{MaxLights};
        SurfaceQuality surface{};
        [[nodiscard]] auto ValidSurface() const -> bool
        {
            return surface.Valid() && (surface.model == SurfaceModel::Default || indirect == "surface");
        }
        [[nodiscard]] auto ValidShadows() const -> bool
        {
            return (shadowSize == 512 || shadowSize == 1024 || shadowSize == 2048) && shadowBudget <= MaxLights;
        }
        auto operator==(const RenderProfile&) const -> bool = default;
    };

    struct Document
    {
        Containers::Vector<Object> objects;
        AuthoringData authoring;
        Landscape landscape;
        PostProcessing postProcessing;
        Containers::Vector<Light> lights;

        [[nodiscard]] auto Rendering() const -> std::optional<RenderProfile>;
        [[nodiscard]] auto SetRendering(const std::optional<RenderProfile>& settings)
            -> Utilities::Expected<void, Text::String>;

        [[nodiscard]] auto Name() const noexcept -> std::string_view { return authoring.Name(); }
    };

    [[nodiscard]] auto Parse(std::string_view bytes) -> Utilities::Expected<Document, Text::String>;
    [[nodiscard]] auto ParseWorld(std::string_view bytes) -> Utilities::Expected<DirectedWorld, Text::String>;
    [[nodiscard]] auto SerializeWorld(const DirectedWorld& world) -> Utilities::Expected<Text::String, Text::String>;
    [[nodiscard]] auto Validate(const Document& document, const Assets::PackView* pack = nullptr)
        -> Utilities::Expected<void, Text::String>;
    [[nodiscard]] auto Serialize(const Document& document) -> Utilities::Expected<Text::String, Text::String>;
    [[nodiscard]] auto SerializePostProcessing(const PostProcessing& settings)
        -> Utilities::Expected<Text::String, Text::String>;
}
