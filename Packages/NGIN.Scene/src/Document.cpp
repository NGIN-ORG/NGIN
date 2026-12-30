#include <NGIN/Scene/Document.hpp>
#include <NGIN/Scene/LightFields.hpp>
#include <NGIN/Scene/PostProcessingFields.hpp>
#include <NGIN/Containers/FlatHashMap.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <NGIN/Serialization/JSON/JsonWriter.hpp>

#include <algorithm>
#include <bitset>
#include <charconv>
#include <cmath>
#include <format>
#include <type_traits>

namespace NGIN::Scene
{
    namespace JSON = Serialization::JSON;
    using Text::String;
    using Error = Utilities::Unexpected<String>;
}

#include "WorldCodec.inl"

namespace NGIN::Scene
{
    auto Light::Valid() const -> bool
    {
        const auto coordinate = [](float v) { return std::abs(v) <= 1e6f; };
        const auto channel = [](float v) { return v >= 0 && v <= 16; };
        return id && id <= 65535 && circuit <= 65535 &&
               std::ranges::all_of(position, coordinate) && std::ranges::all_of(color, channel) &&
               std::ranges::all_of(direction, coordinate) &&
               std::hypot(direction[0], direction[1], direction[2]) > 1e-6f &&
               intensity >= 0 && intensity <= 65504 && range >= .001f && range <= 65504 &&
               radius >= 0 && radius <= range && inner >= 0 && inner < outer && outer < 90;
    }

    auto ValidLights(std::span<const Light> lights) -> bool
    {
        if (lights.empty()) return true;
        if (lights.size() > MaxLights) return false;
        std::bitset<65536> seen;
        for (const auto& light : lights)
        {
            if (!light.Valid() || seen[light.id]) return false;
            seen.set(light.id);
        }
        return true;
    }

    auto ReadLight(const JSON::ObjectView& fields, Light& light) -> bool
    {
        if (!fields.Find("id")) return false;
        auto next = light;
        for (const auto member : fields)
        {
            const auto key = member.Key();
            if (key == "id" || key == "circuit")
            {
                const auto n = member.Value().TryUInt64();
                if (!n || *n > 65535) return false;
                (key == "id" ? next.id : next.circuit) = unsigned(*n);
            }
            else if (key == "position" || key == "color" || key == "direction")
            {
                const auto values = member.Value().TryArray();
                if (!values || values->Size() != 3) return false;
                auto& vector = key == "position" ? next.position : key == "color" ? next.color : next.direction;
                unsigned i = 0;
                for (const auto entry : *values)
                {
                    const auto n = entry.TryDouble();
                    if (!n || !(key == "color" ? *n >= 0 && *n <= 16 : std::abs(*n) <= 1e6)) return false;
                    vector[i++] = float(*n);
                }
            }
            else if (key == "spot" || key == "enabled" || key == "shadow")
            {
                const auto value = member.Value().TryBool();
                if (!value) return false;
                (key == "spot" ? next.spot : key == "enabled" ? next.enabled : next.shadow) = *value;
            }
            else
            {
                const auto n = member.Value().TryDouble();
                if (!n || !(*n >= 0 && *n <= 65504)) return false;
                if (key == "intensity") next.intensity = float(*n);
                else if (key == "range" && *n >= .001) next.range = float(*n);
                else if (key == "radius") next.radius = float(*n);
                else if (key == "inner") next.inner = float(*n);
                else if (key == "outer") next.outer = float(*n);
                else return false;
            }
        }
        if (!next.Valid()) return false;
        light = next;
        return true;
    }

    auto SerializeLight(const Light& light) -> std::string
    {
        return std::format(
            R"({{"id":{},"circuit":{},"enabled":{},"spot":{},"shadow":{},)"
            R"("position":[{},{},{}],"color":[{},{},{}],"direction":[{},{},{}],)"
            R"("intensity":{},"range":{},"radius":{},"inner":{},"outer":{}}})",
            light.id, light.circuit, light.enabled, light.spot, light.shadow,
            light.position[0], light.position[1], light.position[2],
            light.color[0], light.color[1], light.color[2],
            light.direction[0], light.direction[1], light.direction[2],
            light.intensity, light.range, light.radius, light.inner, light.outer);
    }

    auto Tint::Valid() const -> bool
    {
        for (auto v : channels) if (!(v >= 0 && v <= 1)) return false;
        return true;
    }

