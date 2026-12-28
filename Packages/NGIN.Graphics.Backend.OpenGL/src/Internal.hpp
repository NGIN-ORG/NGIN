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
        bool depthReadOnly{};
        std::array<bool, MaxColorAttachments> blend{};
        GLuint colorCount{};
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
        case Format::RGBA8Srgb: return {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, 4};
        case Format::BC1: return {GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 0, 8};
        case Format::BC1Srgb: return {GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT, 0, 0, 8};
        case Format::BC3: return {GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 0, 16};
        case Format::BC3Srgb: return {GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT, 0, 0, 16};
        case Format::BC5: return {GL_COMPRESSED_RG_RGTC2, 0, 0, 16};
        case Format::BC7: return {GL_COMPRESSED_RGBA_BPTC_UNORM, 0, 0, 16};
        case Format::BC7Srgb: return {GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, 0, 0, 16};
        case Format::R32Float: return {GL_R32F, GL_RED, GL_FLOAT, 4};
        case Format::RGBA32Float: return {GL_RGBA32F, GL_RGBA, GL_FLOAT, 16};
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
        mutable GLuint activeColors{};
        mutable std::array<Sampling, 2> sampling{};
    };

    auto ResolveDrawCount() -> PFNGLMULTIDRAWELEMENTSINDIRECTCOUNTPROC;
    auto Check(const char* operation) -> Result<void>;
    auto RecordCommands() -> std::unique_ptr<Encoder>;
    auto Execute(Encoder&, State&) -> Result<void>;
}
