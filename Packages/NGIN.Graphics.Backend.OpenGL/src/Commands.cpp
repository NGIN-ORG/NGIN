#include "Internal.hpp"

#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Utilities/Callable.hpp>
#include <algorithm>
#include <climits>

namespace NGIN::Graphics::OpenGL
{
    namespace
    {
        auto BufferId(NativeResource& object) -> GLuint
        {
            return static_cast<BufferResource&>(object).id;
        }

        // All roles use the same GL stream. Ordinary copies and framebuffer writes
        // are coherent. Publish shader stores to the subsequent consumer explicitly.
        auto Visibility(Access after) -> GLbitfield
        {
            switch (after)
            {
            case Access::IndirectRead: return GL_COMMAND_BARRIER_BIT;
            case Access::IndexRead: return GL_ELEMENT_ARRAY_BARRIER_BIT;
            case Access::CopySource:
            case Access::CopyDest: return GL_BUFFER_UPDATE_BARRIER_BIT | GL_PIXEL_BUFFER_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT;
            case Access::ComputeWrite: return GL_SHADER_STORAGE_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT;
            case Access::ColorAttachment: return GL_FRAMEBUFFER_BARRIER_BIT;
            case Access::ComputeRead:
            case Access::FragmentRead: return GL_SHADER_STORAGE_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT;
            default: return GL_SHADER_STORAGE_BARRIER_BIT;
            }
        }

        // The portable recording pins native objects until completion. Capture
        // values here since the binding and argument spans belong to the caller.
        class Commands final : public Encoder
        {
            bool m_indirect{};
        public:
            GLuint ordinals{};
            Containers::Vector<Utilities::Callable<void(const State&)>> ops;

            auto Barrier(NativeResource&, Access before, Access after) -> Result<void> override
            {
                if (before == Access::ComputeWrite || after == Access::ComputeWrite)
                    ops.EmplaceBack([bits = Visibility(after)](const State&) { glMemoryBarrier(bits); });
                return {};
            }

            auto CopyBuffer(NativeResource& src, std::uint64_t from, NativeResource& dst,
                            std::uint64_t to, std::uint64_t bytes) -> Result<void> override
            {
                ops.EmplaceBack([a = BufferId(src), b = BufferId(dst), from, to, bytes](const State&) {
                    glCopyNamedBufferSubData(a, b, GLintptr(from), GLintptr(to), GLsizeiptr(bytes));
                });
                return {};
            }

            auto CopyTexture(NativeResource& texture, NativeResource& buffer, std::uint32_t pitch,
                             bool upload, Rect area, std::uint64_t offset) -> Result<void> override
            {
                auto& image = static_cast<TextureResource&>(texture);
                const auto block = BlockExtent(image.desc.format);
                const auto bytes = std::uint64_t(pitch) * ((area.height + block - 1) / block);
                if (bytes > INT_MAX)
                    return std::unexpected(Error{ErrorCode::Unsupported, "GL pixel transfer exceeds 2 GiB"});
                ops.EmplaceBack([&image, id = BufferId(buffer), pitch, upload, area, offset](const State&) {
                    const auto& desc = image.desc;
                    const auto pixel = Pixels(desc.format);
                    const auto target = upload ? GL_PIXEL_UNPACK_BUFFER : GL_PIXEL_PACK_BUFFER;
                    const auto length = upload ? GL_UNPACK_ROW_LENGTH : GL_PACK_ROW_LENGTH;
                    glBindBuffer(target, id);
                    if (IsCompressed(desc.format))
                    {
                        // Transfer one complete block row at a time, keeping PBO padding untouched.
                        const auto row = GLsizei(((area.width + 3) / 4) * pixel.bytes);
                        for (unsigned y = 0; y < area.height; y += 4)
                        {
                            const auto h = GLsizei(std::min(4u, area.height - y));
                            auto* ptr = reinterpret_cast<void*>(std::uintptr_t(offset + (y / 4) * pitch));
                            if (upload)
                                glCompressedTextureSubImage2D(image.id, 0, GLint(area.x), GLint(area.y + y),
                                    GLsizei(area.width), h, pixel.storage, row, ptr);
                            else
                                glGetCompressedTextureSubImage(image.id, 0, GLint(area.x), GLint(area.y + y), 0,
                                    GLsizei(area.width), h, 1, row, ptr);
                        }
                        glBindBuffer(target, 0);
                        return;
                    }
                    glPixelStorei(length, GLint(pitch / pixel.bytes));
                    auto* address = reinterpret_cast<void*>(std::uintptr_t(offset));
                    if (upload)
                        glTextureSubImage2D(image.id, 0, GLint(area.x), GLint(area.y), GLsizei(area.width), GLsizei(area.height),
                                            pixel.channels, pixel.type, address);
                    else
                        glGetTextureSubImage(image.id, 0, GLint(area.x), GLint(area.y), 0, GLsizei(area.width),
                                             GLsizei(area.height), 1, pixel.channels, pixel.type,
                                             GLsizei(pitch * area.height), address);
                    glPixelStorei(length, 0);
                    glBindBuffer(target, 0);
                });
                return {};
            }

