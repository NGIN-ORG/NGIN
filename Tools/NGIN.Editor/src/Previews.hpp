#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/UI/Rendering.hpp>

namespace NGIN::Editor
{
    // One small cache per UI backend. Pack views are only borrowed during Get.
    class Previews
    {
    public:
        explicit Previews(UI::IRenderBackend& backend) : m_backend(backend) {}
        ~Previews();
        Previews(const Previews&) = delete;
        auto operator=(const Previews&) -> Previews& = delete;
        void Begin() { ++m_frame; }
        void End();
        auto Get(const Assets::PackView&, UInt64 id, bool flat) -> UI::TextureHandle;

    private:
        struct Entry
        {
            UInt64 id, mesh, texture, seen;
            bool flat;
            UI::TextureHandle image;
        };

        UI::IRenderBackend& m_backend;
        Containers::Vector<Entry> m_items;
        UInt64 m_frame{};
    };
}
