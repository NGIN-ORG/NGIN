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
        friend struct DocumentCodec;
        Text::String m_members;
    };

    struct Object
    {
        UInt64 id{};
        UInt64 parent{}; // zero denotes a root
        Assets::AssetId mesh{}; // zero denotes a transform-only node
        Math::AffineMatrix3D local{};
        AuthoringData authoring;
    };

    struct Document
    {
        Containers::Vector<Object> objects;
        AuthoringData authoring;
    };

    [[nodiscard]] auto Parse(std::string_view bytes) -> Utilities::Expected<Document, Text::String>;
    [[nodiscard]] auto Validate(const Document& document, const Assets::PackView* pack = nullptr)
        -> Utilities::Expected<void, Text::String>;
    [[nodiscard]] auto Serialize(const Document& document) -> Utilities::Expected<Text::String, Text::String>;
}
