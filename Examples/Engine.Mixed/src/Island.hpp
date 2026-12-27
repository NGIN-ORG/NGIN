#pragma once

#include <NGIN/Renderer/Pipeline.hpp>
#include <NGIN/Containers/Vector.hpp>
#include <stdexcept>

namespace Island
{
    using namespace NGIN;
    namespace G = Graphics;
    namespace R = Renderer;
    namespace RG = RenderGraph;
    constexpr UInt32 Width = 512, Height = 576;
    using Items = Containers::Vector<R::Instance>;

    template<class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    struct Scene
    {
        Items terrain;
        explicit Scene(float time);
    };

    struct View
    {
        Math::Matrix4F camera;
        Math::Matrix4F pixels;
        Items sprites;
        View(float angle, float time);
    };
}
