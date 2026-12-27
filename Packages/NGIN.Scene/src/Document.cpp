#include <NGIN/Scene/Document.hpp>
#include <NGIN/Containers/FlatHashMap.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <NGIN/Serialization/JSON/JsonWriter.hpp>

#include <charconv>
#include <cmath>
#include <format>

namespace NGIN::Scene
{
    namespace JSON = Serialization::JSON;
    using Text::String;
    using Error = Utilities::Unexpected<String>;

    auto Tint::Valid() const -> bool
    {
        for (auto v : channels) if (!(v >= 0 && v <= 1)) return false;
        return true;
    }

    auto Validate(const Document& document, const Assets::PackView* pack) -> Utilities::Expected<void, String>
    {
        enum class Visit : UInt8 { New, Active, Done };
        struct Node
        {
            UInt64 parent;
            Visit state{};
        };
        Containers::FlatHashMap<UInt64, Node> nodes;
        nodes.Reserve(document.objects.Size());
        for (const auto& object : document.objects)
        {
            if (!object.id) return Error("Object ID must be positive");
            if (!object.tint.Valid()) return Error(std::format("Invalid tint for object {}", object.id).c_str());
            if (nodes.Contains(object.id))
                return Error(std::format("Duplicate object ID {}", object.id).c_str());
            nodes.Insert(object.id, Node{object.parent});
            for (UIntSize i = 0; i < 12; ++i)
                if (!std::isfinite(object.local.Data()[i]))
                    return Error(std::format("Object {} has non-finite local[{}]", object.id, i).c_str());
            if (pack && object.mesh.value && !pack->Mesh(object.mesh))
                return Error(std::format("Object {} requires mesh {} absent from pack", object.id, object.mesh.value).c_str());
        }

        // All insertions precede traversal. Each chain stops at the first finished ancestor.
        Containers::Vector<Node*> path;
        for (const auto& object : document.objects)
        {
            UInt64 child = object.id;
            for (UInt64 id = child; id;)
            {
                auto* node = nodes.GetPtr(id);
                if (!node) return Error(std::format("Object {} has missing parent {}", child, id).c_str());
                if (node->state == Visit::Active)
                    return Error(std::format("Hierarchy cycle at object {}", id).c_str());
                if (node->state == Visit::Done) break;
                path.PushBack(node);
                node->state = Visit::Active;
                child = id;
                id = node->parent;
            }
            for (auto* node : path) node->state = Visit::Done;
            path.Clear();
        }
        return {};
    }

    struct DocumentCodec
    {
        // Keep the original escaped key and value, including any nested editor data.
        static void Preserve(AuthoringData& data, std::string_view bytes, JSON::MemberView member)
        {
            const auto span = member.Span();
            data.m_members += ", ";
            if (member.Key() == "name")
            {
                data.m_name = member.Value().TryString().value_or(std::string_view{});
                data.m_nameOffset = data.m_members.Size();
                data.m_nameLength = span.Length();
            }
            data.m_members.Append(bytes.data() + span.begin, span.Length());
        }

        static auto Extra(const AuthoringData& data) -> const String& { return data.m_members; }
    };

    auto Object::SetName(std::string_view name) -> Utilities::Expected<void, String>
    {
        auto escaped = JSON::Writer::EscapeString(name);
        if (!escaped) return Error(escaped.error().message);
        const auto member = std::format("\"name\": {}", *escaped);
        authoring.m_name = name;
        if (!authoring.m_nameLength)
        {
            authoring.m_members += ", ";
            authoring.m_nameOffset = authoring.m_members.Size();
        }
        authoring.m_members.Replace(authoring.m_nameOffset, authoring.m_nameLength, member);
        authoring.m_nameLength = member.size();
        return {};
    }

