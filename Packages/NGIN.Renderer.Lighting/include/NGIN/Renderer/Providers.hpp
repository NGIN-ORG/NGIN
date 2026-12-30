#pragma once
#include <NGIN/Renderer/IndirectProviders.hpp>

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Renderer/ViewPipeline.hpp>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace NGIN::Renderer
{
    // Common input for opaque, world-space triangle soup. More specialized hosts
    // can use the native package APIs for streaming, animation or material maps.
    using Position = std::array<float, 3>;
    struct Facet
    {
        std::array<Position, 3> points;
        Position Normal() const
        {
            const auto& [a,b,c] = points;
            Position u{}, v{};
            for (unsigned i = 0; i < 3; ++i)
            {
                u[i] = b[i] - a[i];
                v[i] = c[i] - a[i];
            }
            Position n{u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0]};
            const float length = std::hypot(n[0], n[1], n[2]);
            if (!std::isfinite(length) || length < 1.e-9f) throw std::invalid_argument("Invalid scene facet");
            for (auto& f : n) f /= length;
            return n;
        }
    };
    struct ViewSource
    {
        Graphics::Device& device;
        Graphics::Format format;
        const std::filesystem::path& displayDirectory;
        std::span<const Facet> facets;
    };
    struct ViewFrame
    {
        Graphics::AcquiredImage target;
        Graphics::Rect region;
        Position eye, forward;
        float tanHalfFov;
        std::span<const Scene::Light> lights;
    };
    class SceneView
    {
    public:
        virtual ~SceneView() = default;
        // Submit in queue order. The target ends in ColorAttachment.
        virtual void Draw(const ViewFrame&) = 0;
        virtual void Drain() = 0;
    };

    constexpr unsigned Bit(IndirectMode mode) { return 1u << unsigned(mode); }
    constexpr unsigned Bit(LocalMode mode) { return 1u << unsigned(mode); }
    struct Provider
    {
        std::string id;
        unsigned indirect{}, local{};
        bool compute{}, hardware{}, reflections{};
        std::unique_ptr<SceneView> (*create)(const ViewSource&, const ViewPipeline&){};
        Scene::SurfaceQuality surface{};

        [[nodiscard]] auto Resolve(ViewPipeline request, bool rayQueries) const -> ViewPipeline
        {
            if (unsigned(request.indirect) > unsigned(IndirectMode::SplitRC) || !(indirect & Bit(request.indirect)))
                throw std::invalid_argument(id + " does not support this indirect mode");
            if (request.indirect == IndirectMode::SurfaceCache)
                request.surface = IndirectProviders{indirect, surface}.Resolve(request.surface);
            else if (request.surface != Scene::SurfaceQuality{})
                throw std::invalid_argument("Surface settings require surface GI");
            if (unsigned(request.local) > unsigned(LocalMode::Clustered) || !(local & Bit(request.local)))
                throw std::invalid_argument(id + " does not support this local lighting mode");
            if (request.traceReflections && !reflections)
                throw std::invalid_argument(id + " cannot trace reflections");
            if (unsigned(request.aa) > unsigned(Antialias::Supersample) ||
                unsigned(request.traversal) > unsigned(Traversal::Hardware))
                throw std::invalid_argument("Invalid view configuration");
            (void)request.ShadowSlots();
            if (request.NeedsRays() || request.traversal != Traversal::Automatic)
            {
                const bool hw = UseRayQueries(request.traversal, hardware && rayQueries);
                if (!hw && !compute) throw std::invalid_argument(id + " requires hardware traversal");
                request.traversal = hw ? Traversal::Hardware : Traversal::Compute;
            }
            return request;
        }
    };

    // Owned by the application, no process-global list or implicit plugin loading.
    class ProviderRegistry
    {
    public:
        void Add(Provider provider)
        {
            if (!provider.create || provider.id.empty() || !provider.indirect || !provider.local || !provider.surface.Valid() ||
                (provider.surface.model != Scene::SurfaceModel::Default && !(provider.indirect & Bit(IndirectMode::SurfaceCache))))
                throw std::invalid_argument("Incomplete renderer provider");
            for (const auto& entry : m_providers)
                if (entry.id == provider.id) throw std::invalid_argument("Duplicate renderer " + provider.id);
            m_providers.push_back(std::move(provider));
        }
        [[nodiscard]] auto Providers() const -> std::span<const Provider> { return m_providers; }
        [[nodiscard]] auto Create(std::string_view id, const ViewSource& source, ViewPipeline request) const
            -> std::unique_ptr<SceneView>
        {
            for (const auto& provider : m_providers)
            {
                if (provider.id != id) continue;
                const auto resolved = provider.Resolve(request, source.device.Info().rayQueries);
                auto view = provider.create(source, resolved);
                if (!view) throw std::runtime_error(provider.id + " returned no renderer");
                return view;
            }
            throw std::invalid_argument("Unknown renderer " + std::string(id));
        }

    private:
        std::vector<Provider> m_providers;
    };
}
