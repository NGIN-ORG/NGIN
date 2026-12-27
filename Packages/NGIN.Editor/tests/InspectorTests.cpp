#include <NGIN/Editor/Inspector.hpp>
#include <NGIN/Reflection/Reflection.hpp>

#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    struct Wind
    {
        F64 strength{};
        auto Direction() const -> F64 { return 45; }

        friend void NginReflect(Reflection::Tag<Wind>, Reflection::TypeBuilder<Wind>& builder)
        {
            builder.SetName("Tests::Wind");
            builder.Field<&Wind::strength>("strength").FieldAttribute<&Wind::strength>("step", 0.125);
            builder.Property<&Wind::Direction>("direction").PropertyAttribute<&Wind::Direction>("unit", std::string("deg"));
        }
    };
}

int main()
try
{
    const auto object = Editor::ObjectProperties();
    Check(object.size() == 4 && object[0].readOnly && object[1].key.View() == "name" &&
          !object[1].readOnly && object[3].label.View() == "Mesh", "Object properties");
    const auto trs = Editor::TransformProperties(false);
    const auto matrix = Editor::TransformProperties(true);
    Check(trs.size() == 9 && trs[1].unit.View() == "m" && trs[3].group.View() == "Rotation" &&
          trs[5].step == .5 && !trs[8].readOnly && trs[8].label.View() == "Z", "Transform fields");
    Check(matrix.size() == 12 && matrix[7].key.View() == "m11" && matrix[11].group.View() == "Basis Z",
          "Matrix fields");
    auto transform = Reflection::GetType("NGIN::Editor::TransformFields");
    auto instance = transform->Construct();
    const auto field = transform->GetProperty("rx");
    Check(field->Write(*instance, Reflection::Value{42.0}).has_value() &&
          *field->Read(*instance)->TryAs<double>() == 42.0, "Reflected transform rejected an edit");

    Reflection::ModuleRegistration module("Inspector.Tests");
    module.RegisterType<Wind>();
    Check(module.Commit(), "Component registration");
    const auto wind = Reflection::GetType("Tests::Wind");
    const auto info = Editor::DescribeProperties(*wind);
    Check(info && info->Size() == 2 && (*info)[0].step == .125 && (*info)[0].label.View() == "strength" &&
          (*info)[1].property && (*info)[1].readOnly && (*info)[1].unit.View() == "deg", "Custom component");
    Check(Reflection::UnloadModule(module.Identity()), "Component unload");
    Check(!Editor::DescribeProperties(*wind) && (*info)[1].key.View() == "direction" &&
          trs[3].key.View() == "rx", "Stale handle accepted or layout strings did not survive unload");
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