    auto Parse(std::string_view bytes) -> Utilities::Expected<Document, String>
    {
        const auto json = JSON::Parse(bytes);
        if (!json)
            return Error(std::format("Scene JSON at byte {}: {}", json.error().location.offset,
                                     json.error().message.CStr()).c_str());
        const auto root = json->Root().TryObject();
        if (!root) return Error("Expected a scene object");
        const auto version = root->Find("version");
        if (!version || version->TryUInt64() != 1) return Error("Expected scene version 1");
        const auto objects = root->Find("objects");
        if (!objects || !objects->IsArray()) return Error("Scene requires an objects array");

        Document result;
        for (const auto member : *root)
        {
            if (member.Key() == "requires") return Error("Scene v1 does not support required extensions");
            if (member.Key() != "version" && member.Key() != "objects")
                DocumentCodec::Preserve(result.authoring, bytes, member);
        }
        const auto array = *objects->TryArray();
        result.objects.Reserve(array.Size());
        for (const auto value : array)
        {
            const auto index = result.objects.Size();
            const auto fields = value.TryObject();
            if (!fields) return Error(std::format("Expected an object at objects[{}]", index).c_str());
            Object object;
            for (const auto member : *fields)
            {
                const auto key = member.Key();
                if (key == "id" || key == "parent" || key == "mesh")
                {
                    const auto id = member.Value().TryUInt64().value_or(0);
                    if (!id) return Error(std::format("Expected a positive ID at objects[{}].{}", index, key).c_str());
                    if (key == "id") object.id = id;
                    else if (key == "parent") object.parent = id;
                    else object.mesh = {id};
                }
                else if (key == "tint")
                {
                    const auto color = member.Value().TryArray();
                    if (!color || color->Size() != 4)
                        return Error(std::format("objects[{}].tint requires RGBA", index).c_str());
                    for (UIntSize i = 0; i < 4; ++i)
                    {
                        const auto value = (*color)[i].TryDouble();
                        if (!value || !(*value >= 0 && *value <= 1))
                            return Error(std::format("objects[{}].tint[{}] must be in [0, 1]", index, i).c_str());
                        object.tint.channels[i] = F32(*value);
                    }
                }
                else if (key == "local")
                {
                    const auto local = member.Value().TryArray();
                    if (!local || local->Size() != 12)
                        return Error(std::format("objects[{}].local requires 12 row-major values", index).c_str());
                    for (UIntSize i = 0; i < 12; ++i)
                    {
                        const auto number = (*local)[i].TryDouble();
                        if (!number)
                            return Error(std::format("Expected a number at objects[{}].local[{}]", index, i).c_str());
                        object.local.Data()[i] = *number;
                    }
                }
                else if (key == "requires") return Error("Object requires an unsupported scene extension");
                else DocumentCodec::Preserve(object.authoring, bytes, member);
            }
            if (!object.id) return Error(std::format("Missing objects[{}].id", index).c_str());
            result.objects.PushBack(std::move(object));
        }
        if (auto valid = Validate(result); !valid) return Error(std::move(valid.error()));
        return result;
    }

    auto Serialize(const Document& document) -> Utilities::Expected<String, String>
    {
        if (auto valid = Validate(document); !valid) return Error(std::move(valid.error()));
        String output("{\n  \"version\": 1,\n  \"objects\": [");
        // Known fields have fixed keys and numeric values. Use shortest round-trip
        // decimals independent of locale, retaining integer IDs at their full width.
        auto number = [&](auto value)
        {
            char buffer[64];
            const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value).ptr;
            output.Append(buffer, end - buffer);
        };
        bool first = true;
        for (const auto& object : document.objects)
        {
            if (!first) output += ',';
            first = false;
            output += "\n    {\"id\": ";
            number(object.id);
            if (object.parent)
            {
                output += ", \"parent\": ";
                number(object.parent);
            }
            if (object.mesh.value)
            {
                output += ", \"mesh\": ";
                number(object.mesh.value);
            }
            if (object.tint != Tint{})
            {
                output += ", \"tint\": [";
                for (UIntSize i = 0; i < 4; ++i)
                {
                    if (i) output += ',';
                    number(object.tint.channels[i]);
                }
                output += ']';
            }
            output += ", \"local\": [";
            for (UIntSize i = 0; i < 12; ++i)
            {
                if (i) output += ',';
                number(object.local.Data()[i]);
            }
            output += ']';
            output += DocumentCodec::Extra(object.authoring);
            output += '}';
        }
        output += "\n  ]";
        output += DocumentCodec::Extra(document.authoring);
        output += "\n}\n";
        // Apply the same parse limits to an expanded edit before publishing it.
        if (auto check = JSON::Parse({output.Data(), output.Size()}); !check) return Error(check.error().message);
        return output;
    }
}
