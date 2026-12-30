#include <NGIN/Assets/Recipes.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <set>
#include <stdexcept>

namespace NGIN::Assets::Authoring
{
    namespace
    {
        using Error = std::runtime_error;
        using Shader = Assets::MaterialTemplate;
        auto Fold(const SurfaceNode& node, const std::vector<SurfaceValue>& args) -> SurfaceValue
        {
            const auto need = [&](UIntSize count) {
                if (args.size() != count) throw Error(node.id + " expects " + std::to_string(count) + " inputs");
            };
            const auto expect = [&](bool ok) {
                if (!ok) throw Error(node.id + " has incompatible pins for " + node.op);
            };
            if (node.op == "scalar" || node.op == "color")
            {
                need(0);
                expect(node.value.rgb == (node.op == "color"));
                return node.value;
            }
            if (node.op == "invert") need(1);
            else if (node.op == "mix")
            {
                need(3);
                expect(args[0].rgb == args[1].rgb && !args[2].rgb);
            }
            else if (node.op == "add" || node.op == "multiply" || node.op == "scale")
            {
                need(2);
                expect(node.op == "scale" ? args[0].rgb && !args[1].rgb : args[0].rgb == args[1].rgb);
            }
            else throw Error(node.id + " has unknown operation " + node.op);
            auto value = args[0];
            for (int c = 0; c < 3; ++c)
            {
                auto& n = value.data[c];
                if (node.op == "invert") n = 1 - n;
                else if (node.op == "mix") n = std::lerp(n, args[1].data[c], args[2].data[c]);
                else if (node.op == "add") n += args[1].data[c];
                else n *= args[1].data[c];
                if (!std::isfinite(n)) throw Error(node.id + " overflowed");
            }
            return value;
        }
    }

    auto ShaderName(Shader shader) -> std::string_view
    {
        switch (shader)
        {
        case Shader::Standard: return "standard";
        case Shader::Foliage: return "foliage";
        case Shader::Unlit: return "unlit";
        default: return "palette";
        }
    }

    auto AssetRecipe::SurfaceChanged() const -> bool
    {
        return shading || !maps.empty() || !values.empty() || !graph.outputs.empty() ||
               pivot != std::array<F32, 3>{};
    }

    auto SurfaceParameters(const Assets::MeshView& mesh) -> Values
    {
        const auto& p = mesh.material.parameters;
        return {{"baseColor", SurfaceValue({p.baseColor[0], p.baseColor[1], p.baseColor[2]})},
                {"emission", SurfaceValue(p.emission)}, {"alpha", SurfaceValue(p.baseColor[3])},
                {"roughness", SurfaceValue(p.roughness)}, {"metallic", SurfaceValue(p.metallic)},
                {"normalScale", SurfaceValue(p.normalScale)}, {"occlusion", SurfaceValue(p.occlusion)},
                {"cutoff", SurfaceValue(p.cutoff)}, {"scaleU", SurfaceValue(1)}, {"scaleV", SurfaceValue(1)}};
    }

    auto EvaluateGraph(const SurfaceGraph& graph, const Values& inherited) -> Values
    {
        if (graph.nodes.size() > 64) throw Error("Graph exceeds 64 nodes");
        std::map<std::string, const SurfaceNode*> byName;
        for (const auto& node : graph.nodes)
        {
            if (node.id.empty() || node.id.size() > 48 || node.id.find_first_not_of(
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
                throw Error("Use a short identifier for each node");
            if (!byName.emplace(node.id, &node).second) throw Error("Duplicate node " + node.id);
        }
        Values results;
        std::set<std::string> visiting;
        const auto visit = [&](auto&& recurse, const std::string& id) -> SurfaceValue {
            if (const auto it = results.find(id); it != results.end()) return it->second;
            if (!visiting.insert(id).second) throw Error("Cycle at node " + id);
            const auto it = byName.find(id);
            if (it == byName.end()) throw Error("Unknown node " + id);
            const auto& node = *it->second;
            std::vector<SurfaceValue> args;
            for (const auto& link : node.inputs)
            {
                if (link.starts_with("$"))
                {
                    const auto source = inherited.find(link.substr(1));
                    if (source == inherited.end()) throw Error(id + " references unknown parameter " + link);
                    args.push_back(source->second);
                }
                else args.push_back(recurse(recurse, link));
            }
            auto value = Fold(node, args);
            visiting.erase(id);
            results.emplace(id, value);
            return value;
        };
        for (const auto& node : graph.nodes) visit(visit, node.id);
        for (const auto& [key, id] : graph.outputs)
        {
            const auto param = inherited.find(key);
            if (param == inherited.end()) throw Error("Unknown output " + key);
            if (visit(visit, id).rgb != param->second.rgb)
                throw Error(id + " has incompatible output type for " + key);
        }
        return results;
    }

    auto ResolveSurface(UInt64 id, const Assets::MeshView& source, const AssetRecipe& layer) -> Assets::MeshOverride
    {
        Assets::MeshOverride out{{id}, source.texture, source.material, layer.pivot};
        auto params = SurfaceParameters(source);
        const auto assign = [&](const std::string& key, const SurfaceValue& value, const std::string& from) {
            if (!params.contains(key) || params.at(key).rgb != value.rgb) throw Error("Invalid parameter " + key);
            const auto uv = key == "scaleU" || key == "scaleV";
            const F32 limit = uv ? 1024 : key == "emission" ? 65504 : key == "normalScale" ? 8 : 1;
            for (auto v : value.data)
                if (!(v >= 0 && v <= limit) || (uv && v == 0)) throw Error(from + " is outside range for " + key);
            params.at(key) = value;
        };
        for (const auto& [key, value] : layer.values) assign(key, value, key);
        const auto evaluated = EvaluateGraph(layer.graph, params);
        for (const auto& [key, node] : layer.graph.outputs) assign(key, evaluated.at(node), node);
        auto& m = out.material;
        if (layer.shading) m.shading = *layer.shading;
        if (m.shading == Shader::Palette && (!layer.values.empty() || !layer.graph.outputs.empty() ||
            layer.maps.contains("normal") || layer.maps.contains("orm")))
            m.shading = Shader::Standard;
        auto& p = m.parameters;
        const auto& color = params.at("baseColor").data;
        p.baseColor = {color[0], color[1], color[2], params.at("alpha").data[0]};
        p.emission = params.at("emission").data;
        p.roughness = params.at("roughness").data[0];
        p.metallic = params.at("metallic").data[0];
        p.normalScale = params.at("normalScale").data[0];
        p.cutoff = params.at("cutoff").data[0];
        p.occlusion = params.at("occlusion").data[0];
        out.uvScale = {params.at("scaleU").data[0], params.at("scaleV").data[0]};
        for (const auto& [key, texture] : layer.maps)
        {
            if (key == "texture") out.texture = {texture};
            else if (key == "orm") m.orm = {texture};
            else if (key == "normal") m.normal = {texture};
            else throw Error("Unknown material texture " + key);
        }
        return out;
    }
}
