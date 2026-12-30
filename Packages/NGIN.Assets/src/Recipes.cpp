#include <NGIN/Assets/Recipes.hpp>
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <NGIN/Serialization/JSON/JsonWriter.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>

namespace NGIN::Assets::Authoring
{
    namespace
    {
        namespace JSON = Serialization::JSON;
        using Arguments = JSON::ObjectView;
        using Error = std::runtime_error;

        auto ReadId(std::string_view text) -> UInt64
        {
            UInt64 id{};
            const auto result = std::from_chars(text.data(), text.data() + text.size(), id);
            if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
                (text.size() > 1 && text.front() == '0')) throw Error("Expected a decimal 64-bit ID string");
            return id;
        }

        auto Quote(std::string_view text) -> std::string
        {
            auto escaped = JSON::Writer::EscapeString(text);
            if (!escaped) throw Error(escaped.error().message.CStr());
            return std::move(*escaped);
        }

        using KindOfShape = Assets::CollisionKind;
        using Vector = Math::Vector3F;
        constexpr std::string_view Shapes[]{"box","sphere","capsule","hull","compound","triangles","custom"};

        auto GetField(const Arguments& args, std::string_view key) -> JSON::ValueView
        {
            if (const auto value = args.Find(key)) return *value;
            throw Error("Missing field " + std::string(key));
        }

        auto Object(JSON::ValueView value, std::initializer_list<std::string_view> keys = {}) -> Arguments
        {
            const auto o = value.TryObject();
            if (!o) throw Error("Expected recipe object");
            if (keys.size())
                for (auto item : *o)
                    if (std::ranges::find(keys, item.Key()) == keys.end()) throw Error("Unknown field " + std::string(item.Key()));
            return *o;
        }

        auto Number(JSON::ValueView value) -> F32
        {
            const auto v = value.TryDouble();
            if (!v || !std::isfinite(*v) || std::abs(*v) > 1e8) throw Error("Expected a finite asset parameter");
            return F32(*v);
        }

        auto TextValue(JSON::ValueView value) -> std::string
        {
            const auto s = value.TryString();
            if (!s || s->empty() || s->size() > 64 || s->contains('\0')) throw Error("Expected a short asset identifier");
            return std::string(*s);
        }

        auto Flag(const Arguments& a, std::string_view key, bool fallback = false) -> bool
        {
            if (!a.Find(key)) return fallback;
            const auto b = a.Find(key)->TryBool();
            if (!b) throw Error(std::string(key) + " must be boolean");
            return *b;
        }

        auto Positive(const Arguments& a, std::string_view key, UInt32 fallback) -> UInt32
        {
            if (!a.Find(key)) return fallback;
            const auto number = a.Find(key)->TryUInt64().value_or(0);
            if (!number || number > UINT32_MAX) throw Error("Expected a positive integer in " + std::string(key));
            return UInt32(number);
        }

        auto Triple(JSON::ValueView value) -> std::array<F32, 3>
        {
            const auto array = value.TryArray();
            if (!array || array->Size() != 3) throw Error("Expected three components");
            return {Number((*array)[0]), Number((*array)[1]), Number((*array)[2])};
        }

