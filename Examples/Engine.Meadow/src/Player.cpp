#include "Player.hpp"
#include "Architecture.hpp"
#include "FrameProfile.hpp"
#include "Game.hpp"
#include "Geometry.hpp"
#include "Renderer.hpp"
#include "Ravine.hpp"
#include "Basin.hpp"
#include "TileStream.hpp"
#include "WorldCook.hpp"
#include "WorldEffects.hpp"
#include "Chapel.hpp"
#include "Sponza.hpp"
#include "ProbeRoom.inl"

#include <NGIN/Graphics/Backend/Vulkan.hpp>
#include <NGIN/Graphics/DiagnosticLog.hpp>
#include <NGIN/Hashing/FNV.hpp>
#include <NGIN/IO/FileView.hpp>
#include <NGIN/Renderer/FrameHud.hpp>
#include <NGIN/Scene/PostProcessingFields.hpp>
#ifdef _WIN32
#include <NGIN/Graphics/Backend/D3D12.hpp>
#endif
#include <NGIN/Platform/Window.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace Meadow
{
    namespace
    {
        namespace G = NGIN::Graphics;
        namespace R = NGIN::Renderer;
        namespace P = NGIN::Platform;
        using Clock = std::chrono::steady_clock;
        using Key = P::Key;
        using Snapshot = NGIN::World::Snapshot;
        using Landscape = NGIN::Scene::Landscape;
        using NGIN::Renderer::StatsView;
        using Pack = NGIN::Assets::PackView;
        constexpr unsigned Warmup = 8;
        constexpr unsigned FlightSeconds = 18;

        auto IndirectName(const Lighting& lighting) -> const char*
        {
            switch (lighting.indirect)
            {
            case R::IndirectMode::DDGI: return "DDGI";
            case R::IndirectMode::SplitRC: return lighting.splitMerge ? "Split RC" : "Unsplit control";
            case R::IndirectMode::Hybrid: return "Hybrid GI";
            case R::IndirectMode::IrradianceProbes: return "Irradiance probes";
            case R::IndirectMode::SurfaceCache: return "Surface cache";
            default: return "Direct";
            }
        }

        constexpr std::array ContactNames{"off", "gtao", "filtered", "visibility", "ssilvb"};

        struct Options
        {
            G::DeviceDesc device{};
#ifdef _WIN32
            bool d3d{true};
#endif
            bool replay{}, verify{}, supersample{};
            std::filesystem::path scene, capture, hdr, trace, effects, save{"alder.save"};
            std::filesystem::path cook, baked;
            std::string worldName{"Alder Basin"};
            CookSettings cookSettings;
            bool configureCook{};
            std::string_view shot, probeRoom;
            unsigned width{1600}, height{900}, frames{}, benchmark{}, shadow{2048}, filmRate{};
            unsigned sequence{};
            float slide{}, rise{}, turn{}, sunSweep{};
            bool switchEmission{}, switchDoor{};
            std::string_view sequencePath{"linear"};
            float advance{};
            float time{};
            Weather weather;
            std::optional<R::Antialias> sampling;
            Lighting lighting;
            std::string_view giProfile{"balanced"};
            bool sponza{}, timings{}, disableTimings{};
            std::optional<StatsView> stats;
            float door{.76f};
            auto Demo() const -> bool { return sponza || stream.chapel; }
            auto EmissionGallery() const -> bool { return sponza && (shot == "emission" || shot == "shadows"); }
            float progress{};
            bool world{}, custom{}, configured{};
            bool reverse{}, drops{};
            unsigned laps{1};
            float x{}, z{}, altitude{1.62f}, yaw{}, pitch{-.13f};
            unsigned overlay{};
            StreamSettings stream{};
            const Landscape* edits{};
            std::optional<NGIN::Scene::CameraKey> initial;
            auto Large() const -> bool { return stream.size != LandscapeSize::Sector; }
            auto DirectedFlight() const -> bool
            {
                return edits && edits->world.id && edits->camera.Size() && shot == "flight";
            }
            auto Duration() const -> unsigned
            {
                if (DirectedFlight())
                    return std::max(1u, unsigned((edits->camera[edits->camera.Size() - 1].tick + 59) / 60));
                return world ? 90u : FlightSeconds;
            }
            auto LimitX() const -> float { return !world ? 127.f : Large() ? 1535.f : 511.f; }
            auto LimitZ() const -> float { return !world ? 127.f : Large() ? 2559.f : 511.f; }
            auto Floor(float px, float pz) const -> float
            {
                if (sponza)
                    return 0;
                if (stream.chapel && ChapelFootprint(px, pz))
                    return ChapelY;
                if (stream.baked && std::abs(px) <= LimitX() + 1 && std::abs(pz) <= LimitZ() + 1)
                    return stream.baked->Height(px, pz);
                if (edits && edits->world.id)
                    return BasinHeight(px, pz, *edits);
                if (edits)
                    return std::max(0.f, BasinHeight(px, pz, *edits));
                return std::max(0.f, world ? BasinHeight(px, pz) : RavineGround(px, pz));
            }
            auto Camera(float at) const -> NGIN::Scene::CameraKey
            {
                if (custom)
                    return {0, x, Floor(x, z) + altitude, z, yaw, pitch, 1.08f};
                if (!probeRoom.empty()) return ProbeRoomCamera();
                if (initial) return *initial;
                if (DirectedFlight())
                    return edits->CameraAt(double(at) * edits->camera[edits->camera.Size() - 1].tick);
                if (stream.chapel)
                    return ChapelCamera(shot);
                if (sponza)
                {
                    if (shot == "emission")
                        return {0, -9.6f, 1.52f, 3.96f, 1.57f, -.043f, 1.08f};
                    if (shot == "shadows")
                        return {0, 11.46f, 1.52f, -.17f, -94.42f * .017453293f, -4.4f * .017453293f, 1.08f};
                    if (shot == "gallery")
                        return {0, -8.7f, 5.7f, 3.8f, 1.0472f, -.192f, 1.17f};
                    if (shot == "arcade")
                        return {0, -11.2f, 1.6f, -1.05f, 1.623f, .157f, 1.15f};
                    return {0, 9.7f, 1.53f, -.5f, -1.55334f, .192f, 1.15f};
                }
                auto pose = world ? BasinCamera(shot, at, Large()) : RavineCamera(shot, at);
                if (edits && (edits->world.id || edits->strokes.Size()))
                    pose.y += Floor(pose.x, pose.z) - std::max(0.f, BasinHeight(pose.x, pose.z));
                return pose;
            }
        };

        template <class T> auto Number(std::string_view text, T minimum, T maximum) -> T
        {
            T value{};
            auto end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, value);
            if (result.ec != std::errc{} || result.ptr != end || !(value >= minimum && value <= maximum))
                throw std::runtime_error("Invalid numeric option " + std::string(text));
            return value;
        }

        auto Parse(int argc, char** argv, const std::filesystem::path& directory,
                   const NGIN::Scene::Document& doc) -> Options
        {
            Options o;
            const auto interior = InteriorOf(doc);
            const bool authoredRoom = interior != Interior::None;
            // Apply demo defaults first so explicit switches always win.
            for (int i = 0; i + 1 < argc; ++i)
                if ((!i && authoredRoom) || (i && std::string_view(argv[i]) == "--demo"))
                {
                    const std::string_view name = i ? argv[i + 1] :
                        (interior == Interior::Sponza ? "sponza" : "chapel");
                    if (o.Demo() || (name != "sponza" && name != "chapel"))
                        throw std::runtime_error("Choose one demo, sponza or chapel");
                    o.sponza = name == "sponza";
                    o.stream.chapel = o.world = !o.sponza;
                    o.lighting.view = LightingView::Surface;
                    o.weather.azimuth = o.sponza ? 78.f : 116.f;
                    o.weather.elevation = o.sponza ? 69.f : 32.f;
                    o.weather.cloud = .18f;
                    o.weather.exposure = o.sponza ? 1.95f : 1.55f;
                    o.weather.fog = o.sponza ? 0.f : .58f;
                    o.weather.reflections = false;
                    if (!o.sponza && !authoredRoom)
                    {
                        o.lighting.lights = {LocalLight{{261.55f, 70.24f, 250.2f}, 6, {2.8f, 1.04f, .25f}, .32f},
                                             LocalLight{{264.45f, 70.24f, 250.2f}, 6, {2.8f, 1.04f, .25f}, .32f},
                                             LocalLight{{259.5f, 71, 258.1f}, 5, {1.9f, .63f, .13f}, .31f},
                                             LocalLight{{266.5f, 71, 258.1f}, 5, {1.9f, .63f, .13f}, .31f}};
                    }
                }
            bool overrideBudget{}, overrideDetail{}, overrideTextures{}, overrideGrass{}, overrideShadow{},
                overrideSun{};
            unsigned explicitBounces{}, explicitPatches{};
            o.weather.display.post = doc.postProcessing;
            o.weather.localLights = {doc.lights.data(), doc.lights.Size()};
            bool overrideResolution{}, explicitView{}, explicitContact{};
            std::optional<R::IndirectMode> indirect;
            bool explicitDetail{}, explicitDoor{}, ddgiOptions{}, splitOptions{};
            R::Pipeline pipeline{.local = (authoredRoom || !o.weather.localLights.empty())
                                               ? R::LocalMode::Clustered : R::LocalMode::Traced};
            StreamSettings preset;
            unsigned presetShadow = o.shadow;
            o.scene = directory / "alder.scene.json";
            for (int i = 1; i < argc; ++i)
            {
                const std::string_view flag = argv[i];
                const auto next = [&] {
                    if (++i >= argc || !*argv[i])
                        throw std::runtime_error("Missing value for " + std::string(flag));
                    return argv[i];
                };
                const auto choice = [&](std::string_view enabled, std::string_view disabled)
                {
                    const std::string_view value = next();
                    if (value != enabled && value != disabled)
                        throw std::runtime_error("Choose " + std::string(enabled) + " or " + std::string(disabled) +
                                                 " for " + std::string(flag));
                    return value == enabled;
                };
                if (flag == "--vulkan")
                {
#ifdef _WIN32
                    o.d3d = false;
#endif
                }
#ifdef _WIN32
                else if (flag == "--d3d12")
                    o.d3d = true;
#endif
                else if (flag == "--demo")
                    (void)next();
                else if (flag == "--indirect")
                    indirect = R::ParseIndirect(next());
                else if (flag == "--local")
                    pipeline.local = R::ParseLocal(next());
                else if (flag == "--probe-room")
                    o.probeRoom = next();
                else if (flag == "--probe-budget" || flag == "--probe-levels" || flag == "--probe-scroll" ||
                         flag == "--probe-relocate" || flag == "--probe-classify" || flag == "--probe-directional" ||
                         flag == "--probe-refine")
                {
                    ddgiOptions = true;
                    if (flag == "--probe-budget")
                        o.lighting.probeBudget = Number(next(), 1u, 30720u);
                    else if (flag == "--probe-levels")
                        o.lighting.probeLevels = Number(next(), 1u, 3u);
                    else if (flag == "--probe-scroll")
                        o.lighting.probeScroll = choice("on", "off");
                    else if (flag == "--probe-relocate")
                        o.lighting.probeRelocate = choice("on", "off");
                    else if (flag == "--probe-classify")
                        o.lighting.probeClassify = choice("on", "off");
                    else if (flag == "--probe-refine")
                        o.lighting.probeRefine = choice("on", "off");
                    else
                        o.lighting.probeDirectional = choice("on", "off");
                }
                else if (flag == "--split-rays" || flag == "--split-merge" || flag == "--split-contact")
                {
                    splitOptions = true;
                    if (flag == "--split-rays")
                        o.lighting.splitRays = Number(next(), 1u, 64u);
                    else if (flag == "--split-contact")
                        o.lighting.splitContact = choice("on", "off");
                    else
                        o.lighting.splitMerge = choice("on", "off");
                }
                else if (flag == "--gi-debug")
                {
                    const std::string_view value = next();
                    constexpr std::string_view names[]{"off", "probe", "patch", "weight", "strongest", "rejection",
                                                       "backfaces", "validity", "age", "clamp", "segments", "mix", "result",
                                                       "shading-bias", "ignore-validity", "fixed-weight"};
                    constexpr std::string_view fields[]{"levels", "age", "relocation", "visibility", "confidence"};
                    constexpr std::string_view split[]{"exact", "near", "mid", "far", "coverage", "transmittance",
                                                        "cells", "occupancy"};
                    if (auto it = std::ranges::find(names, value); it != std::end(names))
                        o.lighting.giDiagnostic = unsigned(it - std::begin(names));
                    else if (auto field = std::ranges::find(fields, value); field != std::end(fields))
                        o.lighting.giDiagnostic = 20 + unsigned(field - std::begin(fields));
                    else if (auto part = std::ranges::find(split, value); part != std::end(split))
                        o.lighting.giDiagnostic = 40 + unsigned(part - std::begin(split));
                    else
                        throw std::runtime_error("Unknown --gi-debug view");
                }
                else if (flag == "--hybrid-detail")
                {
                    o.lighting.hybridDetail = Number(next(), 0.f, 1.f);
                    explicitDetail = true;
                }
                else if (flag == "--probe-density")
                    o.lighting.probeDensity = Number(next(), 1u, 2u);
                else if (flag == "--probe-rays")
                    o.lighting.probeRays = Number(next(), 16u, 512u);
                else if (flag == "--shadow-size")
                    pipeline.shadowResolution = Number(next(), 512u, 2048u);
                else if (flag == "--shadow-budget")
                    pipeline.shadowBudget = Number(next(), 0u, 8u);
                else if (flag == "--fixed-shadows")
                    pipeline.softShadows = false;
                else if (flag == "--gi")
                {
                    explicitView = true;
                    std::string_view mode = next();
                    if (mode == "ambient")
                        o.lighting.view = LightingView::Ambient;
                    else if (mode == "surface")
                        o.lighting.view = LightingView::Surface;
                    else if (mode == "indirect")
                        o.lighting.view = LightingView::Indirect;
                    else if (mode == "patches")
                        o.lighting.view = LightingView::Patches;
                    else if (mode == "direct")
                        o.lighting.view = LightingView::Direct;
                    else if (mode == "reference")
                        o.lighting.view = LightingView::Reference;
                    else if (mode == "missing")
                        o.lighting.view = LightingView::Missing;
                    else if (mode == "rejection")
                        o.lighting.view = LightingView::Rejection;
                    else if (mode == "confidence")
                        o.lighting.view = LightingView::Confidence;
                    else if (mode == "bias")
                        o.lighting.view = LightingView::Bias;
                    else
                        throw std::runtime_error("Choose ambient, surface, indirect, patches, direct, reference, "
                                                 "missing, rejection, confidence or bias for --gi");
                }
                else if (flag == "--tracer" || flag == "--traversal")
                    o.lighting.trace = R::ParseTraversal(next());
                else if (flag == "--gi-profile")
                {
                    o.giProfile = next();
                    if (!overrideResolution)
                        o.lighting.quarterResolution = o.giProfile == "performance";
                    const auto budget = [&](unsigned rays, unsigned bounces, unsigned patches)
                    {
                        o.lighting.rays = rays;
                        o.lighting.bounces = bounces;
                        o.lighting.capacity = patches;
                    };
                    if (o.giProfile == "performance")
                        budget(2, 1, 65536);
                    else if (o.giProfile == "balanced")
                        budget(4, 2, 131072);
                    else if (o.giProfile == "high")
                        budget(8, 2, 131072);
                    else if (o.giProfile == "ultra")
                        budget(12, 3, 131072);
                    else
                        throw std::runtime_error("Choose performance, balanced, high or ultra for --gi-profile");
                }
                else if (flag == "--rays")
                    o.lighting.stillRays = Number(next(), 1u, 64u);
                else if (flag == "--adaptive")
                    o.lighting.adaptive = choice("on", "off");
                else if (flag == "--history")
                    o.lighting.history = Number(next(), 1u, 96u);
                else if (flag == "--filter")
                    o.lighting.adaptiveFilter = choice("adaptive", "fixed");
                else if (flag == "--surface-filter")
                {
                    const std::string_view mode = next();
                    using Filter = Weather::SurfaceFilter;
                    if (mode == "stable") o.weather.surfaceFilter = Filter::Stable;
                    else if (mode == "spatial") o.weather.surfaceFilter = Filter::Spatial;
                    else if (mode == "original") o.weather.surfaceFilter = Filter::Original;
                    else throw std::runtime_error("Choose original, spatial or stable for --surface-filter");
                }
                else if (flag == "--patch-detail")
                    o.lighting.adaptiveDetail = choice("adaptive", "fixed");
                else if (flag == "--guiding")
                    o.lighting.guiding = choice("on", "off");
                else if (flag == "--leaf-transmission")
                    o.lighting.leafTransmission = Number(next(), 0.f, 1.f);
                else if (flag == "--gi-repair")
                    o.lighting.repair = choice("on", "off");
                else if (flag == "--local-sampling")
                    o.lighting.interleave = choice("auto", "dense");
                else if (flag == "--gi-resolution")
                {
                    o.lighting.quarterResolution = choice("quarter", "half");
                    overrideResolution = true;
                }
                else if (flag == "--bounce-cache")
                    o.lighting.bounceCache = choice("on", "off");
                else if (flag == "--gather")
                    o.lighting.stochasticGather = choice("stochastic", "grid");
                else if (flag == "--bounces")
                    explicitBounces = Number(next(), 1u, 4u);
                else if (flag == "--patches")
                    explicitPatches = Number(next(), 16384u, 524288u);
                else if (flag == "--lamps")
                    o.lighting.lamps = Number(next(), 0.f, 10.f);
                else if (flag == "--emission")
                    o.lighting.emission = Number(next(), 0.f, 10.f);
                else if (flag == "--door")
                {
                    explicitDoor = true;
                    o.door = Number(next(), 0.f, 1.f);
                }
                else if (flag == "--gpu-timings")
                    o.timings = true;
                else if (flag == "--no-gpu-timings")
                    o.disableTimings = true;
                else if (flag == "--stats")
                {
                    const std::string_view mode = next();
                    if (mode == "compact")
                        o.stats = StatsView::Compact;
                    else if (mode == "graph")
                        o.stats = StatsView::Graph;
                    else if (mode == "off")
                        o.stats = StatsView::Off;
                    else
                        throw std::runtime_error("Choose compact, graph or off for --stats");
                }
                else if (flag == "--validation")
                    o.device.validation = true;
                else if (flag == "--allow-software")
                    o.device.allowSoftware = true;
                else if (flag == "--scene")
                {
                    o.scene = next();
                    o.stream.authored = !authoredRoom;
                }
                else if (flag == "--pack")
                    (void)next();
                else if (flag == "--effects")
                    o.effects = next();
                else if (flag == "--cook-world")
                    o.cook = next();
                else if (flag == "--baked-world")
                    o.baked = next();
                else if (flag == "--cook-workers")
                {
                    o.configureCook = true;
                    o.cookSettings.workers = Number(next(), 1u, 16u);
                }
                else if (flag == "--cook-budget-mib")
                {
                    o.configureCook = true;
                    o.cookSettings.budgetMiB = Number(next(), 1u, 65536u);
                }
                else if (flag == "--save")
                    o.save = next();
                else if (flag == "--capture")
                    o.capture = next();
                else if (flag == "--film")
                    o.filmRate = Number(next(), 1u, 120u);
                else if (flag == "--sequence")
                    o.sequence = Number(next(), 2u, 600u);
                else if (flag == "--advance")
                    o.advance = Number(next(), 0.f, 30.f);
                else if (flag == "--sequence-path")
                {
                    o.sequencePath = next();
                    if (o.sequencePath != "linear" && o.sequencePath != "reverse" && o.sequencePath != "cut")
                        throw std::runtime_error("Choose linear, reverse or cut for --sequence-path");
                }
                else if (flag == "--switch-door")
                    o.switchDoor = true;
                else if (flag == "--history-view")
                {
                    const std::string_view mode = next();
                    if (mode == "weight")
                        o.stream.historyView = 1;
                    else if (mode == "rejection")
                        o.stream.historyView = 2;
                    else
                        throw std::runtime_error("Choose weight or rejection for --history-view");
                }
                else if (flag == "--legacy-history")
                    o.stream.reactive = false;
                else if (flag == "--slide")
                    o.slide = Number(next(), -10.f, 10.f);
                else if (flag == "--rise")
                    o.rise = Number(next(), -10.f, 10.f);
                else if (flag == "--turn")
                    o.turn = Number(next(), -360.f, 360.f);
                else if (flag == "--sun-sweep")
                    o.sunSweep = Number(next(), -360.f, 360.f);
                else if (flag == "--switch-emission")
                    o.switchEmission = true;
                else if (flag == "--shot")
                    o.shot = next();
                else if (flag == "--trace")
                    o.trace = next();
                else if (flag == "--reverse")
                    o.reverse = true;
                else if (flag == "--drops")
                    o.drops = true;
                else if (flag == "--laps")
                    o.laps = Number(next(), 1u, 500u);
                else if (flag == "--world")
                {
                    if (o.Demo())
                        throw std::runtime_error("Use --world or --demo separately");
                    o.world = true;
                    const std::string_view mode = next();
                    if (mode == "sector")
                        o.stream.size = LandscapeSize::Sector;
                    else if (mode == "reach")
                        o.stream.size = LandscapeSize::Reach;
                    else if (mode == "stress")
                        o.stream.size = LandscapeSize::Stress;
                    else
                        throw std::runtime_error("Choose sector, reach or stress");
                }
                else if (flag == "--at")
                {
                    o.custom = true;
                    o.x = Number(next(), -1535.f, 1535.f);
                    o.z = Number(next(), -2559.f, 2559.f);
                    o.altitude = Number(next(), .35f, 380.f);
                    o.yaw = Number(next(), -360.f, 360.f) * .017453293f;
                    o.pitch = Number(next(), -89.f, 89.f) * .017453293f;
                }
                else if (flag == "--profile")
                {
                    o.configured = true;
                    const std::string_view mode = next();
                    preset = {};
                    presetShadow = 2048;
                    if (mode == "scalable")
                    {
                        preset.budgetMiB = 448;
                        preset.textureMiB = 48;
                        preset.grass = .55f;
                        preset.detail = .8f;
                        presetShadow = 1536;
                    }
                    else if (mode == "ultra")
                    {
                        preset.budgetMiB = 1536;
                        preset.grass = 1.5f;
                        preset.detail = 1.4f;
                        presetShadow = 4096;
                    }
                    else if (mode != "high")
                        throw std::runtime_error("Choose scalable, high or ultra");
                }
                else if (flag == "--textures" || flag == "--grass")
                {
                    o.configured = true;
                    if (flag == "--textures")
                    {
                        o.stream.textureMiB = Number(next(), 8u, 1024u);
                        overrideTextures = true;
                    }
                    else
                    {
                        o.stream.grass = Number(next(), 0.f, 2.f);
                        overrideGrass = true;
                    }
                }
                else if (flag == "--crowns" || flag == "--mesh" || flag == "--budget" || flag == "--detail" ||
                         flag == "--cold" || flag == "--tiles" || flag == "--no-temporal" || flag == "--leaf-aa")
                {
                    o.configured = true;
                    if (flag == "--mesh")
                        o.stream.mesh = true;
                    else if (flag == "--leaf-aa")
                        o.stream.leafAA = true;
                    else if (flag == "--no-temporal")
                        o.stream.temporal = false;
                    else if (flag == "--cold")
                        o.stream.cold = true;
                    else if (flag == "--tiles")
                        o.overlay = Number(next(), 0u, 4u);
                    else if (flag == "--budget")
                    {
                        o.stream.budgetMiB = Number(next(), 64u, 3072u);
                        overrideBudget = true;
                    }
                    else if (flag == "--detail")
                    {
                        o.stream.detail = Number(next(), .5f, 1.7f);
                        overrideDetail = true;
                    }
                    else
                    {
                        const std::string_view mode = next();
                        if (mode == "cluster")
                            o.stream.crowns = CrownMode::Cluster;
                        else if (mode == "impostor")
                            o.stream.crowns = CrownMode::Impostor;
                        else if (mode == "voxel")
                            o.stream.crowns = CrownMode::Voxel;
                        else
                            throw std::runtime_error("Choose cluster, impostor or voxel");
                    }
                }
                else if (flag == "--time")
                    o.time = Number(next(), 0.f, 86400.f);
                else if (flag == "--progress")
                    o.progress = Number(next(), 0.f, 1.f);
                else if (flag == "--elevation")
                    o.weather.elevation = Number(next(), 2.f, 88.f);
                else if (flag == "--azimuth")
                    o.weather.azimuth = Number(next(), -360.f, 360.f);
                else if (flag == "--cloud")
                    o.weather.cloud = Number(next(), 0.f, 1.f);
                else if (flag == "--fog")
                    o.weather.fog = Number(next(), 0.f, 3.f);
                else if (flag == "--wetness")
                    o.weather.wetness = Number(next(), 0.f, 1.f);
                else if (flag == "--exposure")
                    o.weather.exposure = Number(next(), .1f, 6.f);
                else if (flag == "--capture-hdr")
                    o.hdr = next();
                else if (i + 1 < argc && o.weather.display.Option(flag, argv[i + 1]))
                    ++i;
                else if (flag == "--gtao" || flag == "--contact-detail")
                {
                    if (explicitContact)
                        throw std::runtime_error("Select a single contact policy with --contact-detail or --gtao");
                    explicitContact = true;
                    if (flag == "--gtao")
                        o.weather.contact = choice("on", "off") ? Weather::Contact::GTAO : Weather::Contact::Off;
                    else
                    {
                        const std::string_view name = next();
                        auto it = std::ranges::find(ContactNames, name);
                        if (it == ContactNames.end())
                            throw std::runtime_error("Choose off, gtao, filtered, visibility or ssilvb for --contact-detail");
                        o.weather.contact = Weather::Contact(it - ContactNames.begin());
                    }
                }
                else if (flag == "--intensity")
                {
                    overrideSun = true;
                    o.weather.intensity = Number(next(), .1f, 4.f);
                }
                else if (flag == "--wind")
                    o.weather.wind = Number(next(), 0.f, 5.f);
                else if (flag == "--quality")
                    o.weather.quality = Number(next(), 0u, 2u);
                else if (flag == "--no-reflections")
                    o.weather.reflections = false;
                else if (flag == "--no-cull")
                    o.weather.cullRegions = false;
                else if (flag == "--aa")
                {
                    const std::string_view mode = next();
                    o.sampling.reset();
                    if (mode == "native")
                        o.weather.spatial = SpatialFilter::Native;
                    else if (mode == "edge")
                        o.weather.spatial = SpatialFilter::Edge;
                    else if (mode == "morph")
                        o.weather.spatial = SpatialFilter::Morphological;
                    else
                        o.sampling = R::ParseAntialias(mode);
                }
                else if (flag == "--contact-trace")
                    o.weather.traceContact = true;
                else if (flag == "--sun-map")
                {
                    const std::string_view mode = next();
                    if (mode == "classic")
                        o.weather.sunMap = SunMap::Classic;
                    else if (mode == "split")
                        o.weather.sunMap = SunMap::Split;
                    else if (mode == "detail")
                        o.weather.sunMap = SunMap::Detail;
                    else if (mode == "soft")
                        o.weather.sunMap = SunMap::Soft;
                    else if (mode == "auto")
                        o.weather.sunMap = SunMap::Auto;
                    else
                        throw std::runtime_error("Choose auto, classic, split, detail or soft for --sun-map");
                }
                else if (flag == "--shadow-view")
                {
                    const std::string_view view = next();
                    if (view == "visibility")
                        o.overlay = 5;
                    else if (view == "levels")
                        o.overlay = 6;
                    else
                        throw std::runtime_error("Choose visibility or levels for --shadow-view");
                }
                else if (flag == "--shadows")
                {
                    const std::string_view mode = next();
                    if (mode == "live")
                        o.weather.shadows = ShadowMode::Live;
                    else if (mode == "cached")
                        o.weather.shadows = ShadowMode::Cached;
                    else if (mode == "proxy")
                        o.weather.shadows = ShadowMode::Proxy;
                    else
                        throw std::runtime_error("Choose live, cached or proxy shadows");
                }
                else if (flag == "--width")
                    o.width = Number(next(), 64u, 8192u);
                else if (flag == "--height")
                    o.height = Number(next(), 64u, 8192u);
                else if (flag == "--shadow")
                {
                    o.shadow = Number(next(), 256u, 8192u);
                    overrideShadow = true;
                }
                else if (flag == "--supersample")
                    o.supersample = true;
                else if (flag == "--frames")
                    o.frames = Number(next(), 1u, 10000000u);
                else if (flag == "--benchmark")
                    o.benchmark = Number(next(), 1u, 1000000u);
                else if (flag == "--replay")
                    o.replay = true;
                else if (flag == "--verify")
                    o.verify = true;
                else
                    throw std::runtime_error("Unknown Alder Reach option " + std::string(flag));
            }
            // Explicit limits take precedence regardless of the order of the profile and overrides.
            if (o.sampling && o.supersample)
                throw std::runtime_error("Choose a single --aa mode or --supersample");
            if (indirect)
            {
                o.lighting.indirect = *indirect;
                if (*indirect == R::IndirectMode::Off)
                {
                    if (explicitView && o.lighting.view != LightingView::Ambient && o.lighting.view != LightingView::Direct)
                        throw std::runtime_error("Indirect inspection requires an enabled GI provider");
                    o.lighting.view = pipeline.local == R::LocalMode::Traced ? LightingView::Direct : LightingView::Ambient;
                }
                else if (!explicitView)
                    o.lighting.view = LightingView::Surface;
                if ((*indirect == R::IndirectMode::IrradianceProbes || *indirect == R::IndirectMode::DDGI ||
                     *indirect == R::IndirectMode::SplitRC) &&
                    (o.lighting.view == LightingView::Patches || o.lighting.view >= LightingView::Reference || o.lighting.repair))
                    throw std::runtime_error("Patch diagnostics, reference and repair require --indirect surface");
            }
            if (!o.probeRoom.empty())
            {
                if (!o.sponza || authoredRoom || o.custom || !o.shot.empty() ||
                    (o.probeRoom != "divider" && o.probeRoom != "sealed" && o.probeRoom != "uniform"))
                    throw std::runtime_error("Use --demo sponza --probe-room uniform, sealed or divider without --shot");
                o.weather.intensity = 0;
            }
            if (explicitDoor && !o.stream.chapel && o.probeRoom != "divider")
                throw std::runtime_error("Use --door with --demo chapel or --probe-room divider");
            if (splitOptions && indirect != R::IndirectMode::SplitRC)
                throw std::runtime_error("Split options require --indirect splitrc");
            if (indirect == R::IndirectMode::SplitRC &&
                (!o.sponza || explicitBounces > 1 || (!o.lighting.splitMerge && o.lighting.giDiagnostic > 40)))
                throw std::runtime_error("Split RC supports one bounce in Sponza or its rooms. Interval views require merging");
            if (o.lighting.splitContact && (!o.lighting.splitMerge || o.lighting.giDiagnostic))
                throw std::runtime_error("Adaptive short rays require merged Split RC without diagnostics");
            if (ddgiOptions && indirect != R::IndirectMode::DDGI)
                throw std::runtime_error("Cascade probe options require --indirect ddgi");
            if (indirect == R::IndirectMode::DDGI && !o.sponza)
                throw std::runtime_error("Use DDGI with Sponza or its diagnostic rooms");
            if (auto& debug = o.lighting.giDiagnostic; debug)
            {
                if (indirect == R::IndirectMode::DDGI && debug == 8)
                    debug = 21;
                const auto required = debug >= 40 ? R::IndirectMode::SplitRC
                                    : debug >= 20 ? R::IndirectMode::DDGI : R::IndirectMode::Hybrid;
                if (indirect != required ||
                    (o.lighting.view != LightingView::Surface && o.lighting.view != LightingView::Indirect))
                    throw std::runtime_error("Choose a --gi-debug view supported by this indirect method");
                o.lighting.view = LightingView::Indirect;
            }
            if (o.lighting.probeDensity != 1 && (!o.Demo() || (indirect != R::IndirectMode::Hybrid &&
                                                            indirect != R::IndirectMode::IrradianceProbes)))
                throw std::runtime_error("--probe-density 2 requires indoor probes or hybrid GI");
            if (explicitDetail && indirect != R::IndirectMode::Hybrid)
                throw std::runtime_error("--hybrid-detail requires --indirect hybrid");
            if (indirect == R::IndirectMode::Hybrid &&
                (!o.Demo() || o.lighting.view == LightingView::Reference || o.lighting.repair))
                throw std::runtime_error("Use hybrid GI in Sponza or the chapel without reference or repair");
            o.weather.localMode = pipeline.local;
            o.weather.localShadowSize = pipeline.shadowResolution;
            o.weather.localShadowBudget = pipeline.ShadowSlots();
            o.weather.softLocalShadows = pipeline.softShadows;
            if (!o.weather.display.post.Valid())
                throw std::runtime_error("Invalid post processing settings");
            if (!o.hdr.empty() && (o.capture.empty() || o.filmRate || o.sequence || o.verify ||
                                  o.hdr.extension() != ".pfm" ||
                                  std::filesystem::weakly_canonical(o.hdr) == std::filesystem::weakly_canonical(o.capture)))
                throw std::runtime_error("Use --capture-hdr image.pfm with a separate single --capture image.ppm");
            if (o.lighting.stillRays)
                o.lighting.rays = o.lighting.stillRays;
            if (explicitBounces)
                o.lighting.bounces = explicitBounces;
            if (explicitPatches)
                o.lighting.capacity = explicitPatches;
            if (o.Demo())
            {
                if (o.stream.authored || (o.custom && !o.shot.empty()))
                    throw std::runtime_error("Choose a demo pose without a scene override");
                if (authoredRoom && o.shot.empty() && !o.custom && doc.landscape.camera.Size())
                    o.initial = doc.landscape.camera[0];
                if (o.shot.empty() && !o.custom)
                    o.shot = o.sponza ? "atrium" : "sanctuary";
                if (o.EmissionGallery() && !overrideSun)
                    o.weather.intensity = .16f;
                if (!o.custom &&
                    (o.sponza ? o.shot != "atrium" && o.shot != "gallery" && o.shot != "arcade" && !o.EmissionGallery()
                              : o.shot != "sanctuary" && o.shot != "door" && o.shot != "exterior"))
                    throw std::runtime_error("Invalid demo camera");
            }
            if (!o.effects.empty() &&
                (!o.world || !o.stream.authored || !doc.landscape.world.id || o.Demo() || !o.cook.empty()))
                throw std::runtime_error("Use --effects <directory> with --scene <landscape> --world sector|reach");
            if (!o.world && !o.sponza && o.lighting.view != LightingView::Ambient)
                throw std::runtime_error("Use --gi with --world or --demo");
            if (!o.world && (o.configured || (o.custom && !o.sponza)))
                throw std::runtime_error("Streaming options require --world");
            if (o.configureCook && o.cook.empty())
                throw std::runtime_error("Use cook controls with --cook-world");
            if ((!o.cook.empty() || !o.baked.empty()) &&
                (!o.world || !o.stream.authored || !doc.landscape.world.id || o.stream.size == LandscapeSize::Stress ||
                 o.Demo() || (!o.cook.empty() && !o.baked.empty())))
                throw std::runtime_error("Use --cook-world or --baked-world with --scene <v2> --world sector|reach");
            if (!o.cook.empty() && (!o.capture.empty() || !o.trace.empty() || o.benchmark || o.verify || o.frames))
                throw std::runtime_error("World cooking is an offline operation. Use --baked-world for capture and timing.");
            if ((o.drops || o.reverse || o.laps > 1) &&
                (!o.world || !o.benchmark || o.shot != "flight" || o.laps > o.benchmark))
                throw std::runtime_error("Use route changes with --world, --shot flight and --benchmark");
            if (!o.trace.empty() && !o.benchmark && !(o.sequence && o.timings))
                throw std::runtime_error("Use --trace with --benchmark or --sequence and --gpu-timings");
            if (!o.trace.empty() && o.sequence &&
                std::filesystem::weakly_canonical(o.capture) == std::filesystem::weakly_canonical(o.trace.string() + ".gpu.csv"))
                throw std::runtime_error("Use separate GPU trace and capture paths");
            if (o.timings && o.disableTimings)
                throw std::runtime_error("Choose --gpu-timings or --no-gpu-timings");
            if (o.world)
            {
                if (!overrideBudget)
                    o.stream.budgetMiB = preset.budgetMiB;
                if (!overrideTextures)
                    o.stream.textureMiB = preset.textureMiB;
                if (!overrideGrass)
                    o.stream.grass = preset.grass;
                if (!overrideDetail)
                    o.stream.detail = preset.detail;
                if (!overrideShadow)
                    o.shadow = presetShadow;
                if (o.stream.cold && o.verify)
                    throw std::runtime_error("Choose cold streaming or repeat verification");
                if (o.custom && (!o.shot.empty() || std::abs(o.x) > o.LimitX() || std::abs(o.z) > o.LimitZ()))
                    throw std::runtime_error("Use --at inside the selected world without --shot");
                if (o.stream.authored && doc.landscape.world.id)
                {
                    o.worldName = doc.Name().empty() ? "Directed world" : std::string(doc.Name());
                    if (o.shot.empty() && !o.custom && doc.landscape.camera.Size())
                        o.initial = doc.landscape.camera[0];
                }
                if (o.shot.empty())
                    o.shot = "lookout";
                if (!o.stream.chapel && o.shot != "flight" && o.shot != "lookout" && o.shot != "trail" &&
                    o.shot != "alpine" && o.shot != "bank")
                    throw std::runtime_error("Choose flight, lookout, trail, bank or alpine for --world");
                if (o.weather.shadows != ShadowMode::Cached)
                    throw std::runtime_error("The streamed world uses live moving shadow projections");
            }
            if (o.weather.sunMap == SunMap::Auto && o.sponza && o.weather.quality)
                o.weather.sunMap = SunMap::Split;
            if (o.weather.sunMap == SunMap::Split && !o.sponza)
                throw std::runtime_error("The two-map split requires --demo sponza");
            if (o.sponza && o.custom)
                o.shot = "atrium";
            o.weather.ravine = o.sponza || o.world || o.shot == "flight" || o.shot == "ravine" || o.shot == "ridge" ||
                               o.shot == "shade" || o.shot == "river";
            if (!o.shot.empty() && !o.weather.ravine && o.shot != "meadow" && o.shot != "crown" && o.shot != "marker" &&
                o.shot != "flowers" && o.shot != "edge")
                throw std::runtime_error(
                    "Choose --shot flight, ravine, ridge, shade, river, meadow, crown, flowers, edge or marker");
            if (o.replay && (!o.shot.empty() || o.benchmark || o.verify || o.frames > ReplayTicks))
                throw std::runtime_error("Use --replay with an optional --frames limit and --capture");
            if ((o.benchmark && (o.verify || o.frames || !o.capture.empty())) ||
                (o.frames && !o.replay && (o.verify || !o.capture.empty())))
                throw std::runtime_error("Choose a capture, verification, window frame count or benchmark");
            if (o.filmRate && (o.capture.empty() || o.shot != "flight" || o.verify || o.progress != 0))
                throw std::runtime_error(
                    "Use --film FPS with --shot flight and --capture, without verification or progress");
            if (o.switchEmission && !o.stream.chapel && !o.EmissionGallery() && o.probeRoom.empty())
                throw std::runtime_error("Use --switch-emission with a probe room, chapel or Sponza's emission or shadows shot");
            if (o.weather.traceContact && o.lighting.view != LightingView::Surface &&
                o.lighting.view != LightingView::Direct)
                throw std::runtime_error("Use --contact-trace with --gi surface or direct");
            if (o.weather.surfaceFilter != Weather::SurfaceFilter::Original &&
                (!o.Demo() || o.lighting.indirect != R::IndirectMode::SurfaceCache || !o.lighting.adaptiveFilter ||
                 !o.lighting.stochasticGather || o.lighting.history < 8 ||
                 (o.lighting.view != LightingView::Surface && o.lighting.view != LightingView::Indirect)))
                throw std::runtime_error("Use --surface-filter with indoor adaptive surface GI, stochastic gather and history >= 8");
            if (o.weather.contact >= Weather::Contact::Filtered &&
                (o.lighting.indirect != R::IndirectMode::DDGI || o.lighting.giDiagnostic || o.overlay ||
                 (o.lighting.view != LightingView::Surface && o.lighting.view != LightingView::Indirect)))
                throw std::runtime_error("Use filtered, visibility or ssilvb with --demo sponza --indirect ddgi without diagnostics");
            if (o.weather.contact == Weather::Contact::GTAO &&
                (!o.Demo() || o.lighting.view != LightingView::Surface || o.overlay || o.lighting.giDiagnostic))
                throw std::runtime_error("Use --gtao on with --demo sponza or chapel and --gi surface without overlays");
            if (o.lighting.repair &&
                (!o.Demo() || o.lighting.quarterResolution || o.lighting.trace == TraceMode::Compute ||
                 (!o.capture.empty() && !o.sequence) ||
                 (o.lighting.view != LightingView::Surface && o.lighting.view != LightingView::Indirect &&
                  o.lighting.view != LightingView::Missing)))
                throw std::runtime_error("Use --gi-repair on for live half-resolution surface, indirect or missing "
                                         "views of Sponza or chapel with hardware queries");
            if (o.lighting.view >= LightingView::Missing && (o.overlay || o.stream.historyView || o.verify))
                throw std::runtime_error("Use GI inspection views without overlays, history inspection or --verify");
            if (o.switchDoor && !o.stream.chapel && o.probeRoom != "divider")
                throw std::runtime_error("Use --switch-door with --demo chapel or --probe-room divider");
            if ((o.stream.historyView || !o.stream.reactive) &&
                (!o.world || !o.stream.temporal || o.stream.authored || !o.weather.quality || o.overlay ||
                 (!o.capture.empty() && !o.sequence && !o.filmRate) || o.verify))
                throw std::runtime_error("History inspection requires a live landscape, film or sequence with temporal enabled");
            if (((o.slide || o.rise || o.turn || o.sunSweep || o.switchEmission || o.switchDoor || o.advance ||
                  o.sequencePath != "linear") && !o.sequence) ||
                (o.sequence && (o.capture.empty() || o.filmRate || o.verify || o.replay || o.stream.cold ||
                                !(o.world || o.sponza) || o.lighting.view == LightingView::Reference)))
                throw std::runtime_error("Use --sequence N with a world or demo and --capture");
            o.device.presentation = o.capture.empty() && !o.verify;
            if (o.stats && o.stats != StatsView::Off && (!o.device.presentation || o.replay))
                throw std::runtime_error("The statistics overlay requires an interactive window or benchmark");
            if (o.lighting.view == LightingView::Reference &&
                (o.device.presentation || o.lighting.trace == TraceMode::Compute || o.filmRate || o.overlay ||
                 o.supersample || (o.sampling && *o.sampling >= R::Antialias::Quality) ||
                 o.width * o.height > 960u * 540u))
                throw std::runtime_error(
                    "Use the hardware reference for stills up to 960 x 540 without overlays or supersampling");
            return o;
        }

        template <class T> auto Require(G::Result<T> result) -> T
        {
            if (!result)
                throw std::runtime_error(result.error().message);
            return std::move(result).value();
        }

        auto Device(const Options& o) -> std::unique_ptr<G::Device>
        {
#ifdef _WIN32
            if (o.d3d)
                return Require(G::D3D12::CreateDevice(o.device));
#endif
            return Require(G::Vulkan::CreateDevice(o.device));
        }

        auto Shot(const Options& o, const Snapshot& objects, const Pack& pack, const Landscape& scene, double progress,
                  float seconds, const NGIN::Scene::CameraKey* manual = nullptr) -> Frame
        {
            NGIN::Scene::CameraKey key{0, 0, 1.58f, 13, 0, -.055f, 1.04f};
            if (scene.camera.Size())
            {
                const double end = double(scene.camera[scene.camera.Size() - 1].tick);
                key = scene.CameraAt(o.benchmark && o.shot.empty() ? progress * end : 0);
                if (o.shot == "crown")
                    key = scene.CameraAt(260);
                if (o.shot == "marker")
                    key = scene.CameraAt(end);
            }
            if (o.shot == "flowers")
                key = {0, 1.54f, 0.64f, 11.8f, 0.63f, -0.175f, 0.89f};
            if (o.shot == "edge")
                key = {0, 11.f, Ground(11.f, -1.f) + 1.55f, -1.f, 1.44f, .05f, 1.f};
            if (o.weather.ravine)
                key = manual ? *manual : o.Camera(float(progress));
            const auto y = key.yaw, p = key.pitch;
            return {.eye = {key.x, key.y, key.z},
                    .forward = {std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)},
                    .tanHalfFov = std::tan(.5f * key.fov),
                    .seconds = seconds * scene.wind,
                    .debug = o.overlay,
                    .snapshot = objects,
                    .pack = &pack,
                    .weather = o.weather,
                    .elapsed = seconds};
        }

        auto Follow(const Game& game, const Pack& pack, float seconds) -> Frame
        {
            return {game.Eye(), game.Forward(), std::tan(.52f), seconds, 0, game.Snapshot(), &pack};
        }

        void Write(const Image& image, std::ostream& file)
        {
            file << "P6\n" << image.width << ' ' << image.height << "\n255\n";
            std::vector<char> row(std::size_t(image.width) * 3);
            for (unsigned y = 0; y < image.height; ++y)
            {
                for (unsigned x = 0; x < image.width; ++x)
                    std::copy_n(image.rgba.data() + 4 * (y * image.width + x), 3, row.data() + 3 * x);
                file.write(row.data(), std::streamsize(row.size()));
            }
        }

        void Report(const Game& game, unsigned ticks)
        {
            std::cout << game.Summary() << '\n';
            if (ticks == ReplayTicks && !game.Won())
                throw std::runtime_error("Replay missed the survey marker");
        }

        void CheckSubpixel(const auto& capture, Frame frame, const Image& reference)
        {
            // Rotate the central ray to the right by a quarter of one output
            // pixel. Keep animation, exposure, pose and projection fixed. Away
            // from the image centre the displacement varies with perspective.
            auto& f = frame.forward;
            const float length = std::hypot(f[0], f[1], f[2]);
            const float horizontal = std::hypot(f[0], f[2]);
            if (horizontal < 1.e-5f)
                throw std::runtime_error("Subpixel probe requires a nonvertical shot");
            const float offset = .5f * frame.tanHalfFov * length / (reference.height * horizontal);
            const float x = f[0];
            f[0] -= f[2] * offset;
            f[2] += x * offset;
            const auto shifted = capture(frame);

            std::array<unsigned, 256> histogram{};
            std::uint64_t sum{};
            unsigned outliers{};
            const auto count = reference.width * reference.height;
            for (std::size_t i = 0; i < reference.rgba.size(); i += 4)
            {
                const auto difference = [&](int c) { return int(shifted.rgba[i + c]) - int(reference.rgba[i + c]); };
                const double change = .2126 * difference(0) + .7152 * difference(1) + .0722 * difference(2);
                const auto delta = unsigned(std::lround(std::abs(change)));
                ++histogram[delta];
                sum += delta;
                if (delta > 32)
                    ++outliers;
            }
            const auto percentile = [&](double p) {
                unsigned accumulated = 0;
                for (unsigned i = 0; i < histogram.size(); ++i)
                    if ((accumulated += histogram[i]) >= std::ceil(p * count))
                        return i;
                return 255u;
            };
            // A comparative measurement, not an acceptance threshold. Real
            // features move too, so this alone cannot prove temporal quality.
            std::cout << "0.25 px centre-ray shift | absolute 8-bit luma delta | mean " << double(sum) / count
                      << ", p95 " << percentile(.95) << ", p99 " << percentile(.99) << ", >32 " << outliers << '/'
                      << count << '\n';
        }

        void Offscreen(Renderer& renderer, FrameProfile& profile, const Options& o, const Snapshot& objects, const Pack& pack,
                       const Landscape& scene, const std::filesystem::path& directory)
        {
            unsigned index{};
            profile.Enable(renderer, false);
            const auto capture = [&](const Frame& frame, bool warmup = false) {
                auto result = renderer.Capture(frame, o.width, o.height, o.hdr);
                profile.Record(renderer, warmup ? 0 : index++, warmup, 0, 0);
                return result;
            };
            if (o.filmRate || o.sequence)
            {
                const auto frames = o.sequence ? o.sequence : o.filmRate * o.Duration();
                const auto dir =
                    o.capture.has_parent_path() ? o.capture.parent_path() : std::filesystem::current_path();
                if (std::filesystem::space(dir).available < frames * (3ull * o.width * o.height + 32))
                    throw std::runtime_error("Insufficient space for uncompressed frame capture");
                // Populate the world once, then use live sampling and temporal
                // histories at a fixed clock to separate GI noise from animation.
                if (o.sequence && o.world)
                {
                    auto warm = Shot(o, objects, pack, scene, o.progress, o.time);
                    warm.settle = true;
                    (void)capture(warm, true);
                }
                std::ofstream film(o.capture, std::ios::binary);
                film.exceptions(std::ios::badbit | std::ios::failbit);
                for (unsigned i = 0; i < frames; ++i)
                {
                    auto frame =
                        o.sequence ? Shot(o, objects, pack, scene, o.progress, o.time)
                                   : Shot(o, objects, pack, scene, double(i) / frames, o.time + float(i) / o.filmRate);
                    if (o.sequence)
                    {
                        const auto pose = o.Camera(o.progress);
                        const auto yaw = pose.yaw;
                        const float progress = float(i) / (frames - 1);
                        const float t = o.sequencePath == "reverse" ? 1 - std::abs(2 * progress - 1)
                                        : o.sequencePath == "cut" ? float(i >= frames / 2)
                                                                   : progress;
                        frame.seconds += progress * o.advance * scene.wind;
                        frame.elapsed += progress * o.advance;
                        if (o.switchDoor && i == frames / 2)
                        {
                            const float door = o.door > .5f ? 0.f : 1.f;
                            if (o.probeRoom == "divider")
                                renderer.Load(ProbeRoom(door, false, false));
                            else
                                renderer.ReplaceArchitecture(BuildChapel(directory, door));
                        }
                        const auto shift = o.slide * t;
                        frame.eye[0] += shift * std::cos(yaw);
                        frame.eye[1] += o.rise * t;
                        frame.eye[2] += shift * std::sin(yaw);
                        if (o.turn)
                        {
                            const float angle = yaw + o.turn * .017453293f * t;
                            frame.forward = {std::sin(angle) * std::cos(pose.pitch), std::sin(pose.pitch),
                                             -std::cos(angle) * std::cos(pose.pitch)};
                        }
                        frame.weather.azimuth += o.sunSweep * t;
                        if (o.switchEmission && i == frames / 2)
                        {
                            auto lighting = o.lighting;
                            lighting.emission = lighting.emission > 0 ? 0 : 1;
                            if (o.stream.chapel)
                                lighting.lamps = lighting.emission;
                            renderer.SetLighting(lighting);
                        }
                    }
                    frame.weather.display.elapsed = o.filmRate ? 1.f / o.filmRate : 1.f / 60;
                    frame.weather.display.cut = o.sequencePath == "cut" && i == frames / 2;
                    Write(capture(frame), film);
                }
                film.close();
                if (o.sequence)
                    std::cout << frames << (o.advance ? " live PPM frames with animation\n"
                                                       : " live PPM frames at fixed scene time\n");
                else
                    std::cout << frames << " PPM frames at " << o.filmRate << " fps\n";
                return;
            }
            std::unique_ptr<Game> game;
            const auto steps = o.frames ? o.frames : ReplayTicks;
            if (o.replay)
            {
                game = std::make_unique<Game>(objects, pack, o.scene);
                for (unsigned i = 0; i < steps; ++i)
                    game->Step(ReplayInput(i));
                Report(*game, steps);
            }
            auto frame = game ? Follow(*game, pack, (o.time + float(steps) / 60) * scene.wind)
                              : Shot(o, objects, pack, scene, o.progress, o.time);
            frame.weather = o.weather;
            frame.settle = o.sponza || (o.world && !o.stream.cold);
            const auto image = capture(frame);
            if (o.verify)
            {
                if (capture(frame).rgba != image.rgba)
                    throw std::runtime_error("Identical Meadow input did not reproduce the image");
                if (o.stream.chapel)
                {
                    renderer.ReplaceArchitecture(BuildChapel(directory, o.door > .5f ? 0.f : 1.f));
                    const auto moved = capture(frame);
                    if (o.shot == "door" && moved.rgba == image.rgba)
                        throw std::runtime_error("Chapel door did not move");
                    renderer.ReplaceArchitecture(BuildChapel(directory, o.door));
                    if (capture(frame).rgba != image.rgba)
                        throw std::runtime_error("Chapel lighting differed after restoring the door");
                    std::cout << "Restored identical chapel after moving both doors\n";
                }
                CheckSubpixel(capture, frame, image);
                if (o.Demo())
                {
                    // Fixed architecture need not move in the wind. Relight
                    // the very same pose and verify that the image responds.
                    frame.weather.azimuth += 76;
                    frame.weather.intensity *= .4f;
                }
                else
                {
                    frame.seconds += 0.85f;
                    frame.elapsed += .85;
                }
                const auto moving = capture(frame);
                unsigned changed = 0;
                for (std::size_t i = 0; i < moving.rgba.size(); i += 4)
                {
                    int delta = 0;
                    for (int j = 0; j < 3; ++j)
                        delta += std::abs(int(moving.rgba[i + j]) - int(image.rgba[i + j]));
                    if (delta > 12)
                        ++changed;
                }
                std::cout << "Identical repeat image, " << changed
                          << (o.Demo() ? " pixels changed with relighting\n"
                                       : " pixels changed with the animation clock\n");
                if (o.Demo() && o.lighting.view != LightingView::Patches && changed < o.width * o.height / 1000)
                    throw std::runtime_error("Demo relighting check failed");
                if (!o.Demo() && o.weather.wind > 0 && scene.wind > 0 && changed < o.width * o.height / 1000)
                    throw std::runtime_error("Meadow animation check failed");
            }
            if (!o.capture.empty())
            {
                std::ofstream out(o.capture, std::ios::binary);
                out.exceptions(std::ios::badbit | std::ios::failbit);
                Write(image, out);
                out.close();
            }
        }

        struct Sample
        {
            double progress{};
            std::array<float, 3> eye{};
            StreamStats state{};
        };

        void WriteTrace(const Options& o, const std::vector<double>& intervals, const std::vector<Sample>& samples)
        {
            std::ofstream out(o.trace);
            out.exceptions(std::ios::badbit | std::ios::failbit);
            out << "frame,ms,progress,x,y,z,bytes,uploaded,loads,evictions,stale,denied,pending,fallback,blends,"
                   "visible,stems,proxies,groups,L0,L1,L2,L3,L4,L5,surface_bytes,grass_triangles\n";
            for (unsigned i = 0; i < samples.size(); ++i)
            {
                const auto& [progress, eye, s] = samples[i];
                out << i << ',' << intervals[i] << ',' << progress << ',' << eye[0] << ',' << eye[1] << ',' << eye[2]
                    << ',' << s.resident << ',' << s.uploaded << ',' << s.loads << ',' << s.evictions << ',' << s.stale
                    << ',' << s.denied << ',' << s.pending << ',' << s.fallback << ',' << s.transitions << ','
                    << s.visible << ',' << s.individual << ',' << s.proxies << ',' << s.meshGroups;
                for (auto n : s.levels)
                    out << ',' << n;
                out << ',' << s.surfaceBytes << ',' << s.grassTriangles << '\n';
            }
            out.close();
        }

        void Timings(std::vector<double>& intervals, unsigned width, unsigned height, const Options& o)
        {
            double elapsed = 0;
            for (auto v : intervals)
                elapsed += v;
            std::ranges::sort(intervals);
            const auto percentile = [&](double p) {
                return intervals[std::size_t(std::ceil(intervals.size() * p)) - 1];
            };
            std::cout << (o.sponza           ? "Sponza "
                          : o.stream.chapel  ? "Chapel "
                          : o.world          ? o.worldName + " "
                          : o.weather.ravine ? "River Tarn "
                                             : "Alder Reach ")
                      << width << "x" << height << " | " << Warmup << " warm-up frames, " << intervals.size()
                      << " unpaced Present intervals | " << intervals.size() * 1000 / elapsed << " fps | p50 "
                      << percentile(.50) << " ms, p95 " << percentile(.95) << " ms, p99 " << percentile(.99)
                      << " ms, max " << intervals.back() << " ms\n";
        }

        void Window(G::Device& gpu, Renderer& renderer, FrameProfile& profile, Options o, const Snapshot& objects, const Pack& pack,
                    const Landscape& scene, const std::filesystem::path& directory, WorldEffects* effects)
        {
            P::Window::UseMonitorScale();
            std::string title =
                !o.probeRoom.empty() ? "GI room  |  L light   O divider   P surface/probes   H hybrid   C DDGI   V Split RC"
                : o.lighting.sphereEmitters ? "Sponza  |  WASD move   RMB look   I lighting   L emission   R reset"
                : o.sponza                ? "Sponza  |  WASD move   RMB look   I lighting   P surface/probes   H hybrid   C DDGI   V Split RC   N contact   B filter"
                : o.stream.chapel         ? "Chapel  |  WASD move   RMB look   I lighting   L lamps   O door   R reset"
                : o.world ? o.worldName + "  |  WASD move   RMB look   I lighting   G ground   Q/E altitude   Shift fast  "
                            " R reset"
                : o.weather.ravine
                    ? "River Tarn  |  WASD move   RMB look   Q/E descend / rise   G walk   Shift fast   R reset"
                    : "Alder Reach";
            if (effects)
                title += "   Space impact";
            const auto indoorTitle = [&]()
            {
                auto name = std::string(IndirectName(o.lighting));
                if (o.lighting.indirect == R::IndirectMode::DDGI)
                    name += std::string(" + ") + ContactNames[unsigned(o.weather.contact)] + "   N contact";
                else if (o.lighting.indirect == R::IndirectMode::SurfaceCache)
                {
                    constexpr std::array filters{"original", "spatial", "stable"};
                    name += std::string(" ") + filters[unsigned(o.weather.surfaceFilter)] + "   B filter";
                }
                else if (o.lighting.indirect == R::IndirectMode::SplitRC && o.lighting.splitContact)
                    name += " + adaptive short rays";
                return name + "  |  P surface/probes   C DDGI   H hybrid   V Split RC   I lighting   R reset";
            };
            if (o.sponza && o.probeRoom.empty() && !o.lighting.sphereEmitters &&
                o.lighting.view == LightingView::Surface)
                title = "Sponza  |  WASD move   RMB look   " + indoorTitle();
            P::Window window(o.width, o.height, title.c_str());
            const auto native = window.Native();
            const G::NativeWindow handle{native.system == P::WindowSystem::Win32 ? G::WindowSystem::Win32
                                                                                 : G::WindowSystem::Xcb,
                                         native.display, native.window};
            std::unique_ptr<G::Swapchain> chain;
            NGIN::Renderer::FrameHud hud(gpu, o.stats.value_or(o.benchmark || o.replay ? StatsView::Off : StatsView::Compact));
            G::QueuePoint hudPoint{};
            bool focused{};
            const auto start = [&] { return std::make_unique<Game>(objects, pack, o.scene); };
            auto game = o.benchmark || !o.shot.empty() ? std::unique_ptr<Game>{} : start();
            std::vector<double> intervals;
            intervals.reserve(o.benchmark);
            std::vector<Sample> samples;
            if (!o.trace.empty())
                samples.reserve(o.benchmark);
            unsigned width{}, height{}, presented{}, retries{};
            unsigned limit = o.benchmark ? Warmup + o.benchmark : o.frames;
            if (o.replay && !limit)
                limit = ReplayTicks;
            const auto recover = [&](const G::Error& error) {
                if (error.code != G::ErrorCode::SurfaceChanged || o.benchmark || ++retries > 12)
                    throw std::runtime_error(error.message);
                renderer.Drain();
                chain.reset();
            };

            bool lift{}, jump{}, replayStepped{};
            float dragTurn{}, dragLook{};
            std::string notice;
            auto last = Clock::now(), previousPresent = last, noticeEnd = last;
            double remaining = 0, seconds = o.time;
            auto pose = o.Camera(o.progress);
            bool walking = false, manual = o.weather.ravine && o.shot != "flight";
            float stride{};
            while (!limit || presented < limit)
            {
                const auto input = window.Poll();
                if (!o.benchmark && !o.replay && input.Pressed(Key::F3))
                    hud.Cycle();
                if (!o.benchmark && !o.replay && input.focused &&
                    (input.Pressed(Key::F6) || input.Pressed(Key::F7) || input.Pressed(Key::F8) || input.Pressed(Key::F10)))
                {
                    auto& display = o.weather.display;
                    auto& p = display.post;
                    if (input.Pressed(Key::F6))
                        p.tone = NGIN::Scene::ToneMapper((unsigned(p.tone) + 1) % NGIN::Scene::ToneNames.size());
                    if (input.Pressed(Key::F7))
                    {
                        p.automatic = !p.automatic;
                        display.freeze = false;
                    }
                    if (input.Pressed(Key::F8) && p.automatic)
                        display.freeze = !display.freeze;
                    constexpr std::array views{"Scene", "Histogram", "False color", "Calibration"};
                    if (input.Pressed(Key::F10))
                        display.view = NGIN::Renderer::PostView((unsigned(display.view) + 1) % views.size());
                    notice = std::format("F6 {}  |  F7 {}  |  F8 {}  |  F10 {}", NGIN::Renderer::ToneName(p.tone),
                                         p.automatic ? "Auto" : "Manual", p.automatic && display.freeze ? "Held" : "Freeze",
                                         views[unsigned(display.view)]);
                    noticeEnd = Clock::now() + std::chrono::seconds(3);
                    std::cout << notice << '\n';
                    if (!game) window.SetTitle(notice.c_str());
                }
                if (!o.benchmark && !o.replay && input.Pressed(Key::F4))
                {
                    const bool exported = G::DiagnosticLog::Current().Export();
                    notice = exported ? "Issue report saved" : "Cannot save issue report";
                    noticeEnd = Clock::now() + std::chrono::seconds(3);
                    std::cout << notice << '\n';
                    if (!game)
                        window.SetTitle(notice.c_str());
                    hud.Reset();
                }
                if (!game && !notice.empty() && Clock::now() >= noticeEnd)
                {
                    window.SetTitle(title.c_str());
                    notice.clear();
                }
                if (focused != input.focused || !input.width || !input.height || !chain)
                    hud.Reset();
                focused = input.focused;
                const auto now = Clock::now();
                const double dt = std::clamp(std::chrono::duration<double>(now - last).count(), 0., .125);
                last = now;
                if (input.quit || input.Pressed(Key::Escape))
                {
                    if (o.benchmark || o.replay)
                        throw std::runtime_error("Run interrupted");
                    break;
                }
                if (!input.width || !input.height)
                {
                    if (o.benchmark)
                        throw std::runtime_error("Benchmark window minimized");
                    std::this_thread::sleep_for(std::chrono::milliseconds(12));
                    continue;
                }
                if (!chain || width != input.width || height != input.height)
                {
                    if (o.benchmark && presented)
                        throw std::runtime_error("Benchmark window resized");
                    renderer.Drain();
                    chain.reset();
                    width = input.width;
                    height = input.height;
                    chain = Require(gpu.CreateSwapchain({handle, width, height, !o.benchmark}));
                }
                auto image = chain->Acquire();
                if (!image)
                {
                    recover(image.error());
                    continue;
                }

                double progress = o.benchmark && presented >= Warmup
                                      ? double(presented - Warmup) / std::max(1u, o.benchmark - 1)
                                      : 0.;
                if (o.replay)
                {
                    // A lost surface can force a retry of the same simulation tick.
                    if (!replayStepped)
                        game->Step(ReplayInput(presented));
                    replayStepped = true;
                    seconds = o.time + (presented + 1) / 60.;
                }
                else if (o.benchmark)
                {
                    const double duration =
                        scene.camera.Size() ? double(scene.camera[scene.camera.Size() - 1].tick) / 60 : 1;
                    seconds = o.time + progress * o.laps * (o.weather.ravine ? o.Duration() : duration);
                    // Reversal only changes camera travel. The wind clock always moves forwards.
                    if (o.world)
                    {
                        const double path = progress * o.laps;
                        progress = 1 - std::abs(std::fmod(path, 2.) - 1.);
                        if (o.reverse)
                            progress = 1 - progress;
                        if (o.drops)
                        {
                            constexpr std::array locations{0., .49, .12, .87, .36, .95, .6, .21, 1., 0.};
                            progress =
                                locations[std::min(locations.size() - 1, std::size_t(progress * locations.size()))];
                        }
                    }
                }
                else if (!game)
                    seconds += dt;
                else if (input.focused)
                {
                    if (input.Pressed(Key::R))
                    {
                        game = start();
                        remaining = 0;
                        dragTurn = dragLook = 0;
                        lift = jump = false;
                    }
                    if (input.Pressed(Key::F5) || input.Pressed(Key::F9))
                    {
                        try
                        {
                            const bool saving = input.Pressed(Key::F5);
                            if (saving)
                                game->Save(o.save);
                            else
                                game->Restore(o.save);
                            notice = saving ? "Saved" : "Restored";
                        }
                        catch (const std::exception& e)
                        {
                            notice = e.what();
                        }
                        noticeEnd = now + std::chrono::seconds(3);
                    }
                    auto controls = ReadInput(input);
                    // Integrate pointer motion once, including sub-tick input
                    // at high display rates. Held arrows apply every tick.
                    if (input.Down(Key::MouseRight))
                    {
                        dragTurn += input.deltaX * .09f;
                        dragLook -= input.deltaY * .13f;
                    }
                    lift |= controls.lift || input.Pressed(Key::E);
                    jump |= controls.jump || input.Pressed(Key::Space) || input.Pressed(Key::J);
                    remaining += dt;
                    while (remaining >= NGIN::World::World::FixedSeconds)
                    {
                        auto tick = controls;
                        tick.turn += std::exchange(dragTurn, 0.f);
                        tick.look += std::exchange(dragLook, 0.f);
                        tick.lift = std::exchange(lift, false);
                        tick.jump = std::exchange(jump, false);
                        game->Step(tick);
                        remaining -= NGIN::World::World::FixedSeconds;
                    }
                    seconds = o.time + game->Snapshot().tick * NGIN::World::World::FixedSeconds;
                }
                else
                {
                    remaining = 0;
                    dragTurn = dragLook = 0;
                    lift = jump = false;
                }

                if (game && !o.replay)
                {
                    auto label = "Alder Reach  |  " + game->Status() + "  |  F5 save   F9 load   R restart";
                    if (now < noticeEnd)
                        label += "  |  " + notice;
                    if (title != label)
                    {
                        window.SetTitle(label.c_str());
                        title = std::move(label);
                    }
                }
                if (o.weather.ravine && !o.benchmark)
                {
                    progress = std::fmod(o.progress + (seconds - o.time) / o.Duration(), 2.);
                    if (progress > 1)
                        progress = 2 - progress;
                    if (!manual)
                        pose = o.Camera(float(progress));
                    if (input.focused)
                    {
                        if (o.world || o.sponza)
                        {
                            if ((input.Pressed(Key::P) || (input.Pressed(Key::H) && o.Demo()) ||
                                 ((input.Pressed(Key::C) || input.Pressed(Key::V)) && o.sponza)) && !o.lighting.repair)
                            {
                                using Mode = R::IndirectMode;
                                if (input.Pressed(Key::V) && o.sponza)
                                    o.lighting.indirect = Mode::SplitRC;
                                else if (input.Pressed(Key::C) && o.sponza)
                                    o.lighting.indirect = Mode::DDGI;
                                else if (input.Pressed(Key::H) && o.Demo())
                                    o.lighting.indirect = Mode::Hybrid;
                                else
                                    o.lighting.indirect = o.lighting.indirect == Mode::SurfaceCache
                                        ? Mode::IrradianceProbes : Mode::SurfaceCache;
                                o.lighting.view = LightingView::Surface;
                                o.lighting.giDiagnostic = 0;
                                o.overlay = 0;
                                renderer.SetLighting(o.lighting);
                                title = o.sponza ? indoorTitle() : std::string(IndirectName(o.lighting)) +
                                        "  |  P switch GI   I lighting" + (o.Demo() ? "   H hybrid   B filter" : "");
                                window.SetTitle(title.c_str());
                            }
                            if (input.Pressed(Key::N) && o.sponza && o.lighting.indirect == R::IndirectMode::DDGI &&
                                o.lighting.view == LightingView::Surface && !o.lighting.giDiagnostic && !o.overlay)
                            {
                                const auto next = (unsigned(o.weather.contact) + 1) % ContactNames.size();
                                o.weather.contact = Weather::Contact(next);
                                title = indoorTitle();
                                window.SetTitle(title.c_str());
                            }
                            if (input.Pressed(Key::B) && o.Demo() && o.lighting.indirect == R::IndirectMode::SurfaceCache &&
                                o.lighting.view == LightingView::Surface && !o.overlay && o.lighting.adaptiveFilter &&
                                o.lighting.stochasticGather && o.lighting.history >= 8)
                            {
                                using Filter = Weather::SurfaceFilter;
                                bool stable = o.weather.surfaceFilter != Filter::Stable;
                                o.weather.surfaceFilter = stable ? Filter::Stable : Filter::Original;
                                title = o.sponza ? indoorTitle() : stable ? "Surface GI  |  Stable   B original"
                                                                         : "Surface GI  |  Original   B stable";
                                window.SetTitle(title.c_str());
                            }
                            if (input.Pressed(Key::I))
                            {
                                o.lighting.giDiagnostic = 0;
                                o.lighting.view = LightingView((unsigned(o.lighting.view) + 1) % 5);
                                if (o.lighting.indirect == R::IndirectMode::Off)
                                    o.lighting.indirect = R::IndirectMode::SurfaceCache;
                                if ((o.lighting.indirect == R::IndirectMode::IrradianceProbes ||
                                     o.lighting.indirect == R::IndirectMode::DDGI ||
                                     o.lighting.indirect == R::IndirectMode::SplitRC) &&
                                    o.lighting.view == LightingView::Patches)
                                    o.lighting.view = LightingView::Direct;
                                G::DiagnosticLog::Current().Record("lighting", NGIN::Log::LogLevel::Info,
                                    std::format("GI mode {}", unsigned(o.lighting.view)));
                                o.overlay = 0;
                                renderer.SetLighting(o.lighting);
                                const char* names[]{"Ambient", IndirectName(o.lighting), "Indirect", "Patches", "Direct"};
                                const char* sceneName = !o.probeRoom.empty() ? "GI room" : o.sponza ? "Sponza"
                                                           : o.stream.chapel ? "Chapel" : o.worldName.c_str();
                                title = std::string(sceneName) + "  |  " + names[unsigned(o.lighting.view)] +
                                        "  |  I lighting   J/K sun   R reset";
                                window.SetTitle(title.c_str());
                            }
                            o.weather.azimuth += float(dt) * 27 * (int(input.Down(Key::K)) - int(input.Down(Key::J)));
                            if ((o.stream.chapel || o.lighting.sphereEmitters || !o.probeRoom.empty()) && input.Pressed(Key::L))
                            {
                                o.lighting.emission = o.lighting.emission > 0 ? 0 : 1;
                                G::DiagnosticLog::Current().Record("lighting", NGIN::Log::LogLevel::Info,
                                    std::format("Emission {}", o.lighting.emission));
                                if (o.stream.chapel)
                                    o.lighting.lamps = o.lighting.emission;
                                renderer.SetLighting(o.lighting);
                            }
                            if (o.probeRoom == "divider" && input.Pressed(Key::O))
                            {
                                o.door = o.door > .5f ? 0 : 1;
                                renderer.Load(ProbeRoom(o.door, false, false));
                            }
                            if (o.stream.chapel && input.Pressed(Key::O))
                            {
                                o.door = o.door > .5f ? 0 : 1;
                                renderer.ReplaceArchitecture(BuildChapel(directory, o.door));
                            }
                        }
                        if (input.Pressed(Key::R))
                        {
                            seconds = o.time;
                            pose = o.Camera(o.progress);
                            manual = o.shot != "flight";
                            walking = false;
                            if (effects)
                                effects->Reset();
                        }
                        if (input.Pressed(Key::G))
                        {
                            stride = 0;
                            walking = !walking;
                            manual = true;
                        }
                        auto axis = [&](Key a, Key b) { return float(input.Down(a)) - float(input.Down(b)); };
                        const float x = axis(Key::D, Key::A), z = axis(Key::W, Key::S), y = axis(Key::E, Key::Q);
                        const float turn = axis(Key::Right, Key::Left), tilt = axis(Key::Up, Key::Down);
                        if (x || y || z || turn || tilt || input.Down(Key::MouseRight))
                            manual = true;
                        if (manual)
                        {
                            const float speed = float(dt) * (input.Down(Key::Shift) ? (o.world ? 120.f : 32.f)
                                                             : walking              ? 3.4f
                                                                                    : 8.f);
                            const float mouse = input.Down(Key::MouseRight) ? .0028f : 0.f;
                            pose.yaw += input.deltaX * mouse + turn * float(dt) * 1.3f;
                            pose.pitch =
                                std::clamp(pose.pitch - input.deltaY * mouse + tilt * float(dt), -1.54f, 1.54f);
                            const auto before = pose;
                            pose.x = std::clamp(pose.x + speed * (x * std::cos(pose.yaw) + z * std::sin(pose.yaw)),
                                                -o.LimitX(), o.LimitX());
                            pose.z = std::clamp(pose.z + speed * (x * std::sin(pose.yaw) - z * std::cos(pose.yaw)),
                                                -o.LimitZ(), o.LimitZ());
                            if (effects && walking)
                            {
                                stride += std::hypot(pose.x - before.x, pose.z - before.z);
                                if (stride >= 1.65f)
                                {
                                    stride = std::fmod(stride, 1.65f);
                                    effects->Impact(seconds, pose.x, pose.z);
                                }
                            }
                            const float ground = o.Floor(pose.x, pose.z);
                            pose.y = walking ? ground + 1.62f
                                             : std::clamp(pose.y + y * speed, ground + .32f, o.world ? 550.f : 215.f);
                        }
                    }
                }
                auto frame = game ? Follow(*game, pack, float(seconds) * scene.wind)
                                  : Shot(o, objects, pack, scene, progress, float(seconds),
                                         manual && !o.benchmark ? &pose : nullptr);
                frame.weather = o.weather;
                if (!o.benchmark && !o.replay)
                {
                    if (effects && input.Pressed(Key::Space))
                        effects->Impact(seconds, frame.eye[0] + frame.forward[0] * 3.5f,
                                        frame.eye[2] + frame.forward[2] * 3.5f);
                    frame.weather.display.elapsed = float(dt);
                    frame.weather.display.cut = input.Pressed(Key::R) || input.Pressed(Key::F9);
                }
                profile.Enable(renderer, hud.Expanded());
                const auto submitting = Clock::now();
                renderer.Present(frame, *image);
                const bool warming = o.benchmark && presented < Warmup;
                const auto index = o.benchmark && !warming ? presented - Warmup : presented;
                std::vector<std::string> details;
                if (hud.Expanded() && hud.Refreshing())
                {
                    details = profile.Details(index);
                    details.push_back(std::format("GEOMETRY DRAWS {}", renderer.GeometryDraws()));
                    details.push_back(std::format("PACK ASSETS {}  OBJECTS {}", pack.Count(), objects.objects.Size()));
                    const auto budget = gpu.Budget();
                    if (budget.available)
                        details.push_back(std::format("VRAM {} / {} MIB", budget.usage >> 20, budget.budget >> 20));
                    if (o.world)
                    {
                        const auto stream = renderer.Streaming();
                        details.push_back(std::format("PAGES {}  PENDING {}", stream.pages, stream.pending));
                    }
                }
                hudPoint = hud.Draw(*image, details);
                const double cpuMs = std::chrono::duration<double, std::milli>(Clock::now() - submitting).count();
                if (auto shown = chain->Present(); !shown)
                {
                    recover(shown.error());
                    continue;
                }
                const auto completed = Clock::now();
                const double interval = std::chrono::duration<double, std::milli>(completed - previousPresent).count();
                hud.Presented(completed);
                profile.Record(renderer, index, warming, cpuMs, presented ? interval : 0., hudPoint);
                if (presented && !retries)
                    G::DiagnosticLog::Current().Frame({frame.eye[0], frame.eye[1], frame.eye[2]},
                        {frame.forward[0], frame.forward[1], frame.forward[2]}, width, height, interval);
                if (o.benchmark && presented >= Warmup)
                {
                    intervals.push_back(interval);
                    if (!o.trace.empty())
                        samples.push_back({progress, frame.eye, renderer.Streaming()});
                }
                previousPresent = completed;
                ++presented;
                retries = 0;
                replayStepped = false;
            }
            renderer.Drain();
            if (hudPoint.value)
                Require(gpu.Wait(hudPoint));
            if (!o.trace.empty())
                WriteTrace(o, intervals, samples);
            if (o.benchmark)
                Timings(intervals, width, height, o);
            if (o.replay)
                Report(*game, presented);
        }
        // Pin both the source pack revisions and Meadow's external kit.
        // Paths, drive letters and file timestamps never enter the hash.
        auto WorldAssets(const std::filesystem::path& directory, const Pack& pack) -> NGIN::UInt64
        {
            std::vector<NGIN::UInt64> revisions;
            for (NGIN::UIntSize i = 0; i < pack.Count(); ++i)
            {
                const auto id = *pack.IdAt(i);
                revisions.push_back(id.value);
                if (const auto mesh = pack.Mesh(id))
                    revisions.push_back(mesh->revision);
                else if (const auto texture = pack.Texture(id))
                    revisions.push_back(texture->revision);
                else
                    throw std::runtime_error("Unknown asset in world pack");
            }
            for (const auto name : {"trees.bin", "sward.bin", "outcrop.bin", "wood.bin", "spray.bin"})
            {
                const auto path = (directory / name).u8string();
                NGIN::IO::FileView file;
                if (!file.Open(NGIN::IO::Path(reinterpret_cast<const char*>(path.c_str()))) || file.Data().empty())
                    throw std::runtime_error("Missing or unreadable world asset " + std::string(name));
                const auto bytes = file.Data();
                revisions.push_back(NGIN::Hashing::FNV1a64(reinterpret_cast<const NGIN::UInt8*>(bytes.data()), bytes.size()));
            }
            return NGIN::Hashing::FNV1a64(reinterpret_cast<const NGIN::UInt8*>(revisions.data()),
                                          revisions.size() * sizeof(NGIN::UInt64));
        }

        void Bake(Options& options, const Landscape& landscape, NGIN::UInt64 assets)
        {
            static std::atomic_flag s_cancel;
            std::signal(SIGINT, [](int) { s_cancel.test_and_set(); });
            std::stop_source stop;
            std::jthread monitor([&](std::stop_token done) {
                while (!done.stop_requested() && !s_cancel.test())
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                if (s_cancel.test()) stop.request_stop();
            });
            options.cookSettings.cancel = stop.get_token();
            const auto start = Clock::now();
            const auto report = CookWorld(options.cook, landscape, options.Large(), assets, options.cookSettings);
            const auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
            std::cout << options.worldName << " | " << options.cook.string() << " | evaluated " << report.evaluated
                      << " reused " << report.reused << " pages in " << report.chunks << " chunks | new chunk bytes "
                      << report.newBytes << " published bytes " << report.publishedBytes << " | " << seconds
                      << " s | digest " << std::hex << report.digest << std::dec << '\n';
        }
    } // namespace

    int Player(int argc, char** argv, const std::filesystem::path& directory, const Snapshot& snapshot,
               const Pack& pack, const NGIN::Scene::Document& document)
    {
        auto options = Parse(argc, argv, directory, document);
        const auto& landscape = document.landscape;
        if (options.world && options.stream.authored)
            options.edits = &landscape;
        if (!options.cook.empty() || !options.baked.empty())
        {
            const auto assets = WorldAssets(directory, pack);
            if (!options.cook.empty())
            {
                Bake(options, landscape, assets);
                return 0;
            }
            auto baked = std::make_shared<BakedWorld>(BakedWorld::Open(options.baked));
            if (baked->Revision() != RevisionOf(landscape, options.Large(), assets))
                throw std::runtime_error("Baked world extent, inputs or assets changed. Re-run --cook-world.");
            baked->Validate();
            options.stream.baked = std::move(baked);
            options.worldName += " (baked)";
        }
        auto valley = options.weather.ravine && !options.world && !options.sponza ? RavineObjects() : Snapshot{};
        const auto& objects = options.weather.ravine && !(options.world && options.stream.authored) ? valley : snapshot;
        auto& log = G::DiagnosticLog::Current();
        const auto asset = options.sponza ? directory / "sponza.bin" :
                           options.stream.chapel ? directory / "chapel.bin" :
                           options.world && !options.stream.authored ? directory / "basin.scene.json" : options.scene;
        log.Configure(argv[0], asset, std::format(
            "{} shot={} gi={} gi-profile={} quality={} shadow={} sunMap={} aa={} contact={} overlay={} "
            "temporal={} reactive={} leafAA={} historyView={} textureMiB={} budgetMiB={} grass={} authored={} "
            "exposure={} tone={} contactDetail={} repair={} ev={} automatic={} bloom={} postView={}",
            options.sponza ? "sponza" : options.stream.chapel ? "chapel" :
            options.world ? (options.stream.size == LandscapeSize::Stress ? "stress" : options.Large() ? "reach" : "sector") :
            options.weather.ravine ? "ravine" : "meadow", options.shot, unsigned(options.lighting.view), options.giProfile,
            options.weather.quality, options.shadow, unsigned(options.weather.sunMap), unsigned(options.weather.spatial),
            options.weather.traceContact, options.overlay, options.stream.temporal, options.stream.reactive,
            options.stream.leafAA, options.stream.historyView,
            options.stream.textureMiB, options.stream.budgetMiB, options.stream.grass, options.stream.authored,
            options.weather.exposure, NGIN::Renderer::ToneName(options.weather.display.post.tone), ContactNames[unsigned(options.weather.contact)],
            options.lighting.repair, options.weather.display.post.ev, options.weather.display.post.automatic,
            options.weather.display.post.bloom, unsigned(options.weather.display.view)));
        options.device.diagnostic = &G::DiagnosticLog::Validation;
        auto gpu = Device(options);
        log.Device(gpu->Info());
        std::unique_ptr<WorldEffects> effects;
        Renderer renderer(*gpu, options.shadow, options.supersample);
        if (!options.effects.empty())
        {
            auto floor = [&](float x, float z) { return options.Floor(x, z); };
            effects = std::make_unique<WorldEffects>(*gpu, options.effects, floor, landscape.wind * options.weather.wind);
            renderer.SetSceneLayer(effects.get());
        }
        if (options.sampling) renderer.SetAntialias(*options.sampling);
        renderer.SetDisplayDirectory(directory);
        if (options.Demo())
        {
            auto models = !options.probeRoom.empty()
                              ? ProbeRoom(options.door, options.probeRoom == "sealed", options.probeRoom == "uniform")
                              : options.sponza ? LoadSponza(directory / "sponza.bin") : BuildChapel(directory, options.door);
            if (options.EmissionGallery())
                AddSponzaEmitters(models, options.lighting);
            PlaceArchitecture(valley, models);
            if (options.sponza)
                renderer.Load(models);
            else
                renderer.OpenWorld(directory / "trees.bin", options.stream, &models);
        }
        else if (options.world)
            renderer.OpenWorld(directory / "trees.bin", options.stream);
        else
            renderer.Load(options.weather.ravine ? LoadRavine(directory / "trees.bin")
                                                 : LoadGeometry(directory / "trees.bin"));
        if (options.edits)
            renderer.SetLandscape(landscape);
        renderer.SetLighting(options.lighting);
        std::cout << (options.sponza           ? "Sponza | "
                      : options.stream.chapel  ? "Chapel | "
                      : options.world          ? options.worldName + " | "
                      : options.weather.ravine ? "River Tarn | "
                                               : "Alder Reach | ")
                  << gpu->Info().adapter << " | " << (gpu->Info().api == G::Api::Vulkan ? "Vulkan" : "D3D12") << " | "
                  << objects.objects.Size() << " instances\n";
        if (options.lighting.view != LightingView::Ambient)
        {
            const auto& config = options.lighting;
            bool hardware = R::UseRayQueries(config.trace, gpu->Info().rayQueries);
            if (config.indirect == R::IndirectMode::SplitRC)
                std::cout << "Split RC | " << (hardware ? "hardware" : "compute") << " | rays " << config.splitRays
                          << ", short rays " << (config.splitContact ? "adaptive" : "off")
                          << ", merge " << (config.splitMerge && config.giDiagnostic != 40 ? "on" : "off") << '\n';
            else if (config.indirect == R::IndirectMode::DDGI)
                std::cout << "DDGI | " << (hardware ? "hardware" : "compute") << " | levels " << config.probeLevels
                          << ", budget " << config.probeBudget << ", contact " << ContactNames[unsigned(options.weather.contact)]
                          << ", rays " << config.probeRays << ", refinement " << (config.probeRefine ? "on" : "off") << '\n';
            else if (config.indirect == R::IndirectMode::IrradianceProbes)
                std::cout << "Irradiance probes | " << (hardware ? "hardware" : "compute") << " | rays "
                          << config.probeRays << ", density " << config.probeDensity << '\n';
            else if (config.view == LightingView::Reference)
                std::cout << "Reference | hardware | rays 128, bounces " << config.bounces << '\n';
            else
            {
                const bool live =
                    options.device.presentation || options.filmRate || options.sequence || options.stream.cold;
                if (config.indirect == R::IndirectMode::Hybrid)
                    std::cout << "Hybrid GI | " << config.probeRays << " probe rays, density " << config.probeDensity
                              << ", detail " << config.hybridDetail << '\n';
                std::cout << "Surface cache | " << (hardware ? "hardware" : "compute") << " | patches "
                          << config.capacity << ", rays " << (live ? config.rays : config.StillPaths(hardware));
                if (live && config.WarmupPaths(hardware))
                {
                    if (options.weather.surfaceFilter == Weather::SurfaceFilter::Stable)
                        std::cout << " (masonry warmup 2 x 32 + 6 x 16)";
                    else
                        std::cout << " (first two updates " << config.WarmupPaths(hardware) << ", twice that on masonry)";
                }
                std::cout << ", bounces " << config.bounces << ", gather "
                          << (config.stochasticGather ? "stochastic" : "grid") << ", bounce cache "
                          << (live && config.ReuseBounces() ? "on" : "off") << ", GI profile " << options.giProfile
                          << ", adaptive " << (live && config.AdaptivePaths(hardware) ? "on" : "off") << ", history "
                          << (live ? config.history : 1u) << ", GI resolution "
                          << (config.quarterResolution ? "quarter" : "half") << ", filter "
                          << (config.adaptiveFilter ? "adaptive" : "fixed") << ", patch detail "
                          << (config.adaptiveDetail ? "adaptive" : "fixed") << ", guiding "
                          << (config.guiding ? "on" : "off") << '\n';
            }
        }
        FrameProfile profile(*gpu, options.timings, options.disableTimings,
                             options.benchmark ? options.benchmark : 10000u, options.trace);
        if (options.device.presentation)
            Window(*gpu, renderer, profile, options, objects, pack, landscape, directory, effects.get());
        else
            Offscreen(renderer, profile, options, objects, pack, landscape, directory);
        profile.Finish(renderer);
        if (effects)
            std::cout << "World effects | seeds and dust | " << effects->SampleCount() << " samples on final lit frame\n";
        const auto [nearCount, farCount] = renderer.ShadowUpdates();
        if (options.world)
        {
            const auto stats = renderer.Streaming();
            std::cout << "Surface bytes " << stats.surfaceBytes << ", grass triangles " << stats.grassTriangles << '\n';
            std::cout << "Area " << (options.Large() ? "3072x5120" : "1024x1024") << " m, logical stems "
                      << stats.logical << " | resident " << stats.pages << ", selected " << stats.selected
                      << ", visible " << stats.visible << ", submitted stems " << stats.individual << ", proxies "
                      << stats.proxies << ", mesh groups " << stats.meshGroups << "\nStreaming bytes " << stats.resident
                      << ", peak " << stats.peak << ", upload " << stats.uploaded << ", largest batch "
                      << stats.peakUpload << "\nLoads " << stats.loads << ", evictions " << stats.evictions
                      << ", stale " << stats.stale << ", denied " << stats.denied << ", pending " << stats.pending
                      << ", peak pending " << stats.peakPending << ", parent fallback " << stats.fallback
                      << ", peak fallback " << stats.peakFallback << ", blending " << stats.transitions << "\n";
        }
        if (options.weather.localMode == R::LocalMode::Clustered)
        {
            const auto stats = renderer.LocalLighting();
            std::cout << "Clustered local | " << stats.lights << " lights, " << stats.shadowed << " shadowed, "
                      << stats.faces << " faces, " << stats.atlasBytes << " atlas bytes, " << stats.redrawn << " redrawn\n";
        }
        std::cout << "Sun shadow updates | near " << nearCount << ", distant " << farCount << '\n';
        if (nearCount)
            std::cout << "Detail shadow draws per frame | " << double(renderer.DetailDraws()) / nearCount << '\n';
        if (nearCount)
            std::cout << "Scene triangles submitted per frame across all views | "
                      << renderer.TriangleCount() / nearCount << '\n';
        return 0;
    }
} // namespace Meadow
