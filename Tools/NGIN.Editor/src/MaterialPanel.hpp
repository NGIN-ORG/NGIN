#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <format>

namespace NGIN::Editor
{
    template<typename AddItem>
    void MaterialDetails(const Assets::MeshView& mesh, AddItem&& item)
    {
        const auto& m = mesh.material;
        if (m.shading == Assets::MaterialTemplate::Palette) return;
        const auto& p = m.parameters;
        const auto label = m.shading == Assets::MaterialTemplate::Standard ? "Standard" :
                           m.shading == Assets::MaterialTemplate::Foliage ? "Foliage" : "Unlit";
        item("Material", std::format("{}   ·   Base colour {}", label, mesh.texture.value));
        if (m.shading != Assets::MaterialTemplate::Unlit)
        {
            item("Surface", std::format("Roughness {:.2f}   ·   Metal {:.2f}", p.roughness, p.metallic));
            if (m.normal.value) item("Normal map", std::format("{}   ·   Scale {:.2f}", m.normal.value, p.normalScale));
            if (m.orm.value) item("Occlusion / roughness / metal", std::to_string(m.orm.value));
        }
        if (p.emission != std::array<F32, 3>{})
            item("Emission", std::format("{:.2f}  {:.2f}  {:.2f}", p.emission[0], p.emission[1], p.emission[2]));
    }
}
