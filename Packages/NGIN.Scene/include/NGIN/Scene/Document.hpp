#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Math/AffineMatrix.hpp>
#include <NGIN/Text/String.hpp>

namespace NGIN::Scene
{
    // Opaque optional JSON members follow their owner through edits and copies.
    class AuthoringData
    {
    public:
        [[nodiscard]] auto Name() const noexcept -> std::string_view { return m_name.View(); }

    private:
        friend struct DocumentCodec;
        friend struct Object;
        Text::String m_members;
        Text::String m_name;
        UIntSize m_nameOffset{}, m_nameLength{};
    };

    struct Object
    {
        UInt64 id{};
        UInt64 parent{}; // zero denotes a root
        Assets::AssetId mesh{}; // zero denotes a transform-only node
        Math::AffineMatrix3D local{};
        AuthoringData authoring;

        [[nodiscard]] auto Name() const noexcept -> std::string_view { return authoring.Name(); }
        [[nodiscard]] auto SetName(std::string_view name) -> Utilities::Expected<void, Text::String>;
    };

    struct Document
    {
        Containers::Vector<Object> objects;
        AuthoringData authoring;

        [[nodiscard]] auto Name() const noexcept -> std::string_view { return authoring.Name(); }
    };

    [[nodiscard]] auto Parse(std::string_view bytes) -> Utilities::Expected<Document, Text::String>;
    [[nodiscard]] auto Validate(const Document& document, const Assets::PackView* pack = nullptr)
        -> Utilities::Expected<void, Text::String>;
    [[nodiscard]] auto Serialize(const Document& document) -> Utilities::Expected<Text::String, Text::String>;
}
