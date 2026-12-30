#pragma once

#include <NGIN/Renderer/Meshlet.hpp>
#include <array>
#include <stdexcept>
#include <vector>

namespace NGIN::Renderer::Comparison
{
    namespace G = NGIN::Graphics;
    namespace R = NGIN::Renderer;
    namespace RG = NGIN::RenderGraph;
    constexpr UInt32 Width = 512, Height = 576;
    using Image = std::vector<UInt32>;
    using Items = Containers::Vector<R::Instance>;

    template <class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    struct View
    {
        Math::Matrix4F camera, pixels;
        Items sprites;
    };

    struct Scene
    {
        Items terrain;
        std::array<View, 2> views;
    };

    struct Settings
    {
        bool normals{true}, outline{true}, sprites{true}, inspect{};
        bool meshlets{}, overdraw{}, showLevels{true};
        float errorPixels{12};
        bool singleView{};
    };

    // Host-owned composition. Both shaders and both post-process states are
    // created once, even when a switch currently bypasses one of them.
    class Frame
    {
    public:
        Frame(G::Device& device, G::Format format, const Assets::PackView& pack,
              std::span<const Assets::AssetId> meshes, std::span<const Assets::AssetId> sprites,
              UInt32 instancesPerMesh);
        Frame(const Frame&) = delete;
        auto operator=(const Frame&) -> Frame& = delete;
        auto Capture(const Settings&, const Scene&) -> Image;
        void Present(const G::AcquiredImage&, const Settings&, const Scene&);
        void DrawView(G::Texture target, G::Rect viewport, const Settings&, const Scene&);

    private:
        struct Resources
        {
            G::Device& device;
            std::vector<G::ResourceHandle> handles;
            ~Resources();
            template<class T>
            auto Own(G::Result<T> object) -> T
            {
                const auto handle = Require(std::move(object));
                handles.push_back(handle);
                return handle;
            }
        };
        G::Device& m_device;
        std::vector<Assets::AssetId> m_meshes;
        Resources m_resources;
        G::Buffer m_corners, m_upload, m_rect;
        G::Pipeline m_sky, m_outline, m_split, m_single;
        G::Rect m_viewport{};
        std::unique_ptr<R::Pipeline> m_lit, m_normals, m_sprites;
        std::vector<std::unique_ptr<R::MeshletPipeline>> m_detail;
        std::vector<std::shared_ptr<R::MeshletReadback>> m_checks;
        void Fullscreen(RG::Graph&, std::string name, G::Pipeline, G::Texture target,
                        std::vector<G::Texture> inputs = {}, bool composite = false) const;
        void Meshlets(RG::Graph&, G::Texture, const Scene&, const View&, const Settings&);
        auto Build(RG::Graph&, G::Texture final, const Settings&, const Scene&, G::Rect = {}) -> R::Workload;
        void Execute(const RG::Graph&, R::Workload, bool inspect);
    };
}