            auto Bind(NativeResource& pipeline, std::span<const NativeBinding> bindings) -> Result<void> override
            {
                auto& program = static_cast<Program&>(pipeline);
                m_indirect = program.indirect;
                ops.EmplaceBack([&program](const State& state) {
                    glUseProgram(program.id);
                    for (GLuint rate = 0; rate < program.ordinalSlots.size(); ++rate)
                    {
                        if (program.ordinalSlots[rate] < 0) continue;
                        const auto slot = GLuint(program.ordinalSlots[rate]);
                        glVertexArrayAttribIFormat(state.vao, slot, 1, GL_UNSIGNED_INT, 0);
                        glVertexArrayAttribBinding(state.vao, slot, rate);
                        glEnableVertexArrayAttrib(state.vao, slot);
                    }
                    if (program.blend) glEnable(GL_BLEND);
                    else glDisable(GL_BLEND);
                    if (program.depth == DepthMode::Disabled) glDisable(GL_DEPTH_TEST);
                    else
                    {
                        glEnable(GL_DEPTH_TEST);
                        glDepthFunc(program.depth == DepthMode::GreaterEqual ? GL_GEQUAL : GL_LEQUAL);
                    }
                });

                bool linear = false;
                Sampling sampling;
                for (const auto& b : bindings)
                    if (b.layout.type == BindingType::Sampler)
                    {
                        linear = b.filter == Filter::Linear;
                        sampling = b.sampling;
                    }
                // This provider supports one sampler per program. Configure the shared object
                // on the GL thread in recorded order, before any of the corresponding draws.
                ops.EmplaceBack([linear, sampling](const State& state) {
                    const auto id = linear ? state.linear : state.nearest;
                    glSamplerParameteri(id, GL_TEXTURE_WRAP_S, sampling.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                    glSamplerParameteri(id, GL_TEXTURE_WRAP_T, sampling.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
                    glSamplerParameterf(id, GL_TEXTURE_MAX_ANISOTROPY, GLfloat(sampling.maxAnisotropy));
                    glSamplerParameterf(id, GL_TEXTURE_MIN_LOD, sampling.minLod);
                    glSamplerParameterf(id, GL_TEXTURE_MAX_LOD, sampling.maxLod);
                });
                for (const auto& b : bindings)
                {
                    if (b.layout.type == BindingType::Sampler) continue;
                    if (b.layout.type == BindingType::StorageTexture)
                    {
                        const auto& image = *static_cast<TextureResource*>(b.resource);
                        ops.EmplaceBack([slot = b.layout.slot, id = image.id, format = Pixels(image.desc.format).storage](const State&) {
                            glBindImageTexture(slot, id, 0, GL_FALSE, 0, GL_READ_WRITE, format);
                        });
                        continue;
                    }
                    if (b.layout.type != BindingType::SampledTexture)
                    {
                        if (GLint(b.layout.slot) == program.ordinalSlots[0] || GLint(b.layout.slot) == program.ordinalSlots[1])
                        {
                            const auto count = static_cast<BufferResource*>(b.resource)->size / b.layout.stride;
                            if (count > UINT_MAX)
                                return std::unexpected(Error{ErrorCode::Unsupported, "Vertex ordinal exceeds 32 bits"});
                            if (count > ordinals) ordinals = GLuint(count);
                        }
                        ops.EmplaceBack([slot = b.layout.slot, id = BufferId(*b.resource)](const State&) {
                            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, slot, id);
                        });
                        continue;
                    }
                    for (unsigned i = 0; i < b.layout.count; ++i)
                    {
                        auto* object = b.textures.empty() ? b.resource : b.textures[i];
                        const auto* texture = static_cast<TextureResource*>(object);
                        const auto id = b.mips > 1 ? texture->mipChain : texture->id;
                        ops.EmplaceBack([slot = b.layout.slot + i, id, linear](const State& state) {
                            glBindTextureUnit(slot, id);
                            glBindSampler(slot, linear ? state.linear : state.nearest);
                        });
                    }
                }
                return {};
            }

            auto Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void> override
            {
                ops.EmplaceBack([=](const State&) { glDispatchCompute(x, y, z); });
                return {};
            }

            auto BeginRendering(NativeResource* target, const Rendering& pass, NativeResource* depth) -> Result<void> override
            {
                auto* color = static_cast<TextureResource*>(target);
                auto* z = static_cast<TextureResource*>(depth);
                ops.EmplaceBack([color, z](const State& state) {
                    const auto& desc = (color ? color : z)->desc;
                    const auto fbo = state.framebuffer;
                    glNamedFramebufferTexture(fbo, GL_COLOR_ATTACHMENT0, color ? color->id : 0, 0);
                    glNamedFramebufferTexture(fbo, GL_DEPTH_ATTACHMENT, z ? z->id : 0, 0);
                    glNamedFramebufferDrawBuffer(fbo, color ? GL_COLOR_ATTACHMENT0 : GL_NONE);
                    glNamedFramebufferReadBuffer(fbo, color ? GL_COLOR_ATTACHMENT0 : GL_NONE);
                    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                    if (color && color->desc.format == Format::RGBA8Srgb) glEnable(GL_FRAMEBUFFER_SRGB);
                    else glDisable(GL_FRAMEBUFFER_SRGB);
                    glViewport(0, 0, GLsizei(desc.width), GLsizei(desc.height));
                    glDisable(GL_SCISSOR_TEST);
                });
                if (!pass.preserve && color)
                    ops.EmplaceBack([value = pass.clearColor](const State&) { glClearBufferfv(GL_COLOR, 0, value.data()); });
                if (!pass.preserve && depth)
                    ops.EmplaceBack([value = pass.clearDepth](const State&) { glClearBufferfv(GL_DEPTH, 0, &value); });
                return {};
            }

            auto Scissor(Rect r) -> Result<void> override
            {
                ops.EmplaceBack([r](const State&) {
                    glEnable(GL_SCISSOR_TEST);
                    glScissor(GLint(r.x), GLint(r.y), GLsizei(r.width), GLsizei(r.height));
                });
                return {};
            }

            auto SetIndexBuffer(NativeResource& buffer) -> Result<void> override
            {
                ops.EmplaceBack([id = BufferId(buffer)](const State&) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, id); });
                return {};
            }

