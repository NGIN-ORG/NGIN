#include <NGIN/Graphics/Backend/OpenGL.hpp>
#include <NGIN/Containers/Vector.hpp>
#include "Context.hpp"
#include "Internal.hpp"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <thread>

namespace NGIN::Graphics::OpenGL
{
    TextureResource::~TextureResource()
    {
        if (owned) glDeleteTextures(1, &id);
        if (mipChain) glDeleteTextures(1, &mipChain);
    }

    auto Check(const char* operation) -> Result<void>
    {
        const auto error = glGetError();
        if (!error) return {};
        if (error != GL_CONTEXT_LOST)
            while (glGetError() != GL_NO_ERROR) {}
        const auto code = error == GL_CONTEXT_LOST ? ErrorCode::DeviceLost :
                          error == GL_OUT_OF_MEMORY ? ErrorCode::OutOfMemory : ErrorCode::BackendFailure;
        return std::unexpected(Error{code, std::string("OpenGL ") + operation + " failed (" +
                                          std::to_string(error) + ")", error});
    }

    namespace
    {
        thread_local bool s_active{};

        void APIENTRY Debug(GLenum, GLenum type, GLuint, GLenum severity, GLsizei, const GLchar* message, const void*)
        {
            if (type == GL_DEBUG_TYPE_ERROR || severity == GL_DEBUG_SEVERITY_HIGH)
                std::fprintf(stderr, "OpenGL validation error: %s\n", message);
        }

        auto Software(std::string_view name) -> bool
        {
            for (auto marker : {"llvmpipe", "softpipe", "Software Rasterizer", "SwiftShader",
                                "Microsoft Basic Render Driver", "WARP", "SWR "})
                if (name.contains(marker)) return true;
            return false;
        }

        auto Compile(GLuint program, GLenum stage, std::span<const std::byte> source,
                     const std::string& label) -> Result<void>
        {
            if (source.size() > INT_MAX)
                return std::unexpected(Error{ErrorCode::InvalidArgument, "GLSL source too large"});
            const auto shader = glCreateShader(stage);
            if (!shader)
            {
                if (auto ok = Check("shader allocation"); !ok) return ok;
                return std::unexpected(Error{ErrorCode::OutOfMemory, "OpenGL could not allocate a shader"});
            }
            const auto* text = reinterpret_cast<const GLchar*>(source.data());
            const auto length = GLint(source.size());
            glShaderSource(shader, 1, &text, &length);
            glCompileShader(shader);
            GLint compiled{};
            glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
            if (!compiled)
            {
                char log[4096]{};
                glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
                glDeleteShader(shader);
                return std::unexpected(Error{ErrorCode::InvalidArgument, label + " GLSL compilation: " + log});
            }
            glAttachShader(program, shader);
            glDeleteShader(shader);
            return {};
        }

        class Provider final : public Backend
        {
            struct Fence
            {
                std::uint64_t value;
                GLsync sync;
            };
            std::unique_ptr<Context> m_context;
            std::thread::id m_thread = std::this_thread::get_id();
            DeviceInfo m_info;
            State m_state;
            GLint m_maxUnits{}, m_maxComputeUnits{}, m_maxBuffers{};
            bool m_presentation{};
            Containers::Vector<Fence> m_fences;
            std::uint64_t m_completed{};

            auto Current() const -> Result<void>
            {
                if (std::this_thread::get_id() != m_thread)
                    return std::unexpected(Error{ErrorCode::InvalidState, "OpenGL requires the creating thread"});
                return m_context->MakeCurrent();
            }

            // Consume only the ordered prefix. Waiting for one fence covers all
            // earlier submissions on the same physical queue.
            void Retire(std::uint64_t value)
            {
                std::size_t retired = 0;
                for (auto fence : m_fences)
                {
                    if (fence.value > value) break;
                    m_completed = fence.value;
                    glDeleteSync(fence.sync);
                    ++retired;
                }
                if (!retired) return;
                for (auto i = retired; i < m_fences.Size(); ++i) m_fences[i - retired] = m_fences[i];
                for (std::size_t i = 0; i < retired; ++i) m_fences.PopBack();
            }