    auto Validate(const Document& document, const Assets::PackView* pack) -> Utilities::Expected<void, String>
    {
        if (!document.landscape.Valid())
        {
            if (const auto problem = document.landscape.world.Diagnostic(); !problem.empty())
                return Error(String(problem));
            return Error("Invalid landscape, tree, landmark, wind or camera track");
        }
        if (!document.postProcessing.Valid()) return Error("Invalid post-processing settings");
        if (!ValidLights({document.lights.data(), document.lights.Size()}))
            return Error("Expected up to 512 valid lights with unique IDs");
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

        for (const auto& protection : document.landscape.world.protections)
            if (protection.fixed && !nodes.Contains(protection.id))
                return Error("Protected scene object is missing");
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

    namespace
    {
        constexpr std::array<std::string_view,5> Biomes{"natural","meadow","spruce","birch","autumn"};
        constexpr std::array<std::string_view,3> Species{"spruce","birch","maple"};

        auto ReadPostProcessing(JSON::ValueView value, PostProcessing& out) -> bool
        {
            const auto group = value.TryObject();
            if (!group) return false;
            for (const auto member : *group)
            {
                const auto key = member.Key();
                if (key == "tone")
                {
                    const auto tone = std::ranges::find(ToneNames, member.Value().TryString().value_or(std::string_view{}));
                    if (tone == ToneNames.end()) return false;
                    out.tone = ToneMapper(tone - ToneNames.begin());
                }
                else if (key == "automatic" || key == "centerWeighted")
                {
                    const auto flag = member.Value().TryBool();
                    if (!flag) return false;
                    (key == "automatic" ? out.automatic : out.centerWeighted) = *flag;
                }
                else
                {
                    const auto field = std::ranges::find(PostFields, key, &PostField::key);
                    const auto number = member.Value().TryDouble();
                    if (field == PostFields.end() || !number || !(*number >= field->low && *number <= field->high))
                        return false;
                    out.*(field->member) = float(*number);
                }
            }
            return out.Valid();
        }

        auto ReadLandscape(JSON::ValueView value, Landscape& out, bool directed) -> bool
        {
            const auto group = value.TryObject();
            if (!group) return false;
            const auto number = [](JSON::ValueView value, F32& field) {
                const auto n = value.TryDouble();
                if (!n || !std::isfinite(*n) || std::abs(*n) > 1e6) return false;
                field = F32(*n);
                return true;
            };
            const auto field = [&](const JSON::ObjectView& row, std::string_view key, F32& result) {
                const auto v = row.Find(key);
                return v && number(*v, result);
            };
            for (const auto member : *group)
            {
                if (member.Key() == "world")
                {
                    if (!directed || !ReadWorld(member.Value(), out.world)) return false;
                    continue;
                }
                if (member.Key() == "wind")
                {
                    if (!number(member.Value(), out.wind)) return false;
                    continue;
                }
                const auto array = member.Value().TryArray();
                if (!array || array->Size() > 4096) return false;
                if (member.Key() == "strokes")
                {
                    for (auto v : *array)
                    {
                        const auto row = v.TryObject();
                        Stroke s;
                        if (!row || row->Size() != (row->Find("biome") ? 7 : 6) ||
                            !field(*row, "x", s.x) || !field(*row, "z", s.z) ||
                            !field(*row, "radius", s.radius) || !field(*row, "raise", s.raise) ||
                            !field(*row, "cover", s.cover)) return false;
                        const auto exclude = row->Find("exclude");
                        if (!exclude || !exclude->TryBool()) return false;
                        s.exclude = *exclude->TryBool();
                        if (const auto biome = row->Find("biome"))
                        {
                            const auto b = std::ranges::find(Biomes, biome->TryString().value_or(std::string_view{}));
                            if (b == Biomes.end()) return false;
                            s.biome = Biome(b - Biomes.begin());
                        }
                        out.strokes.PushBack(s);
                    }
                }
                else if (member.Key() == "trees")
                {
                    for (auto v : *array)
                    {
                        const auto row = v.TryObject();
                        TreePlacement t;
                        if (!row || row->Size() != (directed && row->Find("appearance") ? 6 : 5) ||
                            !field(*row, "x", t.x) || !field(*row, "z", t.z) ||
                            !field(*row, "scale", t.scale)) return false;
                        if (const auto appearance = row->Find("appearance"))
                        {
                            const auto key = appearance->TryUInt64();
                            if (!directed || !key || *key > UINT32_MAX) return false;
                            t.appearance = UInt32(*key);
                        }
                        const auto id = row->Find("id"), species = row->Find("species");
                        if (!id || !id->TryUInt64() || !species) return false;
                        const auto s = std::ranges::find(Species, species->TryString().value_or(std::string_view{}));
                        if (s == Species.end()) return false;
                        t.id = *id->TryUInt64();
                        t.species = Tree(s - Species.begin());
                        out.trees.PushBack(t);
                    }
                }
                else if (member.Key() == "camera")
                {
                    for (auto v : *array)
                    {
                        const auto row = v.TryObject();
                        CameraKey k;
                        if (!row || row->Size() != 7 || !field(*row, "x", k.x) || !field(*row, "y", k.y) ||
                            !field(*row, "z", k.z) || !field(*row, "yaw", k.yaw) ||
                            !field(*row, "pitch", k.pitch) || !field(*row, "fov", k.fov)) return false;
                        const auto tick = row->Find("tick");
                        if (!tick || !tick->TryUInt64()) return false;
                        k.tick = *tick->TryUInt64();
                        out.camera.PushBack(k);
                    }
                }
                else return false;
            }
            return true; // Validate once after reading the containing document.
        }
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

    auto Object::Annotation(std::string_view key) const -> std::string_view
    {
        return authoring.Annotation(key);
    }

    auto AuthoringData::Annotation(std::string_view key) const -> std::string_view
    {
        const auto members = m_members.View();
        if (key == "name" || members.size() <= m_nameLength + 2) return {};
        // The extra members begin with ", ". Replace the comma with the opening
        // brace so source spans in the temporary object also index the original.
        const auto bytes = std::format("{{{}}}", members.substr(1));
        const auto data = JSON::Parse(bytes);
        if (!data) return {};
        const auto member = data->Root().TryObject()->Find(key);
        if (!member) return {};
        const auto span = member->Span();
        return members.substr(span.begin, span.Length());
    }

    auto Object::SetAnnotation(std::string_view key, std::string_view json) -> Utilities::Expected<void, String>
    {
        if (key.empty() || key == "name" || key == "id" || key == "parent" || key == "mesh" ||
            key == "tint" || key == "local" || key == "requires")
            return Error("Reserved object key");
        return authoring.Replace(key, json);
    }

    auto AuthoringData::Replace(std::string_view key, std::string_view json) -> Utilities::Expected<void, String>
    {
        const auto escaped = JSON::Writer::EscapeString(key);
        if (!escaped) return Error(escaped.error().message);
        const auto members = m_members.View();
        const auto bytes = members.empty() ? std::string("{}") : std::format("{{{}}}", members.substr(1));
        const auto parsed = JSON::Parse(bytes);
        if (!parsed) return Error(parsed.error().message);
        AuthoringData next;
        const auto object = *parsed->Root().TryObject();
        for (const auto member : object)
            if (member.Key() != key) DocumentCodec::Preserve(next, bytes, member);
        if (!json.empty())
        {
            const auto value = JSON::Parse(json);
            if (!value) return Error(value.error().message);
            const auto item = std::format("{{{}:{}}}", *escaped, json);
            const auto entry = JSON::Parse(item);
            if (!entry) return Error(entry.error().message);
            const auto fields = *entry->Root().TryObject();
            for (const auto member : fields) DocumentCodec::Preserve(next, item, member);
        }
        *this = std::move(next);
        return {};
    }

    namespace
    {
        auto ValidTechnique(std::string_view name) -> bool
        {
            return !name.empty() && name.size() <= 64 &&
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") ==
                    std::string_view::npos;
        }
    }

    auto Document::Rendering() const -> std::optional<RenderProfile>
    {
        const auto bytes = authoring.Annotation("renderProfile");
        if (bytes.empty()) return {};
        const auto parsed = JSON::Parse(bytes);
        if (!parsed) return {};
        const auto obj = parsed->Root().TryObject();
        if (!obj) return {};
        const auto quality = obj->Find("surface");
        const auto fields = obj->Size() - unsigned(bool(quality));
        if (fields != 2 && fields != 5) return {};
        auto read = [&](std::string_view key) {
            const auto v = obj->Find(key);
            return v ? std::string(v->TryString().value_or(std::string_view{})) : std::string{};
        };
        RenderProfile profile{read("indirect"), read("aa")};
        if (quality)
        {
            const auto surface = quality->TryObject();
            if (!surface) return {};
            const auto number = [&](std::string_view name) {
                const auto v = surface->Find(name);
                const auto n = v ? v->TryUInt64().value_or(0) : 0;
                return n > UINT32_MAX ? 0u : unsigned(n);
            };
            const auto word = [&](std::string_view name) {
                const auto v = surface->Find(name);
                return v ? v->TryString().value_or(std::string_view{}) : std::string_view{};
            };
            auto& q = profile.surface;
            if (word("model") == "patches" && surface->Size() == 5)
            {
                q.model = SurfaceModel::Patches;
                const auto filter = word("filter");
                if (filter == "original") q.filter = SurfaceFilter::Original;
                else if (filter == "spatial") q.filter = SurfaceFilter::Spatial;
                else if (filter != "stable") return {};
                q.rays = number("rays");
                q.history = number("history");
                const auto accumulation = word("accumulation");
                if (accumulation != "live" && accumulation != "settle") return {};
                q.settle = accumulation == "settle";
            }
            else if (word("model") == "atlas" && surface->Size() == 3)
            {
                q.model = SurfaceModel::Atlas;
                q.batches = number("batches");
                q.slices = number("slices");
            }
            else return {};
            if (!profile.ValidSurface()) return {};
        }
        if (fields == 5)
        {
            const auto size = obj->Find("shadowSize"), budget = obj->Find("shadowBudget");
            const auto policy = read("shadowPolicy");
            if (!size || !budget || (policy != "coverage" && policy != "resolution")) return {};
            profile.fixedResolution = policy == "resolution";
            const auto n = size->TryUInt64().value_or(UINT64_MAX), b = budget->TryUInt64().value_or(UINT64_MAX);
            if (n > 2048 || b > MaxLights) return {};
            profile.shadowSize = unsigned(n);
            profile.shadowBudget = unsigned(b);
            if (!profile.ValidShadows()) return {};
        }
        if (!ValidTechnique(profile.indirect) || !ValidTechnique(profile.aa)) return {};
        return profile;
    }

    auto Document::SetRendering(const std::optional<RenderProfile>& profile) -> Utilities::Expected<void, String>
    {
        if (!profile) return authoring.Replace("renderProfile", {});
        if (!profile->ValidSurface()) return Error("Invalid surface GI settings");
        if (!profile->ValidShadows() || !ValidTechnique(profile->indirect) || !ValidTechnique(profile->aa))
            return Error("Invalid rendering technique ID");
        auto json = std::format(R"({{"indirect":"{}","aa":"{}")", profile->indirect, profile->aa);
        if (profile->fixedResolution || profile->shadowSize != 1024 || profile->shadowBudget != MaxLights)
            json += std::format(R"(,"shadowPolicy":"{}","shadowSize":{},"shadowBudget":{})",
                profile->fixedResolution ? "resolution" : "coverage", profile->shadowSize, profile->shadowBudget);
        const auto& q = profile->surface;
        if (q.model == SurfaceModel::Patches)
            json += std::format(R"(,"surface":{{"model":"patches","filter":"{}","rays":{},"history":{},"accumulation":"{}"}})",
                SurfaceFilters[unsigned(q.filter)], q.rays, q.history, q.settle ? "settle" : "live");
        if (q.model == SurfaceModel::Atlas)
            json += std::format(R"(,"surface":{{"model":"atlas","batches":{},"slices":{}}})", q.batches, q.slices);
        return authoring.Replace("renderProfile", json + '}');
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
        const auto sceneVersion = version ? version->TryUInt64().value_or(0) : 0;
        if (sceneVersion != 1 && sceneVersion != 2) return Error("Expected scene version 1 or 2");
        const auto objects = root->Find("objects");
        if (!objects || !objects->IsArray()) return Error("Scene requires an objects array");

        Document result;
        for (const auto member : *root)
        {
            if (member.Key() == "requires") return Error("Scene does not support required extensions");
            if (member.Key() == "landscape")
            {
                if (!ReadLandscape(member.Value(), result.landscape, sceneVersion == 2)) return Error("Invalid landscape data");
            }
            else if (member.Key() == "postProcessing")
            {
                if (!ReadPostProcessing(member.Value(), result.postProcessing)) return Error("Invalid post-processing settings");
            }
            else if (member.Key() == "lights")
            {
                const auto lights = member.Value().TryArray();
                if (!lights || lights->Size() > MaxLights) return Error("Expected up to 512 lights");
                result.lights.Reserve(lights->Size());
                for (const auto value : *lights)
                {
                    Light light;
                    const auto fields = value.TryObject();
                    if (!fields || !ReadLight(*fields, light))
                        return Error(std::format("Invalid light at lights[{}]", result.lights.Size()).c_str());
                    result.lights.PushBack(light);
                }
            }
            else if (member.Key() != "version" && member.Key() != "objects")
                DocumentCodec::Preserve(result.authoring, bytes, member);
        }
        if (!result.authoring.Annotation("renderProfile").empty() && !result.Rendering())
            return Error("Invalid renderProfile technique IDs, surface quality or local shadow settings");
        if (sceneVersion == 2 && !result.landscape.world.id) return Error("Scene v2 requires a directed world");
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

    auto SerializePostProcessing(const PostProcessing& settings) -> Utilities::Expected<String, String>
    {
        if (!settings.Valid()) return Error("Invalid post-processing settings");
        String output(std::format(R"({{"tone":"{}","automatic":{},"centerWeighted":{})",
            ToneNames[unsigned(settings.tone)], settings.automatic, settings.centerWeighted).c_str());
        for (const auto& field : PostFields)
            output += std::format(R"(,"{}":{})", field.key, settings.*(field.member)).c_str();
        output += '}';
        return output;
    }

    auto Serialize(const Document& document) -> Utilities::Expected<String, String>
    {
        if (auto valid = Validate(document); !valid) return Error(std::move(valid.error()));
        String output(document.landscape.world.id ? "{\n  \"version\": 2,\n  \"objects\": [" :
                                                    "{\n  \"version\": 1,\n  \"objects\": [");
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
        if (document.lights.Size())
        {
            output += ",\n  \"lights\": [";
            first = true;
            for (const auto& light : document.lights)
            {
                if (!first) output += ',';
                first = false;
                output += "\n    ";
                output += SerializeLight(light).c_str();
            }
            output += "\n  ]";
        }
        if (document.postProcessing != PostProcessing{})
        {
            auto settings = SerializePostProcessing(document.postProcessing);
            if (!settings) return Error(std::move(settings.error()));
            output += ",\n  \"postProcessing\": ";
            output += *settings;
        }
        const auto& land = document.landscape;
        if (land.wind != 1 || land.strokes.Size() || land.camera.Size() || land.trees.Size() || land.world.id)
        {
            output += ",\n  \"landscape\": {\"wind\": ";
            number(land.wind);
            if (land.world.id)
            {
                auto world = SerializeWorld(land.world);
                if (!world) return Error(std::move(world.error()));
                output += ",\n    \"world\": ";
                output += *world;
            }
            output += ", \"strokes\": [";
            first = true;
            for (const auto& s : land.strokes)
            {
                if (!first) output += ',';
                first = false;
                output += "\n    {\"x\":"; number(s.x);
                output += ",\"z\":"; number(s.z);
                output += ",\"radius\":"; number(s.radius);
                output += ",\"raise\":"; number(s.raise);
                output += ",\"cover\":"; number(s.cover);
                if (s.biome != Biome::Natural)
                {
                    output += ",\"biome\":\""; output += Biomes[UIntSize(s.biome)]; output += '"';
                }
                output += s.exclude ? ",\"exclude\":true}" : ",\"exclude\":false}";
            }
            if (land.trees.Size())
            {
                output += "], \"trees\": [";
                first = true;
                for (const auto& t : land.trees)
                {
                    if (!first) output += ',';
                    first = false;
                    output += "\n    {\"id\":"; number(t.id);
                    output += ",\"x\":"; number(t.x);
                    output += ",\"z\":"; number(t.z);
                    output += ",\"species\":\""; output += Species[UIntSize(t.species)]; output += '"';
                    output += ",\"scale\":"; number(t.scale);
                    if (t.appearance)
                    {
                        output += ",\"appearance\":"; number(t.appearance);
                    }
                    output += '}';
                }
            }
            output += "], \"camera\": [";
            first = true;
            for (const auto& k : land.camera)
            {
                if (!first) output += ',';
                first = false;
                output += "\n    {\"tick\":"; number(k.tick);
                output += ",\"x\":"; number(k.x);
                output += ",\"y\":"; number(k.y);
                output += ",\"z\":"; number(k.z);
                output += ",\"yaw\":"; number(k.yaw);
                output += ",\"pitch\":"; number(k.pitch);
                output += ",\"fov\":"; number(k.fov);
                output += '}';
            }
            output += "]}";
        }
        output += DocumentCodec::Extra(document.authoring);
        output += "\n}\n";
        // Apply the same parse limits to an expanded edit before publishing it.
        if (auto check = JSON::Parse({output.Data(), output.Size()}); !check) return Error(check.error().message);
        return output;
    }
}
