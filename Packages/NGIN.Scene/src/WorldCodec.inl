// Internal to Document.cpp. A single field list defines canonical order,
// accepted names, required values and array bounds for both entry points.
namespace NGIN::Scene
{
    namespace
    {
        constexpr std::array<std::string_view,3> Bases{"basin","hills","level"};
        constexpr std::array<std::string_view,7> Brushes{"raise","smooth","flatten","erode","soil","rock","grass"};
        constexpr std::array<std::string_view,3> Kinds{"road","river","lake"};
        constexpr std::array<std::string_view,10> Operations{
            "constant","density","moisture","falloff","multiply","maximum","minimum","invert","threshold","smoothstep"};
        constexpr std::array<std::string_view,5> Habitats{"natural","meadow","spruce","birch","autumn"};

        template<class Archive, class Record>
        auto Fields(Archive& io, Record& value) -> bool
        {
            using T = std::remove_const_t<Record>;
            if constexpr (!std::is_same_v<T, Suppression>)
                if (!io.Scalar("id", value.id, true)) return false;
            if constexpr (std::is_same_v<T, DirectedWorld>)
                return io.Scalar("seed", value.seed) && io.Choice("base", value.base, Bases) &&
                       io.Scalar("relief", value.relief) && io.Rows("sculpts", value.sculpts, 1024) &&
                       io.Rows("routes", value.routes, 128) && io.Rows("zones", value.zones, 128) &&
                       io.Rows("protections", value.protections, 256) && io.Rows("suppressions", value.suppressions, 4096);
            else if constexpr (std::is_same_v<T, Route>)
                return io.Choice("kind", value.kind, Kinds) && io.Scalar("width", value.width) &&
                       io.Scalar("shoulder", value.shoulder) && io.Scalar("grade", value.grade) &&
                       io.Scalar("crossfall", value.crossfall) && io.Scalar("conform", value.conform) &&
                       io.Scalar("crossing", value.crossing) && io.Scalar("outlet", value.outlet) &&
                       io.Rows("points", value.points, 128);
            else if constexpr (std::is_same_v<T, Rule>)
                return io.Choice("op", value.op, Operations, true) && io.Scalar("a", value.a) &&
                       io.Scalar("b", value.b) && io.Scalar("value", value.value);
            else
            {
                if (!io.Scalar("x", value.x, true) || !io.Scalar("z", value.z, true)) return false;
                if constexpr (std::is_same_v<T, Anchor>)
                    return io.Scalar("y", value.y);
                else if constexpr (std::is_same_v<T, Suppression>)
                    return io.Scalar("slot", value.slot) && io.Scalar("tree", value.tree);
                else if constexpr (std::is_same_v<T, Protection>)
                    return io.Scalar("radius", value.radius) && io.Scalar("fixed", value.fixed);
                else if constexpr (std::is_same_v<T, Sculpt>)
                    return io.Choice("mode", value.mode, Brushes, true) && io.Scalar("radius", value.radius) &&
                           io.Scalar("value", value.value) && io.Scalar("strength", value.strength);
                else
                {
                    static_assert(std::is_same_v<T, Zone>);
                    return io.Choice("biome", value.biome, Habitats) && io.Scalar("radius", value.radius) &&
                           io.Scalar("falloff", value.falloff) && io.Scalar("density", value.density) &&
                           io.Scalar("moisture", value.moisture) && io.Scalar("age", value.age) &&
                           io.Scalar("priority", value.priority) && io.Scalar("spacing", value.spacing) &&
                           io.Scalar("fern", value.fern) && io.Scalar("ruleVersion", value.ruleVersion) &&
                           io.Rows("rules", value.rules, 32);
                }
            }
        }

        struct WorldReader
        {
            JSON::ObjectView object;
            UIntSize seen{};

