#pragma once

#include "Island.hpp"
#include <vector>

namespace Island
{
    using Image = std::vector<UInt32>;

    struct Settings
    {
        bool normals{true}, outline{true}, sprites{true}, inspect{};
        float time{};
    };

    // Host-owned composition. Both shaders and both post-process states are
    // created once, even when a switch currently bypasses one of them.
    class Frame
    {
    public:
        Frame(G::Device& device, G::Format format, const Assets::PackView& pack);
        Frame(const Frame&) = delete;
        auto operator=(const Frame&) -> Frame& = delete;
        auto Capture(const Settings&) -> Image;
        void Present(const G::AcquiredImage&, const Settings&);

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
        Resources m_resources;
        G::Buffer m_corners;
        G::Pipeline m_sky, m_outline, m_split;
        std::unique_ptr<R::Pipeline> m_lit, m_normals, m_sprites;
        void Fullscreen(RG::Graph&, std::string name, G::Pipeline, G::Texture target,
                        std::vector<G::Texture> inputs = {}) const;
        auto Build(RG::Graph&, G::Texture final, const Settings&) const -> R::Workload;
        void Execute(const RG::Graph&, R::Workload, bool inspect);
    };
}
