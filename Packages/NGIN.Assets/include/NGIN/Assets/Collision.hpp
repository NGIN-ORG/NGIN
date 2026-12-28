#pragma once

#include <NGIN/Assets/Meshlets.hpp>
#include <NGIN/Math/AffineMatrix.hpp>
#include <optional>
#include <vector>

namespace NGIN::Assets
{
    enum class CollisionKind { Box, Sphere, Capsule, Hull, Compound, Triangles, Custom };

    struct MeshInspection
    {
        Math::Vector3F minimum{}, maximum{};
        UInt32 vertices{}, triangles{}, materials{}, boundaryEdges{}, nonManifoldEdges{}, inconsistentEdges{};
        UInt32 degenerateTriangles{}, uvDegenerates{};
        UInt64 bytes{};
        CollisionKind suggested{CollisionKind::Box};
    };

    using InspectionResult = Utilities::Expected<MeshInspection, std::string_view>;
    [[nodiscard]] auto InspectMesh(IndexedGeometry) -> InspectionResult;
    [[nodiscard]] auto InspectMesh(const MeshView&) -> InspectionResult;

    /// A single shape in metres. Capsule endpoints a and b are the centres of
    /// its hemispheres. Hull and Triangles use a local triangle list. The id,
    /// layer and flags belong to the author and survive a custom recipe cook.
    struct CollisionShape
    {
        CollisionKind kind{CollisionKind::Box};
        Math::Vector3F minimum{}, maximum{}, a{}, b{};
        F32 radius{};
        std::vector<Math::Vector3F> vertices;
        std::vector<UInt32> indices;
        UInt64 id{};
        UInt32 layer{1};
        bool trigger{}, enabled{true};
    };

    [[nodiscard]] auto CollisionBox(Math::Vector3F minimum, Math::Vector3F maximum) -> CollisionShape;
    [[nodiscard]] auto CollisionSphere(Math::Vector3F center, F32 radius) -> CollisionShape;
    [[nodiscard]] auto CollisionCapsule(Math::Vector3F a, Math::Vector3F b, F32 radius) -> CollisionShape;

    struct CollisionOptions
    {
        CollisionKind kind{CollisionKind::Box};
        bool moving{};
        Math::Vector3F scale{1,1,1};
        UInt32 maxHulls{16}, maxVertices{64};
        std::span<const CollisionShape> custom{};
        UInt32 layer{1};
        bool trigger{};
    };

    struct CollisionStats
    {
        UInt32 vertices{}, triangles{}; // Explicit proxy geometry only
        UInt64 bytes{}; // Shape records and active vertex/index storage
        F32 fitError{}; // Largest vertex or triangle-centroid clearance in a single auto-fit proxy (metres)
    };

    struct Collision
    {
        std::vector<CollisionShape> shapes;
        CollisionStats stats;
    };

    using CollisionResult = Utilities::Expected<Collision, std::string_view>;
    [[nodiscard]] auto BuildCollision(IndexedGeometry, CollisionOptions = {}) -> CollisionResult;
    [[nodiscard]] auto BuildCollision(const MeshView&, CollisionOptions = {}) -> CollisionResult;

    /// Optional sidecar tied to one cooked source mesh. No graph, editor or
    /// physics world is needed to validate the record and load its shapes.
    [[nodiscard]] auto CookCollision(const PackView&, AssetId, CollisionOptions = {})
        -> Utilities::Expected<std::vector<Byte>, std::string_view>;
    [[nodiscard]] auto ReadCollision(const PackView&, AssetId, std::span<const Byte>) -> CollisionResult;

    /// Returns an independent copy. Rotated boxes become exact hulls.
    /// Nonuniform scales and shears conservatively enlarge round radii.
    [[nodiscard]] auto TransformCollision(const Collision&, const Math::AffineMatrix3D&) -> CollisionResult;
    [[nodiscard]] auto TransformCollision(const Collision&, const Math::AffineMatrix3F&) -> CollisionResult;

    struct CollisionFilter
    {
        UInt32 layerMask{~UInt32{}};
        bool includeTriggers{};
    };

    struct CollisionHit
    {
        F32 fraction{}; // 0 at initial overlap, 1 at the end of delta
        Math::Vector3F point{}, normal{}; // Surface point and outward normal
        UInt32 shape{}; // Index into Collision::shapes
    };

    /// Displacements are finite segments, not unit directions. Supply the
    /// relative displacement for a translating obstacle. All coordinates must
    /// be in the same frame. Static triangles are two-sided surfaces.
    using CollisionQuery = std::optional<CollisionHit>;
    [[nodiscard]] auto SweepCapsule(const CollisionShape&, Math::Vector3F a, Math::Vector3F b, F32 radius,
                                    Math::Vector3F delta, CollisionFilter = {}) -> CollisionQuery;
    [[nodiscard]] auto SweepCapsule(const Collision&, Math::Vector3F a, Math::Vector3F b, F32 radius,
                                    Math::Vector3F delta, CollisionFilter = {}) -> CollisionQuery;
    [[nodiscard]] auto Raycast(const CollisionShape&, Math::Vector3F origin, Math::Vector3F delta,
                              CollisionFilter = {}) -> CollisionQuery;
    [[nodiscard]] auto Raycast(const Collision&, Math::Vector3F origin, Math::Vector3F delta,
                              CollisionFilter = {}) -> CollisionQuery;
}