        auto ToVector(std::array<F32, 3> v) -> Vector { return Vector{v[0],v[1],v[2]}; }
        auto Value(JSON::ValueView v) -> SurfaceValue
        {
            return v.TryArray() ? SurfaceValue(Triple(v)) : SurfaceValue(Number(v));
        }
        auto ValueText(const SurfaceValue& v) -> std::string
        {
            return v.rgb ? VectorText(ToVector(v.data)) : std::format("{}", v.data[0]);
        }
        void Append(std::string& list, const std::string& item)
        {
            if (!list.empty()) list += ',';
            list += item;
        }
    }

    auto VectorArgs(const Arguments& args, std::string_view key) -> std::array<F32, 3>
    {
        return Triple(GetField(args, key));
    }

    auto VectorText(Vector v) -> std::string { return std::format("[{},{},{}]", v.X(), v.Y(), v.Z()); }
    auto ShapeName(KindOfShape kind) -> std::string_view { return Shapes[UIntSize(kind)]; }

    auto DescribeValues(const Values& values) -> std::string
    {
        std::string result;
        for (const auto& [key, value] : values) Append(result, Quote(key) + ":" + ValueText(value));
        return "{" + result + "}";
    }

    auto ReadGraph(const Arguments& args) -> SurfaceGraph
    {
        SurfaceGraph graph;
        for (auto field : args)
            if (field.Key() != "nodes" && field.Key() != "outputs") throw Error("Unknown graph field");
        const auto nodes = GetField(args, "nodes").TryArray();
        if (!nodes || nodes->Size() > 64) throw Error("Expected at most 64 nodes");
        for (const auto item : *nodes)
        {
            const auto obj = Object(item, {"id","op","value","inputs"});
            auto& node = graph.nodes.emplace_back();
            node.id = TextValue(GetField(obj, "id"));
            node.op = TextValue(GetField(obj, "op"));
            if (node.op == "scalar" || node.op == "color")
            {
                if (obj.Find("inputs")) throw Error(node.id + " expects a value and no inputs");
                node.value = Value(GetField(obj, "value"));
            }
            else
            {
                const auto links = GetField(obj, "inputs").TryArray();
                if (obj.Find("value") || !links || links->Size() > 3) throw Error(node.id + " expects inputs");
                for (const auto link : *links) node.inputs.push_back(TextValue(link));
            }
        }
        for (const auto pin : Object(GetField(args, "outputs")))
            graph.outputs.emplace(std::string(pin.Key()), TextValue(pin.Value()));
        return graph;
    }

    auto DescribeGraph(const SurfaceGraph& graph) -> std::string
    {
        std::string nodes, outputs;
        for (const auto& n : graph.nodes)
        {
            auto text = R"({"id":)" + Quote(n.id) + R"(,"op":)" + Quote(n.op);
            if (n.inputs.empty()) text += R"(,"value":)" + ValueText(n.value);
            else
            {
                std::string links;
                for (const auto& arg : n.inputs) Append(links, Quote(arg));
                text += R"(,"inputs":[)" + links + "]";
            }
            Append(nodes, text + "}");
        }
        for (const auto& [key,id] : graph.outputs) Append(outputs, Quote(key) + ":" + Quote(id));
        return R"({"nodes":[)" + nodes + R"(],"outputs":{)" + outputs + "}}";
    }

    void ReadInstance(const Arguments& args, AssetRecipe& recipe)
    {
        using Shader = Assets::MaterialTemplate;
        for (const auto entry : args)
        {
            const std::string key(entry.Key());
            const auto value = entry.Value();
            if (key == "template")
            {
                const auto name = TextValue(value);
                if (name == "standard") recipe.shading = Shader::Standard;
                else if (name == "foliage") recipe.shading = Shader::Foliage;
                else if (name == "unlit") recipe.shading = Shader::Unlit;
                else throw Error("Unknown material template");
            }
            else if (key == "texture" || key == "normal" || key == "orm")
                recipe.maps[key] = ReadId(TextValue(value));
            else recipe.values[key] = Value(value);
        }
    }

    auto DescribeInstance(const AssetRecipe& recipe) -> std::string
    {
        auto body = DescribeValues(recipe.values);
        body = body.substr(1,body.size() - 2);
        if (recipe.shading) Append(body, R"("template":)" + Quote(ShaderName(*recipe.shading)));
        for (const auto& [key, id] : recipe.maps) Append(body, Quote(key) + ":" + Quote(std::to_string(id)));
        return "{" + body + "}";
    }

    auto ProxyRecipe::Options() const -> Assets::CollisionOptions
    {
        return {.kind=kind, .moving=moving, .maxHulls=maxHulls, .maxVertices=maxVertices,
                .custom=parts, .layer=layer, .trigger=trigger};
    }

    auto ReadProxy(const Arguments& args) -> ProxyRecipe
    {
        constexpr std::string_view fields[]{"kind","moving","layer","trigger","maxHulls","maxVertices","parts"};
        for (auto field : args)
            if (std::ranges::find(fields, field.Key()) == std::end(fields)) throw Error("Unknown collision field");
        ProxyRecipe recipe;
        const auto kind = TextValue(GetField(args, "kind"));
        const auto it = std::ranges::find(Shapes, kind);
        if (it == std::end(Shapes)) throw Error("Unknown collision shape");
        recipe.kind = KindOfShape(it - Shapes);
        recipe.moving = Flag(args, "moving");
        recipe.layer = Positive(args, "layer", 1);
        recipe.trigger = Flag(args, "trigger");
        recipe.maxHulls = Positive(args, "maxHulls", recipe.maxHulls);
        recipe.maxVertices = Positive(args, "maxVertices", recipe.maxVertices);
        if (recipe.kind != KindOfShape::Custom)
        {
            if (args.Find("parts")) throw Error("Only custom collision accepts parts");
            return recipe;
        }
        const auto parts = GetField(args, "parts").TryArray();
        if (!parts || parts->Empty() || parts->Size() > 64) throw Error("Expected 1 to 64 proxy parts");
        for (auto part : *parts)
        {
            const auto p = Object(part, {"id","kind","a","b","radius","enabled","layer","trigger"});
            const auto a = ToVector(VectorArgs(p, "a"));
            const auto name = TextValue(GetField(p, "kind"));
            Assets::CollisionShape shape;
            if (name == "box" && !p.Find("radius")) shape = Assets::CollisionBox(a, ToVector(VectorArgs(p,"b")));
            else if (name == "sphere" && !p.Find("b")) shape = Assets::CollisionSphere(a, Number(GetField(p, "radius")));
            else if (name == "capsule")
                shape = Assets::CollisionCapsule(a, ToVector(VectorArgs(p,"b")), Number(GetField(p, "radius")));
            else throw Error("Expected box, sphere or capsule proxy and matching dimensions");
            shape.id = ReadId(TextValue(GetField(p, "id")));
            if (!shape.id || std::ranges::any_of(recipe.parts, [&](const auto& s){ return s.id == shape.id; }))
                throw Error("Expected a unique positive part ID");
            shape.layer = Positive(p, "layer", recipe.layer);
            shape.enabled = Flag(p, "enabled", true);
            shape.trigger = Flag(p, "trigger", recipe.trigger);
            recipe.parts.push_back(std::move(shape));
        }
        return recipe;
    }

    auto DescribeProxy(const ProxyRecipe& recipe) -> std::string
    {
        auto text = std::format(R"({{"kind":"{}","moving":{},"layer":{},"trigger":{},"maxHulls":{},"maxVertices":{})",
            ShapeName(recipe.kind), recipe.moving, recipe.layer, recipe.trigger, recipe.maxHulls, recipe.maxVertices);
        if (!recipe.parts.empty())
        {
            std::string parts;
            for (const auto& p : recipe.parts)
            {
                auto part = std::format(R"({{"kind":"{}","id":"{}","layer":{},"enabled":{},"trigger":{})",
                                        ShapeName(p.kind), p.id, p.layer, p.enabled, p.trigger);
                if (p.kind == KindOfShape::Box) part += R"(,"a":)" + VectorText(p.minimum) + R"(,"b":)" + VectorText(p.maximum);
                else
                {
                    part += R"(,"a":)" + VectorText(p.a) + std::format(R"(,"radius":{})", p.radius);
                    if (p.kind == KindOfShape::Capsule) part += R"(,"b":)" + VectorText(p.b);
                }
                Append(parts, part + "}");
            }
            text += R"(,"parts":[)" + parts + "]";
        }
        return text + "}";
    }

    auto ValidatePack(std::span<const Byte> bytes) -> Assets::PackView
    {
        const auto pack = Assets::PackView::Open(bytes);
        if (!pack) throw Error(std::string(pack.error()));
        return *pack;
    }

    void ResetMaterial(AssetRecipe& recipe, std::string_view field)
    {
        if (field == "all")
        {
            recipe.values.clear();
            recipe.shading.reset();
            recipe.graph = {};
            recipe.maps.clear();
        }
        else if (field == "template") recipe.shading.reset();
        else if (field == "graph") recipe.graph = {};
        else if (!recipe.values.erase(std::string(field)) && !recipe.maps.erase(std::string(field)))
            throw Error("No such parameter override");
    }

    auto EncodeRecipes(const Recipes& book) -> std::string
    {
        std::string meshes;
        for (const auto& [id, r] : book)
        {
            auto text = std::format(R"({{"mesh":"{}","pivot":{},"instance":{},"graph":{})",
                id, VectorText(ToVector(r.pivot)), DescribeInstance(r), DescribeGraph(r.graph));
            if (r.proxy) text += R"(,"collision":)" + DescribeProxy(*r.proxy);
            Append(meshes, text + "}");
        }
        auto output = R"({"version":1,"meshes":[)" + meshes + "]}\n";
        if (output.size() > MaxRecipeBytes) throw Error("Recipe document exceeds 2 MiB");
        return output;
    }

    auto DecodeRecipes(std::string_view text) -> Recipes
    {
        if (text.size() > MaxRecipeBytes) throw Error("Recipe document exceeds 2 MiB");
        Recipes result;
        const auto json = JSON::Parse(text);
        if (!json) throw Error("Invalid recipe JSON");
        const auto root = Object(json->Root(), {"version","meshes"});
        if (GetField(root,"version").TryUInt64() != 1) throw Error("Unsupported recipe version");
        const auto array = GetField(root,"meshes").TryArray();
        if (!array) throw Error("Missing mesh recipes");
        for (const auto entry : *array)
        {
            const auto row = Object(entry, {"mesh","pivot","instance","graph","collision"});
            const auto id = ReadId(TextValue(GetField(row,"mesh")));
            if (result.contains(id)) throw Error("Duplicate asset recipe");
            auto& r = result[id];
            r.pivot = VectorArgs(row, "pivot");
            ReadInstance(Object(GetField(row,"instance")), r);
            r.graph = ReadGraph(Object(GetField(row,"graph")));
            if (const auto v = row.Find("collision")) r.proxy = ReadProxy(Object(*v));
        }
        return result;
    }

    auto CookRecipes(std::span<const Byte> source, const Recipes& book) -> BakedAssets
    {
        BakedAssets baked;
        auto pack = ValidatePack(source);
        if (book.empty()) return baked;
        std::vector<Assets::MeshOverride> edits;
        for (const auto& [id, recipe] : book)
        {
            const auto mesh = pack.Mesh({id});
            if (!mesh) throw Error(std::format("Upstream mesh {} disappeared. Reset its recipe before import", id));
            const auto resolved = ResolveSurface(id, *mesh, recipe);
            if (recipe.SurfaceChanged()) edits.push_back(resolved);
        }
        if (!edits.empty())
        {
            auto result = Assets::CookOverrides(source, edits);
            if (!result) throw Error(std::string(result.error()));
            baked.bytes = std::move(*result);
            pack = ValidatePack(baked.bytes);
        }
        for (const auto& [id, recipe] : book)
        {
            if (!recipe.proxy) continue;
            auto shapes = Assets::BuildCollision(*pack.Mesh({id}), recipe.proxy->Options());
            if (!shapes) throw Error(std::format("Mesh {} collision. {}", id, shapes.error()));
            baked.proxies[id] = std::move(*shapes);
        }
        return baked;
    }
}
