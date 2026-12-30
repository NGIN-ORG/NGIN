#pragma once

#include "Commands.hpp"
#include <NGIN/Assets/Recipes.hpp>
#include <deque>
#include <filesystem>

namespace NGIN::Editor
{
    using Assets::Authoring::AssetRecipe;
    using Assets::Authoring::BakedAssets;
    using Assets::Authoring::DescribeGraph;
    using Assets::Authoring::DescribeInstance;
    using Assets::Authoring::DescribeProxy;
    using Assets::Authoring::DescribeValues;
    using Assets::Authoring::EvaluateGraph;
    using Assets::Authoring::ProxyRecipe;
    using Assets::Authoring::ReadGraph;
    using Assets::Authoring::ReadInstance;
    using Assets::Authoring::ReadProxy;
    using Assets::Authoring::Recipes;
    using Assets::Authoring::ResolveSurface;
    using Assets::Authoring::ShaderName;
    using Assets::Authoring::ShapeName;
    using Assets::Authoring::SurfaceGraph;
    using Assets::Authoring::SurfaceNode;
    using Assets::Authoring::SurfaceParameters;
    using Assets::Authoring::SurfaceValue;
    using Assets::Authoring::ValidatePack;
    using Assets::Authoring::Values;
    using Assets::Authoring::VectorArgs;
    using Assets::Authoring::VectorText;

    struct MeshReport
    {
        Assets::MeshInspection mesh;
        struct Level { UInt32 triangles{}; F32 error{}; };
        std::vector<Level> levels;
        UInt32 meshlets{};
        std::string lodError;
    };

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

    void RegisterAssetCommands(CommandRegistry&);
}
