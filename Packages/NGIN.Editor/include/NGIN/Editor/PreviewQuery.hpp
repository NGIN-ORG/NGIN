#pragma once

#include <NGIN/Scene/SurfaceQuality.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string_view>

namespace NGIN::Assets { class PackView; struct Collision; }
namespace NGIN::Platform { struct InputFrame; }
namespace NGIN::Scene { struct Document; }
namespace NGIN::World { struct Snapshot; }

namespace NGIN::Editor
{
    enum class PreviewView : unsigned { Lit, Normals, Materials, Distance, Levels, SunVisibility, SunCascades, TileGrid };
    enum class PreviewLighting : unsigned { Ambient, Surface, Indirect, Patches, Direct };

    enum class PreviewSampling : unsigned { Off, Spatial, Quality, Supersample };
    enum class PreviewIndirect : unsigned { Off, Surface, Probes, Hybrid, DDGI, SplitRC };
    inline constexpr std::string_view PreviewIndirectNames[]{"off", "surface", "probes", "hybrid", "ddgi", "splitrc"};
    inline constexpr std::string_view PreviewSamplingNames[]{"off", "spatial", "quality", "ssaa"};
    constexpr auto PreviewBit(PreviewIndirect mode) -> unsigned { return 1u << unsigned(mode); }

    struct PreviewRendering
    {
        PreviewIndirect indirect{PreviewIndirect::Surface};
        PreviewSampling aa{PreviewSampling::Spatial};
        bool fixedResolution{};
        unsigned shadowSize{1024}, shadowBudget{512};
        Scene::SurfaceQuality surface{};
        bool operator==(const PreviewRendering&) const = default;
    };

    // Transient view settings, in degrees and linear multipliers. Providers
    // opt in explicitly. The scene and its undo history remain unchanged.
    struct PreviewWeather
    {
        float azimuth{119.f}, elevation{46.f}, intensity{1.f};
        float cloud{.48f}, fog{1.f}, wetness{}, exposure{1.f}, wind{1.f};
        unsigned quality{1};
    };

    struct PreviewDiagnostics
    {
        std::uint64_t cells{}, detailCells{}, trees{}, triangles{}, arenaBytes{}, uploadBytes{}, missed{};
        double gpuUs{-1}; // Negative when timestamps are unavailable.
        // Optional streaming counters from the last rendered frame. The
        // six levels run from the finest pages to the coarsest parents.
        std::array<unsigned,6> levels{};
        unsigned pages{}, pending{}, evictions{}, transitions{}, selected{}, denied{}, proxies{};
        std::uint64_t peakBytes{};
        // Optional per-provider telemetry. Passes belong to one complete GPU
        // frame. Keep the name storage in the ABI, never borrow plugin strings.
        struct Pass { char name[48]{}; double us{}; std::uint32_t queue{}; };
        std::array<Pass, 24> passes{};
        unsigned passCount{};
        std::uint64_t frame{}, gpuFrame{}, draws{}, revision{}, missedTimings{};
        double cpuMs{};
        bool hasDraws{}, hasGpuTimers{};
        const char* provider{}; // Static until provider unload.
    };

    struct PreviewRay
    {
        std::array<double,3> origin, direction; // Unit length, world coordinates.
    };

    struct PreviewHit
    {
        std::uint64_t object{}; // Authoring ID. Zero on a miss.
        std::array<double,3> position{};
        std::uint64_t tree{}; // Optional explicit tree placement ID.
    };

    using PreviewPick = bool (*)(void* context, const PreviewRay&, PreviewHit&) noexcept;

    // Optional project-owned fixed-step behavior. The editor owns the clock,
    // input and frame storage. The callback may update poses in this play
    // snapshot only. It must not retain references or mutate the document.
    struct PreviewStep
    {
        World::Snapshot& snapshot;
        const Assets::PackView& pack;
        const std::filesystem::path& scene;
        const Platform::InputFrame& input;
        bool begin{};
        std::array<float,3> eye{}, forward{};
        const char* status{}; // Borrowed until the next call
        // Live, validated shapes for this pack. Copy during begin. An empty
        // lookup means use the project's default collider for this mesh.
        const void* assets{};
        const Assets::Collision* (*collision)(const void*, std::uint64_t mesh) noexcept{};
        const Scene::Document* document{}; // Borrowed. Copy project data needed beyond the call.
        float elapsed{}; // Elapsed simulation seconds, zero on begin or between ticks.
        bool paused{};
        float fov{}; // Optional vertical field of view, in radians.
    };
    using PreviewPlay = const char* (*)(void* context, PreviewStep&) noexcept;
    using PreviewStop = void (*)(void* context) noexcept;
}