            auto DrawIndexed(const DrawIndexedArguments& a) -> Result<void> override
            {
                if (a.indexCount > INT_MAX || a.instanceCount > INT_MAX)
                    return std::unexpected(Error{ErrorCode::Unsupported, "GL draw size exceeds signed 32-bit limit"});
                ops.EmplaceBack([a](const State&) {
                    const auto offset = std::uintptr_t(a.firstIndex) * sizeof(std::uint32_t);
                    glDrawElementsInstancedBaseVertexBaseInstance(GL_TRIANGLES, GLsizei(a.indexCount), GL_UNSIGNED_INT,
                        reinterpret_cast<const void*>(offset), GLsizei(a.instanceCount), a.vertexOffset, a.firstInstance);
                });
                return {};
            }

            auto DrawIndexedIndirectCount(NativeResource& args, NativeResource& count,
                                          std::uint32_t maxDraws) -> Result<void> override
            {
                if (!m_indirect)
                    return std::unexpected(Error{ErrorCode::Unsupported,
                        "Mesa D3D12 indirect draws require attribute-based vertex and instance IDs"});
                ops.EmplaceBack([a = BufferId(args), c = BufferId(count), maxDraws](const State& state) {
                    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, a);
                    glBindBuffer(GL_PARAMETER_BUFFER, c);
                    state.drawCount(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr, 0, GLsizei(maxDraws),
                                    sizeof(DrawIndexedArguments));
                });
                return {};
            }

            auto EndRendering() -> Result<void> override
            {
                ops.EmplaceBack([](const State&) {
                    glDisable(GL_SCISSOR_TEST);
                    glDisable(GL_FRAMEBUFFER_SRGB);
                    glBindFramebuffer(GL_FRAMEBUFFER, 0);
                });
                return {};
            }
            auto Close() -> Result<void> override { return {}; }
        };
    }

    auto RecordCommands() -> std::unique_ptr<Encoder>
    {
        return std::make_unique<Commands>();
    }

    auto Execute(Encoder& encoder, State& state) -> Result<void>
    {
        const auto& commands = static_cast<Commands&>(encoder);
        // Share one immutable sequence across meshes. Grow only when a larger
        // vertex buffer arrives. Visibility and draw arguments remain on the GPU.
        if (commands.ordinals > state.capacity)
        {
            const auto bytes = GLsizeiptr(commands.ordinals) * sizeof(GLuint);
            glNamedBufferData(state.ordinals, GLsizeiptr(bytes), nullptr, GL_STATIC_DRAW);
            if (auto ok = Check("vertex ordinal allocation"); !ok) return ok;
            auto* values = static_cast<GLuint*>(glMapNamedBuffer(state.ordinals, GL_WRITE_ONLY));
            if (!values) return std::unexpected(Error{ErrorCode::OutOfMemory, "Cannot map vertex ordinals"});
            for (GLuint i = 0; i < commands.ordinals; ++i) values[i] = i;
            if (!glUnmapNamedBuffer(state.ordinals))
                return std::unexpected(Error{ErrorCode::DeviceLost, "Vertex ordinal upload failed"});
            glVertexArrayVertexBuffer(state.vao, 0, state.ordinals, 0, sizeof(GLuint));
            glVertexArrayVertexBuffer(state.vao, 1, state.ordinals, 0, sizeof(GLuint));
            state.capacity = commands.ordinals;
        }
        for (const auto& op : commands.ops) op(state);
        return Check("command execution");
    }
}
