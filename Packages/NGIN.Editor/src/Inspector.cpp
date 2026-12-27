#include <NGIN/Editor/Inspector.hpp>
#include <NGIN/Reflection/Reflection.hpp>

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <variant>

namespace NGIN::Editor
{
    namespace
    {
        using Properties = Containers::Vector<PropertyInfo>;
        using Error = Utilities::Unexpected<Text::String>;

        auto DescribeMember(const auto& member) -> Utilities::Expected<PropertyInfo, Text::String>
        {
            PropertyInfo result;
            result.key = member.Name();
            result.type = member.ValueTypeName();
            result.label = result.key;
            if constexpr (requires { member.IsWritable(); })
            {
                result.property = true;
                result.readOnly = !member.IsWritable();
            }
            for (UIntSize i = 0; i < member.AttributeCount(); ++i)
            {
                const auto attribute = member.AttributeAt(i);
                if (!attribute) return Error(attribute.error().message.c_str());
                const auto name = attribute->Name();
                const auto& value = attribute->Value();
                if (name == "step")
                {
                    const auto* step = std::get_if<double>(&value);
                    if (!step || !std::isfinite(*step) || *step <= 0) return Error("Expected a positive inspector step");
                    result.step = *step;
                }
                else if (name == "readOnly")
                {
                    const auto* flag = std::get_if<bool>(&value);
                    if (!flag) return Error("Expected a boolean readOnly attribute");
                    result.readOnly |= *flag;
                }
                else if (name == "label" || name == "group" || name == "unit")
                {
                    const auto* text = std::get_if<std::string>(&value);
                    if (!text) return Error("Expected a text inspector attribute");
                    if (name == "label") result.label = std::string_view(*text);
                    if (name == "group") result.group = std::string_view(*text);
                    if (name == "unit") result.unit = std::string_view(*text);
                }
            }
            if (!member.IsValid()) return Error("Inspector member is stale");
            return result;
        }

        // Reflect editing values separately from the runtime scene. The host routes
        // accepted values through Session so read-only IDs and undo stay enforced.
        struct ObjectFields
        {
            UInt64 id{};
            std::string name;
            UInt64 parent{}, mesh{};

            friend void NginReflect(Reflection::Tag<ObjectFields>, Reflection::TypeBuilder<ObjectFields>& builder)
            {
                builder.SetName("NGIN::Editor::ObjectFields");
                builder.Field<&ObjectFields::id>("id").FieldAttribute<&ObjectFields::id>("readOnly", true)
                    .FieldAttribute<&ObjectFields::id>("label", std::string("ID"));
                builder.Field<&ObjectFields::name>("name").FieldAttribute<&ObjectFields::name>("label", std::string("Name"));
                builder.Field<&ObjectFields::parent>("parent").FieldAttribute<&ObjectFields::parent>("label", std::string("Parent"));
                builder.Field<&ObjectFields::mesh>("mesh").FieldAttribute<&ObjectFields::mesh>("label", std::string("Mesh"));
            }
        };

        template<bool Matrix>
        struct TransformFields
        {
            std::array<F64, Matrix ? 12 : 9> values{};
            using Builder = Reflection::TypeBuilder<TransformFields>;

            template<UIntSize Index>
            auto Component() const -> F64 { return values[Index]; }

            template<UIntSize Index>
            void SetComponent(F64 value) { values[Index] = value; }

            template<UIntSize Index>
            static void Field(Builder& builder, std::string_view key, std::string group, std::string unit = "", F64 step = .01)
            {
                constexpr auto getter = &TransformFields::template Component<Index>;
                builder.template Property<getter, &TransformFields::template SetComponent<Index>>(key);
                builder.template PropertyAttribute<getter>("label", std::string(1, "XYZ"[Index % 3]));
                builder.template PropertyAttribute<getter>("group", std::move(group));
                builder.template PropertyAttribute<getter>("unit", std::move(unit));
                builder.template PropertyAttribute<getter>("step", step);
            }

            friend void NginReflect(Reflection::Tag<TransformFields>, Builder& builder)
            {
                builder.SetName(Matrix ? "NGIN::Editor::BasisFields" : "NGIN::Editor::TransformFields");
                Field<0>(builder, "x", "Position", "m");
                Field<1>(builder, "y", "Position", "m");
                Field<2>(builder, "z", "Position", "m");
                if constexpr (Matrix)
                {
                    Field<3>(builder, "m00", "Basis X");
                    Field<4>(builder, "m01", "Basis X");
                    Field<5>(builder, "m02", "Basis X");
                    Field<6>(builder, "m10", "Basis Y");
                    Field<7>(builder, "m11", "Basis Y");
                    Field<8>(builder, "m12", "Basis Y");
                    Field<9>(builder, "m20", "Basis Z");
                    Field<10>(builder, "m21", "Basis Z");
                    Field<11>(builder, "m22", "Basis Z");
                }
                else
                {
                    Field<3>(builder, "rx", "Rotation", "deg", .5);
                    Field<4>(builder, "ry", "Rotation", "deg", .5);
                    Field<5>(builder, "rz", "Rotation", "deg", .5);
                    Field<6>(builder, "sx", "Scale");
                    Field<7>(builder, "sy", "Scale");
                    Field<8>(builder, "sz", "Scale");
                }
            }
        };

        struct Layouts
        {
            Properties object, transform, matrix;
        };

        auto Layout() -> const Layouts&
        {
            static const auto layouts = [] {
                Reflection::ModuleRegistration registration("NGIN.Editor.Inspector");
                registration.RegisterTypes<ObjectFields, TransformFields<false>, TransformFields<true>>();
                Reflection::Error error;
                if (!registration.Commit(&error)) throw std::runtime_error(error.message);
                const auto describe = [](std::string_view name) {
                    auto type = Reflection::GetType(name);
                    if (!type) throw std::runtime_error(type.error().message);
                    auto properties = DescribeProperties(*type);
                    if (!properties) throw std::runtime_error(properties.error().CStr());
                    return std::move(*properties);
                };
                return Layouts{describe("NGIN::Editor::ObjectFields"), describe("NGIN::Editor::TransformFields"),
                               describe("NGIN::Editor::BasisFields")};
            }();
            return layouts;
        }
    }

    auto DescribeProperties(const Reflection::Type& type) -> Utilities::Expected<Properties, Text::String>
    {
        if (!type.IsValid()) return Error("Inspector type is missing or stale");
        Properties result;
        const auto fields = type.FieldCount(), properties = type.PropertyCount();
        result.Reserve(fields + properties);
        const auto describe = [&](auto member) -> Utilities::Expected<PropertyInfo, Text::String> {
            if (!member) return Error(member.error().message.c_str());
            return DescribeMember(*member);
        };
        for (UIntSize i = 0; i < fields + properties; ++i)
        {
            auto info = i < fields ? describe(type.FieldAt(i)) : describe(type.PropertyAt(i - fields));
            if (!info) return Error(std::move(info.error()));
            result.PushBack(std::move(*info));
        }
        if (!type.IsValid()) return Error("Inspector type is stale");
        return result;
    }

    auto ObjectProperties() -> std::span<const PropertyInfo>
    {
        return Layout().object;
    }

    auto TransformProperties(bool matrix) -> std::span<const PropertyInfo>
    {
        return matrix ? Layout().matrix : Layout().transform;
    }
}
