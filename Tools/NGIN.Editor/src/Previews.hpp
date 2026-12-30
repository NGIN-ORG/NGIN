#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/UI/Rendering.hpp>
#include <memory>

namespace NGIN::Editor
{
    class Controller;
    // One small cache per UI backend. Pack views are only borrowed during Get.
    class Previews
    {
    public:
        explicit Previews(UI::IRenderBackend& backend);
        ~Previews();
        Previews(const Previews&) = delete;
        auto operator=(const Previews&) -> Previews& = delete;
        void Begin() { ++m_frame; }
        void End();
        auto Get(const Assets::PackView&, UInt64 id, bool flat, bool sphere = false,
                 std::array<F32,2> uv = {1,1}) -> UI::TextureHandle;
#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
        auto Relief(const Controller& app) -> UI::TextureHandle;
#endif
        auto Upload(UInt32 width, UInt32 height, std::span<const unsigned char> rgba) -> UI::TextureHandle;

    private:
        struct Entry
        {
            UInt64 id, mesh, texture, seen;
            bool flat, sphere;
            UI::TextureHandle image;
        };

        UI::IRenderBackend& m_backend;
#if !defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
        struct Map;
        std::unique_ptr<Map> m_map;
#endif
        Containers::Vector<Entry> m_items;
        struct Target
        {
            UInt32 width, height;
            UInt64 seen;
            UI::TextureHandle image;
        };
        Containers::Vector<Target> m_targets;
        UInt64 m_frame{};
    };
}
