#pragma once

#include "Commands.hpp"
#include <NGIN/Assets/Collision.hpp>
#include <NGIN/Assets/Cook.hpp>
#include <deque>
#include <filesystem>
#include <map>
#include <optional>

namespace NGIN::Editor
{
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

    struct MeshReport
    {
        Assets::MeshInspection mesh;
        struct Level { UInt32 triangles{}; F32 error{}; };
        std::vector<Level> levels;
        UInt32 meshlets{};
        std::string lodError;
    };

    using Recipes = std::map<UInt64, AssetRecipe>;

    enum class AssetPage { Object, Material, Graph, Mesh };
    enum class AssetField
    {
        Text, Scalar, Map, Shader, Node, Link, Output, NewNode, Proxy, Moving, Pivot, Layer, Trigger,
        AddPart, Part, Dimension, Radius, Enable, Sensor, PartLayer, Limit, Probe
    };
    struct CollisionProbe
    {
        Math::Vector3F origin{}, end{}, delta{};
        F32 radius{};
        Assets::CollisionQuery hit;
    };
    struct AssetRow
    {
        std::string label, value;
        AssetField field{};
        std::string key;
        int component{};
        bool changed{};
    };
    struct AssetInspector
    {
        AssetPage page{};
        UInt64 mesh{};
        std::vector<AssetRow> rows;
        std::array<F32,2> uv{1,1};
        std::optional<CollisionProbe> probe;
        void Refresh(const Controller& app);
        void Adjust(Controller& app, UInt64 id);
    };
    struct BakedAssets
    {
        std::vector<Byte> bytes;
        std::map<UInt64, Assets::Collision> proxies;
    };

    class AssetRecipes
    {
    public:
        void Open(const std::filesystem::path& scene, std::span<const Byte> source);
        void Reimport(std::span<const Byte> source);
        [[nodiscard]] auto View(std::span<const Byte> source) const -> Assets::PackView;
        [[nodiscard]] auto Get(UInt64 id) const -> const AssetRecipe&;
        [[nodiscard]] auto Collision(UInt64 id) const -> const Assets::Collision*;
        [[nodiscard]] auto Inspect(UInt64 id, const Assets::MeshView& mesh) const -> const MeshReport&;
        void Set(std::span<const Byte> source, UInt64 id, AssetRecipe recipe);
        void Step(std::span<const Byte> source, bool forward);
        void Save();
        void Bake(std::span<const Byte> source) const;
        [[nodiscard]] auto Dirty() const -> bool { return m_last != m_saved; }
        [[nodiscard]] auto CanUndo() const -> bool { return !m_past.empty(); }
        [[nodiscard]] auto CanRedo() const -> bool { return !m_future.empty(); }
        [[nodiscard]] auto Count() const -> UIntSize { return m_book.size(); }
        [[nodiscard]] auto Diagnostic() const -> const std::string& { return m_diagnostic; }

    private:
        Recipes m_book;
        BakedAssets m_baked;
        struct Revision { Recipes book; std::string text; };
        std::deque<Revision> m_past, m_future;
        std::filesystem::path m_scene;
        std::string m_saved, m_last, m_diagnostic;
        std::optional<std::string> m_original;
        mutable MeshReport m_inspection;
        mutable UInt64 m_mesh{}, m_revision{};
    };

    auto SurfaceParameters(const Assets::MeshView& mesh) -> Values;
    auto EvaluateGraph(const SurfaceGraph&, const Values& inherited) -> Values;
    auto ResolveSurface(UInt64 id, const Assets::MeshView& source, const AssetRecipe&) -> Assets::MeshOverride;
    auto ReadGraph(const Arguments&) -> SurfaceGraph;
    auto DescribeGraph(const SurfaceGraph&) -> std::string;
    auto ReadInstance(const Arguments&, AssetRecipe&) -> void;
    auto DescribeInstance(const AssetRecipe&) -> std::string;
    auto ReadProxy(const Arguments&) -> ProxyRecipe;
    auto DescribeProxy(const ProxyRecipe&) -> std::string;
    auto DescribeValues(const Values&) -> std::string;
    auto VectorArgs(const Arguments&, std::string_view key) -> std::array<F32, 3>;
    auto VectorText(Math::Vector3F v) -> std::string;
    auto ShapeName(Assets::CollisionKind) -> std::string_view;
    auto ShaderName(Assets::MaterialTemplate) -> std::string_view;
    auto ValidatePack(std::span<const Byte> bytes) -> Assets::PackView;
    void RegisterAssetCommands(CommandRegistry&);
}