        public:
            explicit Provider(std::unique_ptr<Context> context) : m_context(std::move(context)) { s_active = true; }

            ~Provider() override
            {
                Retire(UINT64_MAX);
                glDeleteSamplers(1, &m_state.nearest);
                glDeleteSamplers(1, &m_state.linear);
                glDeleteFramebuffers(1, &m_state.framebuffer);
                glDeleteBuffers(1, &m_state.ordinals);
                glDeleteVertexArrays(1, &m_state.vao);
                s_active = false;
            }

            auto Initialize(const DeviceDesc& desc) -> Result<void>
            {
                m_presentation = desc.presentation;
                m_info.api = Api::OpenGL;
                m_info.adapter = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
                m_info.driver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
                m_info.software = Software(m_info.adapter);
                if (m_info.software && !desc.allowSoftware)
                    return std::unexpected(Error{ErrorCode::Unavailable, "OpenGL selected " + m_info.adapter +
                                                 " (software devices disabled)"});
                if (desc.validation)
                {
                    glEnable(GL_DEBUG_OUTPUT);
                    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
                    glDebugMessageCallback(Debug, nullptr);
                }
                glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &m_maxUnits);
                glGetIntegerv(GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS, &m_maxComputeUnits);
                glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS, &m_maxBuffers);
                GLint maxSize{};
                glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
                m_info.maxTextureWidth = m_info.maxTextureHeight = unsigned(maxSize);
                GLint maxLayers{};
                glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
                m_info.maxTextureLayers = unsigned(maxLayers);
                GLint maxDrawBuffers{}, maxAttachments{};
                glGetIntegerv(GL_MAX_DRAW_BUFFERS, &maxDrawBuffers);
                glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxAttachments);
                m_info.maxColorAttachments = std::min({MaxColorAttachments, unsigned(maxDrawBuffers), unsigned(maxAttachments)});
                m_info.independentBlend = true;
                GLint images{}, imageUnits{};
                glGetIntegerv(GL_MAX_COMPUTE_IMAGE_UNIFORMS, &images);
                glGetIntegerv(GL_MAX_IMAGE_UNITS, &imageUnits);
                m_info.maxStorageTextures = unsigned(std::min(images, imageUnits));
                GLfloat maxAnisotropy{};
                glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &maxAnisotropy);
                m_info.maxAnisotropy = std::min(16u, unsigned(maxAnisotropy));
                GLint extensionCount{};
                glGetIntegerv(GL_NUM_EXTENSIONS, &extensionCount);
                for (GLint i = 0; i < extensionCount; ++i)
                {
                    auto name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i)));
                    if (std::string_view(name) == "GL_EXT_texture_compression_s3tc") m_info.bcTextures = true;
                }
                m_info.maxSampledTextures = unsigned(m_maxUnits);
                m_state.drawCount = ResolveDrawCount();
                if (!m_state.drawCount)
                    return std::unexpected(Error{ErrorCode::Unsupported, "OpenGL counted indirect draws unavailable"});
                m_info.maxDrawCount = INT_MAX;
                // Top-left row zero in textures, zero-to-one depth and flat
                // interpolation from the first vertex, as in the other providers.
                glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
                glProvokingVertex(GL_FIRST_VERTEX_CONVENTION);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glDisable(GL_DITHER);
                glCreateBuffers(1, &m_state.ordinals);
                glCreateVertexArrays(1, &m_state.vao);
                glBindVertexArray(m_state.vao);
                glVertexArrayBindingDivisor(m_state.vao, 1, 1);
                glCreateFramebuffers(1, &m_state.framebuffer);
                const auto sampler = [](GLuint& id, GLint filter) {
                    glCreateSamplers(1, &id);
                    glSamplerParameteri(id, GL_TEXTURE_MIN_FILTER,
                                        filter == GL_LINEAR ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST);
                    glSamplerParameteri(id, GL_TEXTURE_MAG_FILTER, filter);
                    glSamplerParameteri(id, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glSamplerParameteri(id, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                    glSamplerParameterf(id, GL_TEXTURE_MIN_LOD, Sampling{}.minLod);
                    glSamplerParameterf(id, GL_TEXTURE_MAX_LOD, Sampling{}.maxLod);
                };
                sampler(m_state.linear, GL_LINEAR);
                sampler(m_state.nearest, GL_NEAREST);
                return Check("initialization");
            }

            auto Info() const -> const DeviceInfo& override { return m_info; }

            auto CreateSwapchain(const SwapchainDesc& desc) -> Result<std::unique_ptr<NativeSwapchain>> override
            {
                if (desc.scRgb) return std::unexpected(Error{ErrorCode::Unsupported, "OpenGL output is SDR only"});
                if (!m_presentation)
                    return std::unexpected(Error{ErrorCode::Unsupported, "OpenGL presentation was not enabled"});
                if (auto ready = Current(); !ready) return std::unexpected(ready.error());
                return m_context->CreateSwapchain(desc);
            }

            auto CreateBuffer(const BufferDesc& desc) -> Result<NativePtr> override
            {
                if (desc.size > INTPTR_MAX)
                    return std::unexpected(Error{ErrorCode::Unsupported, "Buffer exceeds GLsizeiptr capacity"});
                if (auto ready = Current(); !ready) return std::unexpected(ready.error());
                auto buffer = std::make_unique<BufferResource>();
                buffer->size = desc.size;
                glCreateBuffers(1, &buffer->id);
                glNamedBufferStorage(buffer->id, GLsizeiptr(desc.size), nullptr,
                                     desc.memory == Memory::Upload ? GL_DYNAMIC_STORAGE_BIT : 0);
                if (auto ok = Check("buffer creation"); !ok) return std::unexpected(ok.error());
                return buffer;
            }

            auto CreateTexture(const TextureDesc& desc) -> Result<NativePtr> override
            {
                if (auto ready = Current(); !ready) return std::unexpected(ready.error());
                auto image = std::make_unique<TextureResource>();
                image->desc = desc;
                glCreateTextures(GL_TEXTURE_2D, 1, &image->id);
                glTextureStorage2D(image->id, 1, Pixels(desc.format).storage, GLsizei(desc.width), GLsizei(desc.height));
                if (auto ok = Check("texture creation"); !ok) return std::unexpected(ok.error());
                return image;
            }

            auto CreateTextureSet(const TextureDesc& desc, std::uint32_t mips, std::uint32_t layers)
                -> Result<std::vector<NativePtr>> override
            {
                if (auto ready = Current(); !ready) return std::unexpected(ready.error());
                TextureResource storage;
                const auto format = Pixels(desc.format).storage;
                glCreateTextures(GL_TEXTURE_2D_ARRAY, 1, &storage.id);
                glTextureStorage3D(storage.id, GLsizei(mips), format, GLsizei(desc.width), GLsizei(desc.height), GLsizei(layers));
                if (auto ok = Check("texture set storage"); !ok) return std::unexpected(ok.error());
                std::vector<NativePtr> views;
                views.reserve(std::size_t(mips) * layers);
                for (GLuint layer = 0; layer < layers; ++layer)
                    for (GLuint mip = 0; mip < mips; ++mip)
                    {
                        auto view = std::make_unique<TextureResource>();
                        view->desc = {std::max(1u, desc.width >> mip), std::max(1u, desc.height >> mip), desc.format, desc.label};
                        glGenTextures(1, &view->id);
                        glTextureView(view->id, GL_TEXTURE_2D, storage.id, format, mip, 1, layer, 1);
                        if (mips - mip > 1)
                        {
                            glGenTextures(1, &view->mipChain);
                            glTextureView(view->mipChain, GL_TEXTURE_2D, storage.id, format, mip, mips - mip, layer, 1);
                        }
                        if (auto ok = Check("texture set view"); !ok) return std::unexpected(ok.error());
                        views.push_back(std::move(view));
                    }
                // OpenGL keeps immutable storage alive until its last view is deleted.
                return views;
            }

            auto CreatePipeline(const PipelineDesc& desc) -> Result<NativePtr> override
            {
                unsigned samplers{};
                const auto units = unsigned(desc.compute.empty() ? m_maxUnits : m_maxComputeUnits);
                for (const auto& b : desc.bindings)
                {
                    if (b.type == BindingType::Sampler)
                    {
                        if (++samplers > 1)
                            return std::unexpected(Error{ErrorCode::Unsupported, "GLSL supports one shared sampler"});
                    }
                    else if (b.type == BindingType::StorageTexture)
                    {
                        if (b.slot >= m_info.maxStorageTextures)
                            return std::unexpected(Error{ErrorCode::Unsupported, "OpenGL storage image slot exceeds device limit"});
                    }
                    else if (b.type == BindingType::SampledTexture ?
                             std::uint64_t(b.slot) + b.count > units : b.slot >= unsigned(m_maxBuffers))
                        return std::unexpected(Error{ErrorCode::Unsupported, "OpenGL binding slot exceeds device limit"});
                }
                if (auto ready = Current(); !ready) return std::unexpected(ready.error());
                auto program = std::make_unique<Program>();
                program->depth = desc.depth;
                program->depthReadOnly = desc.depthReadOnly;
                if (!desc.fragment.empty() && desc.colorFormat != Format::NoColor)
                {
                    program->blend[program->colorCount++] = desc.premultipliedAlpha;
                    for (const auto& target : desc.additionalColors)
                        program->blend[program->colorCount++] = target.premultipliedAlpha;
                }
                const auto id = program->id;
                if (!desc.compute.empty())
                {
                    if (auto ok = Compile(id, GL_COMPUTE_SHADER, desc.compute, desc.label); !ok)
                        return std::unexpected(ok.error());
                }
                else
                {
                    if (auto ok = Compile(id, GL_VERTEX_SHADER, desc.vertex, desc.label); !ok)
                        return std::unexpected(ok.error());
                    if (!desc.fragment.empty())
                        if (auto ok = Compile(id, GL_FRAGMENT_SHADER, desc.fragment, desc.label); !ok)
                            return std::unexpected(ok.error());
                }
                glLinkProgram(id);
                GLint linked{};
                glGetProgramiv(id, GL_LINK_STATUS, &linked);
                if (auto ok = Check("program link"); !ok) return std::unexpected(ok.error());
                if (!linked)
                {
                    char log[4096]{};
                    glGetProgramInfoLog(id, sizeof(log), nullptr, log);
                    return std::unexpected(Error{ErrorCode::InvalidArgument, desc.label + " GLSL link: " + log});
                }
                if (!desc.vertex.empty())
                {
                    program->ordinalSlots = {glGetAttribLocation(id, "in_var_NGIN_VERTEX_ID"),
                                             glGetAttribLocation(id, "in_var_NGIN_INSTANCE_ID")};
                    for (auto slot : program->ordinalSlots)
                    {
                        if (slot < 0) continue;
                        bool found = false;
                        for (const auto& layout : desc.bindings)
                            if (layout.type == BindingType::ReadBuffer && layout.slot == unsigned(slot))
                                found = true;
                        if (!found)
                            return std::unexpected(Error{ErrorCode::InvalidArgument,
                                "Vertex or instance ID location must match a structured buffer slot"});
                    }
                    // Mesa's D3D12 system-value emulation can corrupt counted
                    // draws. Reject those pipelines before submitting any work.
                    if (m_info.adapter.starts_with("D3D12 ("))
                    {
                        const std::string_view code(reinterpret_cast<const char*>(desc.vertex.data()), desc.vertex.size());
                        for (auto value : {"gl_VertexID", "gl_BaseVertex", "gl_BaseInstance", "gl_DrawID"})
                            if (code.contains(value)) program->indirect = false;
                    }
                }
                return program;
            }

            auto Write(NativeResource& object, std::uint64_t offset, std::span<const std::byte> data) -> Result<void> override
            {
                if (auto ready = Current(); !ready) return ready;
                glNamedBufferSubData(static_cast<BufferResource&>(object).id, GLintptr(offset),
                                     GLsizeiptr(data.size()), data.data());
                return Check("buffer write");
            }

            auto Read(NativeResource& object, std::uint64_t offset, std::span<std::byte> data) -> Result<void> override
            {
                if (auto ready = Current(); !ready) return ready;
                glGetNamedBufferSubData(static_cast<BufferResource&>(object).id, GLintptr(offset),
                                        GLsizeiptr(data.size()), data.data());
                return Check("buffer read");
            }

            auto Record(std::uint32_t) -> Result<std::unique_ptr<Encoder>> override { return RecordCommands(); }

            auto Submit(std::uint32_t, std::span<Encoder* const> lists, std::span<const NativeWait>,
                        std::uint64_t signal) -> Result<void> override
            {
                if (auto ready = Current(); !ready) return ready;
                m_fences.Reserve(m_fences.Size() + 1);
                for (auto* list : lists)
                    if (auto ok = Execute(*list, m_state); !ok)
                    {
                        // A partial stream cannot be rolled back to the public pre-submit state.
                        auto error = ok.error();
                        error.code = ErrorCode::DeviceLost;
                        return std::unexpected(std::move(error));
                    }
                const auto sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
                if (!sync) return std::unexpected(Error{ErrorCode::DeviceLost, "OpenGL fence creation failed"});
                m_fences.PushBack({signal, sync});
                return {};
            }

            auto Completed(std::uint32_t) -> Result<std::uint64_t> override
            {
                if (auto ready = Current(); !ready) return std::unexpected(ready.error());
                auto completed = m_completed;
                for (auto fence : m_fences)
                {
                    const auto status = glClientWaitSync(fence.sync, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
                    if (status == GL_WAIT_FAILED)
                        return std::unexpected(Error{ErrorCode::DeviceLost, "OpenGL poll failed"});
                    if (status == GL_TIMEOUT_EXPIRED) break;
                    completed = fence.value;
                }
                Retire(completed);
                return m_completed;
            }

            auto Wait(std::uint32_t, std::uint64_t value) -> Result<void> override
            {
                if (auto ready = Current(); !ready) return ready;
                if (m_completed >= value) return {};
                for (const auto& fence : m_fences)
                    if (fence.value == value)
                    {
                        const auto status = glClientWaitSync(fence.sync, GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
                        if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED)
                            return std::unexpected(Error{ErrorCode::DeviceLost, "OpenGL wait failed"});
                        Retire(value);
                        return {};
                    }
                return std::unexpected(Error{ErrorCode::InvalidArgument, "Unknown OpenGL queue point"});
            }
        };
    }

    auto CreateDevice(const DeviceDesc& desc) -> Result<std::unique_ptr<Device>>
    {
        if (s_active)
            return std::unexpected(Error{ErrorCode::InvalidState, "Only one OpenGL device per thread is supported"});
        if (!desc.pipelineCache.empty())
            return std::unexpected(Error{ErrorCode::Unsupported, "OpenGL pipeline caches are driver-managed"});
        auto context = Context::Create();
        if (!context) return std::unexpected(context.error());
        auto provider = std::make_unique<Provider>(std::move(*context));
        if (auto ok = provider->Initialize(desc); !ok) return std::unexpected(ok.error());
        return std::make_unique<Device>(std::move(provider));
    }
}