            template<class T>
            auto Scalar(std::string_view key, T& out, bool required = false) -> bool
            {
                const auto field = object.Find(key);
                if (!field) return !required;
                ++seen;
                if constexpr (std::is_same_v<T, bool>)
                {
                    const auto v = field->TryBool();
                    if (!v) return false;
                    out = *v;
                }
                else if constexpr (std::is_floating_point_v<T>)
                {
                    const auto v = field->TryDouble();
                    if (!v || !(std::abs(*v) <= 4096)) return false;
                    out = T(*v);
                }
                else if constexpr (std::is_signed_v<T>)
                {
                    const auto v = field->TryInt64();
                    if (!v || *v < std::numeric_limits<T>::min() || *v > std::numeric_limits<T>::max()) return false;
                    out = T(*v);
                }
                else
                {
                    const auto v = field->TryUInt64();
                    if (!v || *v > std::numeric_limits<T>::max()) return false;
                    out = T(*v);
                }
                return true;
            }

            template<class Enum>
            auto Choice(std::string_view key, Enum& out, std::span<const std::string_view> names,
                        bool required = false) -> bool
            {
                const auto field = object.Find(key);
                if (!field) return !required;
                ++seen;
                const auto choice = std::ranges::find(names, field->TryString().value_or(std::string_view{}));
                if (choice == names.end()) return false;
                out = Enum(choice - names.begin());
                return true;
            }

            template<class T>
            auto Rows(std::string_view key, Containers::Vector<T>& out, UIntSize limit) -> bool
            {
                const auto field = object.Find(key);
                if (!field) return true;
                ++seen;
                const auto array = field->TryArray();
                if (!array || array->Size() > limit) return false;
                out.Reserve(array->Size());
                for (auto item : *array)
                {
                    const auto row = item.TryObject();
                    if (!row) return false;
                    WorldReader reader{*row};
                    T value;
                    if (!Fields(reader, value) || reader.seen != row->Size()) return false;
                    out.PushBack(std::move(value));
                }
                return true;
            }
        };

        struct WorldWriter
        {
            String& output;
            bool first{true};
            void Key(std::string_view name)
            {
                if (!first) output += ',';
                first = false;
                output += '"';
                output.Append(name.data(), name.size());
                output += "\":";
            }

            template<class T>
            auto Scalar(std::string_view name, T value, bool = false) -> bool
            {
                Key(name);
                if constexpr (std::is_same_v<T, bool>) output += value ? "true" : "false";
                else
                {
                    char buffer[64];
                    const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value).ptr;
                    output.Append(buffer, end - buffer);
                }
                return true;
            }

            template<class Enum>
            auto Choice(std::string_view name, Enum value, std::span<const std::string_view> names, bool = false) -> bool
            {
                Key(name);
                const auto label = names[UIntSize(value)];
                output += '"';
                output.Append(label.data(), label.size());
                output += '"';
                return true;
            }

            template<class T>
            auto Rows(std::string_view name, const Containers::Vector<T>& values, UIntSize) -> bool
            {
                if (!values.Size()) return true;
                Key(name);
                output += '[';
                bool comma = false;
                for (const auto& value : values)
                {
                    if (comma) output += ',';
                    comma = true;
                    output += '{';
                    WorldWriter writer{output};
                    Fields(writer, value);
                    output += '}';
                }
                output += ']';
                return true;
            }
        };

        auto ReadWorld(JSON::ValueView root, DirectedWorld& world) -> bool
        {
            const auto o = root.TryObject();
            if (!o) return false;
            WorldReader reader{*o};
            return Fields(reader, world) && reader.seen == o->Size() && world.id;
        }
    }

    auto ParseWorld(std::string_view bytes) -> Utilities::Expected<DirectedWorld, String>
    {
        const auto json = JSON::Parse(bytes);
        if (!json) return Error(json.error().message);
        DirectedWorld world;
        if (!ReadWorld(json->Root(), world)) return Error("Invalid directed world fields");
        if (const auto problem = world.Diagnostic(); !problem.empty()) return Error(String(problem));
        return world;
    }

    auto SerializeWorld(const DirectedWorld& world) -> Utilities::Expected<String, String>
    {
        if (!world.id) return Error("A directed world needs a nonzero ID");
        if (const auto problem = world.Diagnostic(); !problem.empty()) return Error(String(problem));
        String out("{");
        WorldWriter writer{out};
        Fields(writer, world);
        out += '}';
        return out;
    }
}
