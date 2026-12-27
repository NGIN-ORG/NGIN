#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Math/Vector.hpp>

namespace NGIN::Assets
{
    /// Vertex IDs address the original vertex stream, including any seam duplicates.
    /// Supply either one material per triangle or a single default material.
    struct IndexedGeometry
    {
        std::span<const Math::Vector3F> positions;
        std::span<const UInt32> indices;
        std::span<const UInt64> materials{};
        UInt64 defaultMaterial{};
    };

    struct MeshletOptions
    {
        UInt32 maxVertices{64}, maxTriangles{124}, maxLevels{4};
        F32 deformation{}; // Maximum object-space displacement of any vertex in metres.
    };

    /// One material and one conservative AABB for every level of this patch.
    /// Adjacent patches can select different levels. Their border edges stay fixed.
    struct Meshlet
    {
        UInt64 material;
        Math::Vector3F minimum, maximum;
        UInt32 firstLevel, levelCount;
    };

    struct MeshletLevel
    {
        UInt32 firstVertex, vertexCount, firstIndex, indexCount;
        F32 error; // Absolute conservative displacement from the full-resolution mesh.
    };

    /// Each patch starts at full resolution. Both index streams use the same
    /// offsets and triangle order. vertices[firstVertex + localIndices[i]]
    /// equals indices[i] for every corner of that level.
    struct MeshletSet
    {
        Containers::Vector<Meshlet> meshlets;
        Containers::Vector<MeshletLevel> levels;
        Containers::Vector<UInt32> vertices, indices;
        Containers::Vector<UInt8> localIndices;
    };

    using MeshletResult = Utilities::Expected<MeshletSet, std::string_view>;

    [[nodiscard]] auto BuildMeshlets(IndexedGeometry, MeshletOptions = {}) -> MeshletResult;
    [[nodiscard]] auto BuildMeshlets(const MeshView&, MeshletOptions = {}) -> MeshletResult;

    /// A sidecar records a partition and directed collapses for one exact mesh
    /// revision. The source pack is unchanged and remains the vertex authority.
    [[nodiscard]] auto CookMeshlets(const PackView&, AssetId, MeshletOptions = {})
        -> Utilities::Expected<Containers::Vector<Byte>, std::string_view>;
    [[nodiscard]] auto ReadMeshlets(const PackView&, AssetId, std::span<const Byte> sidecar) -> MeshletResult;
}
