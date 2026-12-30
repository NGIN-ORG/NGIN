#pragma once

#include <NGIN/Renderer/ViewPipeline.hpp>

#include <array>
#include <span>
#include <vector>

namespace NGIN::Renderer::Terrain
{
    struct Geometry;
    using Point = std::array<float, 3>;

    using TraceMode = NGIN::Renderer::Traversal;
    enum class LightingView
    {
        Ambient,
        Surface,
        Indirect,
        Patches,
        Direct,
        Reference,
        Missing,
        Rejection,
        Confidence,
        Bias
    };

    struct LocalLight
    {
        Point position{};
        float range{};
        Point intensity{};
        float radius{.15f};
        bool operator==(const LocalLight&) const = default;
    };

    // Keep an independent budget for each method while switching in a live
    // view. A patch override must not change the surface leg of Hybrid.
    struct SurfaceBudget
    {
        unsigned rays{4}, history{96};
        bool settle{};
    };

    struct Lighting
    {
        LightingView view{LightingView::Ambient};
        TraceMode trace{TraceMode::Automatic};
        NGIN::Renderer::IndirectMode indirect{NGIN::Renderer::IndirectMode::SurfaceCache};
        unsigned probeRays{64}, probeDensity{1};
        float hybridDetail{.80f};
        float leafTransmission{.5f}; // Fraction of crown irradiance from the opposite hemisphere.
        unsigned giDiagnostic{};
        unsigned splitRays{8};
        bool splitMerge{true}, splitContact{};
        unsigned probeBudget{1024}, probeLevels{3};
        bool probeScroll{true}, probeRelocate{true}, probeClassify{true}, probeDirectional{true}, probeRefine{};
        bool tracedLocal{true};
        unsigned rays{4}, bounces{2}, capacity{131072}, stillRays{}, history{96};
        float lamps{1}, emission{1};
        bool sphereEmitters{};
        bool bounceCache{true}, stochasticGather{true};
        bool adaptive{true}, adaptiveFilter{true}, adaptiveDetail{true}, guiding{true}, interleave{true};
        bool quarterResolution{}, repair{};
        bool settle{};
        std::array<LocalLight, 4> lights{};
        void SelectBudget(SurfaceBudget patches, SurfaceBudget other = {})
        {
            const auto budget = indirect == IndirectMode::SurfaceCache ? patches : other;
            rays = budget.rays;
            history = budget.history;
            settle = budget.settle;
        }
        auto StillPaths(bool hardware) const -> unsigned { return stillRays ? stillRays : hardware ? 32u : 8u; }
        auto AdaptivePaths(bool hardware) const -> bool
        {
            // An explicit --rays budget applies even to newly exposed surfaces.
            return adaptive && hardware && history > 1 && !stillRays && view != LightingView::Direct;
        }
        auto WarmupPaths(bool hardware) const -> unsigned
        {
            return AdaptivePaths(hardware) && rays == 4 ? 8u : 0u;
        }
        auto ReuseBounces() const -> bool
        {
            return bounceCache && history > 1 && bounces > 1 &&
                   (view == LightingView::Surface || view == LightingView::Indirect);
        }
    };

    // Triangle order is shared with the hardware instance. Software traversal
    // uses preorder nodes and skips the entire subtree on a box miss.
    struct RayTriangle
    {
        Point a;
        float emissive;
        Point edge1;
        float red;
        Point edge2;
        float green;
        Point normal;
        float blue;
    };
    struct RayNode
    {
        Point lower;
        unsigned next;
        Point upper;
        unsigned first;
    };
    static_assert(sizeof(RayTriangle) == 64 && sizeof(RayNode) == 32 && sizeof(LocalLight) == 32);

    // One world-space column per square metre. Intersecting crowns add
    // optical depth. Their vertical spans are merged for the coarse lookup.
    struct CanopyColumn
    {
        float bottom{}, top{}, opticalDepth{}, extinction{};
    };
    static_assert(sizeof(CanopyColumn) == 16);

    struct CanopyGrid
    {
        float x{}, z{};
        unsigned side{};
        std::vector<CanopyColumn> columns;
    };

    struct RayScene
    {
        std::vector<RayTriangle> triangles;
        std::vector<RayNode> nodes;
        CanopyGrid canopy;

        void Append(const Geometry& geometry);
        void Build();
        [[nodiscard]] auto Vertices() const -> std::vector<Point>;
    };
} // namespace NGIN::Renderer::Terrain
