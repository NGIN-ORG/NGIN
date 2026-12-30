#include "ScenePreview.hpp"
#include <NGIN/Graphics/DiagnosticLog.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace NGIN::Editor
{
    auto LoadPreviewModule(const Options& options) -> PreviewModule
    {
        const auto& file = options.previewLibrary;
        if (file.empty()) return {};
        if (!file.is_absolute() || !std::filesystem::is_regular_file(file))
            throw std::runtime_error("Expected a trusted preview library at " + file.string());
        const auto path = file.generic_u8string();
        return PreviewModule(std::in_place, std::string_view(reinterpret_cast<const char*>(path.data()), path.size()));
    }

    ScenePreview::ScenePreview(const PreviewModule& library, Controller& app, Graphics::Device& device,
                               const Options& options)
        : m_app(app), m_device(device), m_strict(!options.device.presentation || options.frames)
    {
        if (!library) return;
        m_module = options.previewLibrary;
        m_provider = library->Resolve<GetPreviewProvider>(PreviewEntry)();
        if (!m_provider || m_provider->version != PreviewProvider::Version || !m_provider->create ||
            !m_provider->draw || !m_provider->destroy || !m_provider->groundHeight)
            throw std::runtime_error("Incompatible scene preview provider");
        // Only the explicit source may use this code. Workspace metadata and
        // authored scenes cannot name a module or opt another product into it.
        for (; m_source < app.sources.Size(); ++m_source)
        {
            const auto& source = app.sources[m_source];
            if (source.files.scene == options.previewScene) break;
        }
        if (m_source == app.sources.Size()) throw std::runtime_error("Preview source is unavailable");
        Update(0);
    }

    ScenePreview::~ScenePreview()
    {
        Disable();
    }

    void ScenePreview::Release()
    {
        // A live project's owned simulation cannot survive losing its provider.
        if (m_app.Playing() && m_app.previewPlay) m_app.Invoke(Action::Play);
        m_app.previewPick = nullptr;
        m_app.supportsWeather = false;
        m_app.supportsPostProcessing = m_app.freezeExposure = false;
        m_app.supportsRendering = m_app.supportsLights = m_app.supportsSurfaceGI = false;
        m_app.postDebug = 0;
        m_app.supportsStreamLighting = m_app.supportsSunViews = false;
        m_app.previewPlay = nullptr;
        m_app.previewStop = nullptr;
        m_app.previewContext = nullptr;
        m_app.previewHit = {};
        m_app.previewStats = {};
        if (m_context) m_provider->destroy(m_context);
        m_context = nullptr;
    }

    void ScenePreview::Disable()
    {
        Release();
        m_provider = nullptr;
        m_app.groundHeight = nullptr;
        m_app.streamExtent = {};
        m_app.landscapeSupported = true;
        m_app.pinnedView = false;
        m_app.previewAvailable = m_app.previewLit = false;
        m_app.projectPlayRequired = false;
    }

    void ScenePreview::Update(F64 seconds)
    {
        if (!m_provider) return;
        if (m_app.active != m_source)
        {
            // Controller::Open clears the previous source's flags and callbacks.
            Release();
            return;
        }
        if (!m_app.previewAvailable)
        {
            Release();
            if (m_provider->select)
            {
                const auto* variant = m_provider->select(m_app.Document().Document());
                if (!variant || variant->version != PreviewProvider::Version || !variant->create ||
                    !variant->draw || !variant->destroy || !variant->groundHeight)
                    throw std::runtime_error("Invalid document preview variant");
                m_provider = variant;
            }
            if (m_provider->originMesh)
                if (auto valid = m_app.m_scene->session.RequireOriginMesh(m_provider->originMesh); !valid)
                    throw std::runtime_error(valid.error().CStr());
            m_revision.reset();
            m_app.previewRendering = m_provider->defaults;
            m_app.projectPlayRequired = m_provider->play != nullptr;
            m_app.previewWeather = m_provider->weather;
            m_app.groundHeight = m_provider->groundHeight;
            m_app.landscapeSupported = m_provider->supportsLocalLandscape;
            if (m_provider->streamAnnotation &&
                m_app.Document().Document().authoring.Annotation(m_provider->streamAnnotation) == "true")
            {
                if (!m_provider->streamGround || !(m_provider->streamExtent[0] > 0 && m_provider->streamExtent[1] > 0))
                    throw std::runtime_error("Invalid streamed preview provider");
                m_app.groundHeight = m_provider->streamGround;
                m_app.streamExtent = m_provider->streamExtent;
                m_app.landscapeSupported = true;
            }
            m_app.supportsSunViews = m_provider->supportsSunViews;
            m_app.supportsPostProcessing = m_provider->supportsPostProcessing;
            m_app.supportsRendering = m_provider->supportsRendering;
            m_app.supportsLights = m_provider->supportsLights;
            m_app.supportsSurfaceGI = m_provider->supportsSurfaceGI;
            if (m_app.supportsSurfaceGI) m_app.previewLighting = PreviewLighting::Surface;
            m_app.previewAvailable = m_app.previewLit = true;
            m_app.supportsStreamLighting = m_app.Streaming() && m_provider->supportsStreamLighting;
            m_app.indirectMask = m_app.supportsSurfaceGI || m_app.supportsStreamLighting
                ? m_provider->indirectMask : PreviewBit(PreviewIndirect::Off);
            const auto& keys = m_app.Document().Document().landscape.camera;
            if (keys.Size()) m_app.Seek(F64(keys[0].tick));
            m_app.Reflow();
            m_seconds = m_tick = 0;
            m_running = false;
        }
        const auto revision = m_app.Document().Revision();
        if (m_app.supportsRendering && m_revision != revision)
        {
            auto saved = m_app.Document().Document().Rendering();
            if (!m_revision || saved != m_saved)
            {
                auto selected = m_provider->defaults;
                if (m_app.indirectMask == PreviewBit(PreviewIndirect::Off)) selected.indirect = PreviewIndirect::Off;
                if (saved)
                {
                    const auto parse = [](const auto& names, std::string_view key) {
                        for (unsigned i = 0; i < std::size(names); ++i)
                            if (key == names[i]) return i;
                        throw std::runtime_error("Unknown rendering technique " + std::string(key));
                    };
                    selected.indirect = PreviewIndirect(parse(PreviewIndirectNames, saved->indirect));
                    selected.aa = PreviewSampling(parse(PreviewSamplingNames, saved->aa));
                    selected.fixedResolution = saved->fixedResolution;
                    selected.shadowSize = saved->shadowSize;
                    selected.shadowBudget = saved->shadowBudget;
                    if (saved->surface.model != Scene::SurfaceModel::Default)
                    {
                        if (selected.surface.model != saved->surface.model)
                            throw std::runtime_error("Saved surface GI settings require a different receiver type");
                        selected.surface = saved->surface;
                    }
                    if (!(m_app.indirectMask & PreviewBit(selected.indirect)))
                        throw std::runtime_error("This preview cannot render " + saved->indirect);
                }
                m_app.previewRendering = selected;
                m_app.Reflow();
                m_saved = std::move(saved);
            }
            m_revision = revision;
        }
        const auto& land = m_app.land;
        if (m_app.Playing()) m_seconds = m_app.Snapshot().tick * World::World::FixedSeconds;
        else if (land.running || m_running || m_tick != land.tick) m_seconds = land.tick / 60.;
        else if (m_app.previewLit) m_seconds += seconds;
        m_tick = land.tick;
        m_running = land.running;
    }

    auto ScenePreview::Failed(const char* reason) -> bool
    {
        // The text is borrowed from the module until the next call.
        const auto message = std::string("Lit preview unavailable. ") + reason;
        Graphics::DiagnosticLog::Current().Record("preview", Log::LogLevel::Error, message);
        Release();
        if (m_strict) throw std::runtime_error(message);
        m_app.Invoke(Action::Preview);
        m_app.message = message;
        return false;
    }

    auto ScenePreview::Draw(const Graphics::AcquiredImage& image) -> bool
    {
        const auto& v = m_app.viewport;
        if (!m_provider || !m_app.previewLit || m_app.active != m_source || !v.width || !v.height) return false;
        const auto w = image.desc.width, h = image.desc.height;
        const auto pixel = [](F64 value, F64 size, UInt32 extent) {
            return UInt32(std::round(std::clamp(value / size, 0., 1.) * extent));
        };
        const auto x = pixel(v.x, m_app.width, w), y = pixel(v.y, m_app.height, h);
        const auto right = pixel(v.x + v.width, m_app.width, w), bottom = pixel(v.y + v.height, m_app.height, h);
        if (right <= x || bottom <= y) return false;
        if (!m_context || m_format != image.desc.format)
        {
            Release();
            m_format = image.desc.format;
            if (auto error = m_provider->create(m_device, m_format, m_context)) return Failed(error);
            if (!m_context) return Failed("Provider returned an empty context");
        }
        const auto& camera = m_app.camera;
        const auto eye = camera.Origin();
        const auto forward = camera.Direction(v, Math::Vector2D{v.x + .5 * v.width, v.y + .5 * v.height});
        // In-progress brush samples are drawn by the editor. Rebuild the
        // authored terrain only at the stroke's transaction boundary.
        m_app.previewStats = {};
        const bool inspect = m_app.Streaming() || m_app.Showing(Panel::Details);
        const bool pinned = m_app.Streaming() && m_app.pinnedView;
        const auto second = pinned ? m_app.pinnedCamera.Origin() : eye;
        const auto& document = m_app.Document().Document();
        const PreviewFrame frame{image.texture, w, h, x, y, right - x, bottom - y, m_app.Snapshot(),
            m_app.PlanPreview(true), {eye.X(), eye.Y(), eye.Z()},
            {forward.X(), forward.Y(), forward.Z()},
            std::tan(camera.fov * .5) * (camera.orthographic ? camera.distance : 1.), m_seconds,
            camera.orthographic && m_app.grid && !m_app.Playing() ? PreviewView::TileGrid :
                inspect ? m_app.previewView : PreviewView::Lit, &m_app.previewStats,
            &m_app.Scene().pack, &m_module, m_app.previewWeather, m_app.Streaming(), pinned,
            {second.X(), second.Y(), second.Z()}, m_app.previewLighting,
            m_app.PostPreview(), m_app.freezeExposure, m_app.postDebug, m_app.LightPreview(),
            {document.objects.data(), document.objects.Size()}, m_app.previewRendering, m_app.Playing(),
            &document, m_app.Document().Editing()};
        if (auto error = m_provider->draw(m_context, frame)) return Failed(error);
        m_app.previewContext = m_context;
        m_app.previewPick = m_provider->pick;
        m_app.previewPlay = m_provider->play;
        m_app.previewStop = m_provider->stop;
        m_app.supportsWeather = m_provider->supportsWeather;
        m_app.supportsPostProcessing = m_provider->supportsPostProcessing;
        m_app.supportsRendering = m_provider->supportsRendering;
        m_app.supportsLights = m_provider->supportsLights;
        m_app.supportsSurfaceGI = m_provider->supportsSurfaceGI;
        m_app.supportsSunViews = m_provider->supportsSunViews;
        m_app.supportsStreamLighting = m_app.Streaming() && m_provider->supportsStreamLighting;
        return true;
    }
}
