#pragma once

#include "Texture.hpp"

namespace NGIN::Graphics::OpenGL
{
    struct BufferResource final : NativeResource
    {
        GLuint id{};
        std::uint64_t size{};
        ~BufferResource() override { glDeleteBuffers(1, &id); }
    };

    struct Program final : NativeResource
    {
        GLuint id = glCreateProgram();
        DepthMode depth{};
        bool blend{};
        std::array<GLint, 2> ordinalSlots{-1, -1}; // vertex, instance
        bool indirect = true;
        ~Program() override { glDeleteProgram(id); }
    };

    struct PixelFormat
    {
        GLenum storage, channels, type;
        unsigned bytes;
    };

    constexpr auto Pixels(Format format) -> PixelFormat
    {
        switch (format)
        {
        case Format::R8: return {GL_R8, GL_RED, GL_UNSIGNED_BYTE, 1};
        case Format::BGRA8: return {GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE, 4};
        case Format::RGBA16Float: return {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, 8};
        case Format::D32Float: return {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, 4};
        default: return {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 4};
        }
    }

    struct State
    {
        PFNGLMULTIDRAWELEMENTSINDIRECTCOUNTPROC drawCount{};
        GLuint framebuffer{}, vao{}, nearest{}, linear{}, ordinals{};
        GLuint capacity{};
    };

    auto ResolveDrawCount() -> PFNGLMULTIDRAWELEMENTSINDIRECTCOUNTPROC;
    auto Check(const char* operation) -> Result<void>;
    auto RecordCommands() -> std::unique_ptr<Encoder>;
    auto Execute(Encoder&, State&) -> Result<void>;
}
