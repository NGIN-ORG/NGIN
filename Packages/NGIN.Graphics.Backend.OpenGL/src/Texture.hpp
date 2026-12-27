#pragma once

#include <NGIN/Graphics/Backend.hpp>
#include <GL/gl.h>

namespace NGIN::Graphics::OpenGL
{
    struct TextureResource final : NativeResource
    {
        GLuint id{}, mipChain{};
        TextureDesc desc;
        bool owned = true;
        ~TextureResource() override;
    };
}
