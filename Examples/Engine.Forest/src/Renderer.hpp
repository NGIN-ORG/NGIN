#pragma once

#include "Frame.hpp"
#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Memory/SmartPointers.hpp>
#include <stdexcept>

namespace Forest
{
    namespace G = NGIN::Graphics;

    template <class T> auto Require(G::Result<T> result) -> T
    {
        if (!result)
            throw std::runtime_error(result.error().message + " (" + std::to_string(result.error().nativeCode) + ")");
        return std::move(result).value();
    }

    struct Mesh;

    struct Image
    {
        unsigned width, height, visibleGroups;
        NGIN::Containers::Vector<unsigned char> rgba;
    };

    class Renderer
    {
      public:
        Renderer(G::Device &, unsigned shadowSize, bool requestMesh = false);
        ~Renderer();
        void Load(const Mesh &);
        void Present(const Frame &, const G::AcquiredImage &);
        auto Capture(const Frame &, unsigned width, unsigned height) -> Image;
        auto Resident() const -> Residency;
        auto MeshPath() const -> bool;
        void Drain();

      private:
        struct Impl;
        NGIN::Memory::Scoped<Impl> m_impl;
    };
}
