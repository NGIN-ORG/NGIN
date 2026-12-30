#pragma once

#include <NGIN/Assets/Collision.hpp>
#include <NGIN/Assets/Cook.hpp>
#include <map>
#include <string>

namespace NGIN::Serialization::JSON
{
    class ObjectView;
}

// Host-only. The material and proxy recipe format can be edited and cooked
// without linking a scene, command registry, graphics driver or editor.
namespace NGIN::Assets::Authoring
{
    inline constexpr UIntSize MaxRecipeBytes = 2 * 1024 * 1024;

    // Recipe graphs are folded before the ordinary NGAP cook. Graph nodes,
    // undo history and the inspector's active selection never enter the pack.
    struct SurfaceValue
    {
        std::array<F32, 3> data{};
        bool rgb{};
        explicit SurfaceValue(F32 n = 0) : data{n, n, n} {}
        explicit SurfaceValue(std::array<F32, 3> color) : data(color), rgb(true) {}
    };

    using Values = std::map<std::string, SurfaceValue, std::less<>>;
    struct SurfaceNode
    {
        std::string id, op;
        SurfaceValue value;
        std::vector<std::string> inputs;
    };
    struct SurfaceGraph
    {
        std::vector<SurfaceNode> nodes;
        std::map<std::string, std::string> outputs;
    };

    struct ProxyRecipe
    {
        Assets::CollisionKind kind{Assets::CollisionKind::Box};
        bool moving{}, trigger{};
        UInt32 layer{1}, maxHulls{16}, maxVertices{64};
        std::vector<Assets::CollisionShape> parts;
        [[nodiscard]] auto Options() const -> Assets::CollisionOptions;
    };

    struct AssetRecipe
    {
        Values values;
        std::map<std::string, UInt64> maps;
        std::optional<Assets::MaterialTemplate> shading;
        SurfaceGraph graph;
        std::array<F32, 3> pivot{};
        std::optional<ProxyRecipe> proxy;
        [[nodiscard]] auto SurfaceChanged() const -> bool;
    };

    using Recipes = std::map<UInt64, AssetRecipe>;

    struct BakedAssets
    {
        std::vector<Byte> bytes;
        std::map<UInt64, Assets::Collision> proxies;
    };

    // Throws std::runtime_error for invalid recipes. Decode performs structural
    // checks. Cook resolves inherited values, verifies graph pins and outputs,
    // validates every source reference and fits collision to the edited mesh.
    // Empty result bytes mean reuse the original pack unchanged.
    [[nodiscard]] auto EncodeRecipes(const Recipes&) -> std::string;
    [[nodiscard]] auto DecodeRecipes(std::string_view text) -> Recipes;
    [[nodiscard]] auto CookRecipes(std::span<const Byte> source, const Recipes&) -> BakedAssets;
    void ResetMaterial(AssetRecipe&, std::string_view field);

    auto SurfaceParameters(const Assets::MeshView& mesh) -> Values;
    auto EvaluateGraph(const SurfaceGraph&, const Values& inherited) -> Values;
    auto ResolveSurface(UInt64 id, const Assets::MeshView& source, const AssetRecipe&) -> Assets::MeshOverride;
    auto ReadGraph(const Serialization::JSON::ObjectView&) -> SurfaceGraph;
    auto DescribeGraph(const SurfaceGraph&) -> std::string;
    auto ReadInstance(const Serialization::JSON::ObjectView&, AssetRecipe&) -> void;
    auto DescribeInstance(const AssetRecipe&) -> std::string;
    auto ReadProxy(const Serialization::JSON::ObjectView&) -> ProxyRecipe;
    auto DescribeProxy(const ProxyRecipe&) -> std::string;
    auto DescribeValues(const Values&) -> std::string;
    auto VectorArgs(const Serialization::JSON::ObjectView&, std::string_view key) -> std::array<F32, 3>;
    auto VectorText(Math::Vector3F v) -> std::string;
    auto ShapeName(Assets::CollisionKind) -> std::string_view;
    auto ShaderName(Assets::MaterialTemplate) -> std::string_view;
    auto ValidatePack(std::span<const Byte> bytes) -> Assets::PackView;
}
