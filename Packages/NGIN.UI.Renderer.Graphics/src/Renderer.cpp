#include <NGIN/UI/Renderer/Graphics.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace NGIN::ShaderCompiler
{
    auto UIShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::UI
{
    namespace
    {
        namespace G = NGIN::Graphics;
        constexpr const char* RendererName = "NGIN.Graphics";

        auto Failure(UIErrorCode code, const char* detail, const char* operation) -> std::unexpected<UIError>
        {
            return std::unexpected(MakeUIError(code, detail, RendererName, operation));
        }

        auto NativeFailure(const G::Error& error, const char* operation) -> std::unexpected<UIError>
        {
            const auto code = error.code == G::ErrorCode::OutOfMemory ? UIErrorCode::OutOfMemory :
                              error.code == G::ErrorCode::DeviceLost ? UIErrorCode::BackendUnavailable :
                                                                       UIErrorCode::RenderFailed;
            return std::unexpected(MakeUIError(code, error.message.c_str(), RendererName, operation,
                                               "", static_cast<Int32>(error.nativeCode)));
        }

        auto Unsupported() -> std::unexpected<UIError>
        {
            return Failure(UIErrorCode::Unsupported, "The host owns the render target and presentation", "Surface");
        }

        struct Image
        {
            TextureCreateInfo info;
            UInt32 pitch{};
            std::vector<std::byte> bytes;
            G::Texture texture;
            UInt64 revision = 1;
            UInt64 uploaded{};
            UInt64 recorded{};
        };

        // Destroying a handle after recording is safe. The RHI pins it until the
        // list is discarded or the submission has retired on the GPU.
        struct TemporaryBuffer
        {
            G::Device& device;
            G::Buffer buffer{};

            ~TemporaryBuffer()
            {
                if (buffer.device) static_cast<void>(device.Destroy(buffer));
            }
        };

        auto Upload(G::Device& device, std::span<const std::byte> bytes, TemporaryBuffer& staging)
            -> G::Result<void>
        {
            const auto created = device.CreateBuffer({bytes.size(), G::Memory::Upload, "UI upload"});
            if (!created) return std::unexpected(created.error());
            staging.buffer = *created;
            return device.Write(staging.buffer, 0, bytes);
        }

        auto UploadGeometry(G::Device& device, G::CommandRecorder& commands,
                            std::span<const std::byte> bytes, G::Access usage, TemporaryBuffer& destination)
            -> G::Result<void>
        {
            TemporaryBuffer staging{device};
            if (auto result = Upload(device, bytes, staging); !result) return result;
            const auto buffer = device.CreateBuffer({bytes.size(), G::Memory::Device, "UI geometry"});
            if (!buffer) return std::unexpected(buffer.error());
            destination.buffer = *buffer;
            if (auto result = commands.Barrier(*buffer, G::Access::Undefined, G::Access::CopyDest); !result)
                return result;
            if (auto result = commands.CopyBuffer(staging.buffer, 0, *buffer, 0, bytes.size()); !result)
                return result;
            return commands.Barrier(*buffer, G::Access::CopyDest, usage);
        }

        auto UploadImage(G::Device& device, G::CommandRecorder& commands, Image& image) -> G::Result<void>
        {
            TemporaryBuffer staging{device};
            if (auto result = Upload(device, image.bytes, staging); !result) return result;
            const auto before = image.uploaded ? G::Access::FragmentRead : G::Access::Undefined;
            if (auto result = commands.Barrier(image.texture, before, G::Access::CopyDest); !result)
                return result;
            if (auto result = commands.CopyTexture(image.texture, staging.buffer, image.pitch, true); !result)
                return result;
            if (auto result = commands.Barrier(image.texture, G::Access::CopyDest, G::Access::FragmentRead); !result)
                return result;
            image.recorded = image.revision;
            return {};
        }

        auto Clip(PixelRect rect, PixelSize extent) -> G::Rect
        {
            const auto x = std::clamp<Int64>(rect.x, 0, extent.width);
            const auto y = std::clamp<Int64>(rect.y, 0, extent.height);
            const auto right = std::clamp<Int64>(Int64(rect.x) + rect.width, x, extent.width);
            const auto bottom = std::clamp<Int64>(Int64(rect.y) + rect.height, y, extent.height);
            return {UInt32(x), UInt32(y), UInt32(right - x), UInt32(bottom - y)};
        }

        auto ByteCount(TextureFormat format) -> UInt32
        {
            return format == TextureFormat::R8 ? 1u : 4u;
        }

        class Renderer final : public IGraphicsRenderer
        {
        public:
            explicit Renderer(G::Device& device) : m_device(device)
            {
                static std::atomic<UInt32> s_generation{1};
                m_generation = s_generation.fetch_add(1, std::memory_order_relaxed);
            }

            ~Renderer() override
            {
                for (auto& [index, image] : m_images)
                    static_cast<void>(m_device.Destroy(image.texture));
                for (const auto& pipeline : m_pipelines)
                    if (pipeline.device) static_cast<void>(m_device.Destroy(pipeline));
            }

            auto Prepare(G::Format format) -> UIResult<void>
            {
                const auto shaderFormat = m_device.Info().api == G::Api::Vulkan
                                              ? ShaderCompiler::Format::SpirV : ShaderCompiler::Format::Dxil;
                const auto find = [shaderFormat](std::string_view name) -> std::span<const std::byte>
                {
                    return ShaderCompiler::FindShader(name, shaderFormat, ShaderCompiler::UIShaders());
                };
                static_assert(sizeof(RenderVertex) == 20);
                constexpr G::BindingLayout bindings[] = {{0, G::BindingType::ReadBuffer, sizeof(RenderVertex)},
                                                        {1, G::BindingType::SampledTexture},
                                                        {2, G::BindingType::Sampler}};
                for (std::size_t i = 0; i < m_pipelines.size(); ++i)
                {
                    G::PipelineDesc desc{};
                    desc.vertex = find("Overlay.vs");
                    desc.fragment = find(i < 2 ? "Overlay.ps" : "Glyph.ps");
                    desc.bindings = bindings;
                    desc.colorFormat = format;
                    desc.premultipliedAlpha = (i % 2) != 0;
                    desc.label = i < 2 ? "UI image" : "UI glyph";
                    if (auto check = ShaderCompiler::ValidatePipeline(desc, m_device.Info().api, ShaderCompiler::UIShaders()); !check)
                        return NativeFailure(check.error(), "ValidatePipeline");
                    auto created = m_device.CreatePipeline(desc);
                    if (!created) return NativeFailure(created.error(), "CreatePipeline");
                    m_pipelines[i] = *created;
                }
                const auto white = CreateTexture({{1, 1}, TextureFormat::RGBA8, TextureFilter::Nearest});
                if (!white) return std::unexpected(white.error());
                m_white = *white;
                std::fill_n(m_images.at(m_white.index).bytes.begin(), 4, std::byte{0xff});
                return {};
            }

            auto Name() const noexcept -> const char* override { return RendererName; }
            auto ContractVersion() const noexcept -> BackendContractVersion override
            {
                return CurrentBackendContractVersion;
            }
            auto Capabilities() const noexcept -> RenderCapabilityFlags override
            {
                return RequiredRenderCapabilities | RenderCapabilityFlags::TextureUpdates;
            }
            auto Initialize(const RenderInitInfo&) noexcept -> UIResult<void> override { return {}; }

            auto CreateSurface(PlatformWindowHandle, PixelSize) noexcept -> UIResult<RenderSurfaceHandle> override
            {
                return Unsupported();
            }
            auto ResizeSurface(RenderSurfaceHandle, PixelSize) noexcept -> UIResult<void> override { return Unsupported(); }
            auto DestroySurface(RenderSurfaceHandle) noexcept -> UIResult<void> override { return Unsupported(); }
            auto Render(RenderSurfaceHandle, const RenderPacket&) noexcept -> UIResult<void> override { return Unsupported(); }
            auto Present(RenderSurfaceHandle) noexcept -> UIResult<void> override { return Unsupported(); }
            auto WaitIdle() noexcept -> UIResult<void> override { return Unsupported(); }

            auto CreateTexture(const TextureCreateInfo& info) noexcept -> UIResult<TextureHandle> override
            {
                const UInt64 pitch = (UInt64(info.size.width) * ByteCount(info.format) + 255) & ~UInt64{255};
                if (info.size.IsEmpty() || info.format > TextureFormat::BGRA8 || info.filter > TextureFilter::Linear ||
                    pitch > std::numeric_limits<UInt32>::max() || pitch * info.size.height > std::numeric_limits<UIntSize>::max() ||
                    m_next == TextureHandle::INVALID_INDEX)
                    return Failure(UIErrorCode::InvalidArgument, "Invalid texture description", "CreateTexture");
                try
                {
                    Image image{};
                    image.info = info;
                    image.pitch = UInt32(pitch);
                    const auto format = info.format == TextureFormat::R8 ? G::Format::R8 :
                                        info.format == TextureFormat::BGRA8 ? G::Format::BGRA8 : G::Format::RGBA8;
                    auto created = m_device.CreateTexture({info.size.width, info.size.height, format, "UI texture"});
                    if (!created) return NativeFailure(created.error(), "CreateTexture");
                    image.texture = *created;
                    try
                    {
                        image.bytes.resize(UIntSize(pitch * info.size.height));
                        m_images.emplace(m_next, std::move(image));
                    }
                    catch (...)
                    {
                        static_cast<void>(m_device.Destroy(*created));
                        throw;
                    }
                    return TextureHandle{m_next++, m_generation};
                }
                catch (...)
                {
                    return Failure(UIErrorCode::OutOfMemory, "Texture allocation failed", "CreateTexture");
                }
            }

            auto UpdateTexture(TextureHandle handle, const TextureUpdateInfo& update) noexcept -> UIResult<void> override
            {
                auto* image = Find(handle);
                if (!image || handle == m_white)
                    return Failure(UIErrorCode::ResourceFailed, "Unknown texture", "UpdateTexture");
                const auto [x, y, width, height] = update.region;
                const auto channels = ByteCount(image->info.format);
                const auto bytes = UIntSize(width) * channels;
                if (x < 0 || y < 0 || !width || !height || UInt64(x) + width > image->info.size.width ||
                    UInt64(y) + height > image->info.size.height || update.bytesPerRow < bytes ||
                    update.bytes.size() < bytes || height - 1 > (update.bytes.size() - bytes) / update.bytesPerRow)
                    return Failure(UIErrorCode::InvalidArgument, "Invalid texture rectangle, pitch or span", "UpdateTexture");
                for (UIntSize row = 0; row < height; ++row)
                    std::memcpy(image->bytes.data() + (row + UIntSize(y)) * image->pitch + UIntSize(x) * channels,
                                update.bytes.data() + row * update.bytesPerRow, bytes);
                ++image->revision;
                return {};
            }

            auto DestroyTexture(TextureHandle handle) noexcept -> UIResult<void> override
            {
                const auto* image = Find(handle);
                if (!image || handle == m_white)
                    return Failure(UIErrorCode::ResourceFailed, "Unknown texture", "DestroyTexture");
                const auto result = m_device.Destroy(image->texture);
                if (!result) return NativeFailure(result.error(), "DestroyTexture");
                m_images.erase(handle.index);
                return {};
            }

            auto Record(G::CommandRecorder& commands, G::Texture target, const RenderPacket& packet) noexcept
                -> UIResult<void> override
            {
                if (packet.loadAction != RenderLoadAction::Preserve)
                    return Failure(UIErrorCode::InvalidArgument, "An overlay must preserve scene contents", "Record");
                return RecordOffscreen(commands, target, packet);
            }

            auto RecordOffscreen(G::CommandRecorder& commands, G::Texture target, const RenderPacket& packet) noexcept
                -> UIResult<void> override
            {
                try
                {
                    FinishUploads(false);
                    if (packet.targetSize.IsEmpty() || packet.loadAction > RenderLoadAction::Preserve ||
                        !(packet.scaleFactor > 0) || !std::isfinite(packet.scaleFactor) ||
                        std::ranges::any_of(packet.indices, [&](auto index) { return index >= packet.vertices.size(); }))
                        return Failure(UIErrorCode::RenderFailed, "Invalid target, scale or vertex index", "Record");
                    for (const auto& batch : packet.batches)
                    {
                        if (batch.firstIndex > packet.indices.size() || batch.indexCount > packet.indices.size() - batch.firstIndex ||
                            batch.indexCount % 3 || batch.blendMode > BlendMode::PremultipliedAlpha ||
                            (batch.texture != TextureHandle{} && (!Find(batch.texture) || batch.texture == m_white)))
                            return Failure(UIErrorCode::RenderFailed, "Invalid batch or stale texture", "Record");
                    }
                    for (const auto& update : packet.textureUpdates)
                        if (auto result = UpdateTexture(update.texture, update.update); !result) return result;
                    if (auto result = Draw(commands, target, packet); !result)
                        return NativeFailure(result.error(), "Record");
                    return {};
                }
                catch (...)
                {
                    return Failure(UIErrorCode::OutOfMemory, "Frame staging failed", "Record");
                }
            }

            auto OnSubmitted() noexcept -> void override
            {
                FinishUploads(true);
            }

        private:
            auto FinishUploads(bool submitted) noexcept -> void
            {
                for (const auto handle : m_uploads)
                    if (auto* image = Find(handle))
                    {
                        if (submitted) image->uploaded = image->recorded;
                        image->recorded = 0;
                    }
                m_uploads.clear();
            }

            auto Find(TextureHandle handle) noexcept -> Image*
            {
                if (handle.generation != m_generation) return nullptr;
                auto it = m_images.find(handle.index);
                return it == m_images.end() ? nullptr : &it->second;
            }

            auto Draw(G::CommandRecorder& commands, G::Texture target, const RenderPacket& packet) -> G::Result<void>
            {
                TemporaryBuffer vertices{m_device}, indices{m_device};
                const bool draw = !packet.batches.empty() && !packet.indices.empty();
                if (draw)
                {
                    m_vertices.assign(packet.vertices.begin(), packet.vertices.end());
                    const float xScale = 2.0f / float(packet.targetSize.width);
                    const float yScale = 2.0f / float(packet.targetSize.height);
                    for (auto& v : m_vertices)
                    {
                        v.x = v.x * xScale - 1;
                        v.y = 1 - v.y * yScale;
                        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.u) || !std::isfinite(v.v))
                            return std::unexpected(G::Error{G::ErrorCode::InvalidArgument, "Non-finite UI vertex"});
                    }
                    auto result = UploadGeometry(m_device, commands, std::as_bytes(std::span(m_vertices)),
                                                 G::Access::VertexRead, vertices);
                    if (!result) return result;
                    result = UploadGeometry(m_device, commands, std::as_bytes(packet.indices), G::Access::IndexRead, indices);
                    if (!result) return result;
                    for (const auto& batch : packet.batches)
                    {
                        const auto handle = batch.texture ? batch.texture : m_white;
                        auto& image = *Find(handle);
                        if (image.revision == image.uploaded || image.recorded == image.revision) continue;
                        m_uploads.push_back(handle);
                        if (auto upload = UploadImage(m_device, commands, image); !upload) return upload;
                    }
                }
                const auto color = packet.clearColor;
                const G::Rendering pass{{color.red, color.green, color.blue, color.alpha},
                                        packet.loadAction == RenderLoadAction::Preserve};
                if (pass.preserve)
                    if (auto r = commands.Barrier(target, G::Access::ColorAttachment, G::Access::ColorAttachment); !r) return r;
                if (auto r = commands.BeginRendering(target, pass); !r) return r;
                if (draw)
                {
                    if (auto r = commands.SetIndexBuffer(indices.buffer); !r) return r;
                    const Image* lastImage = nullptr;
                    G::Pipeline lastPipeline{};
                    for (const auto& batch : packet.batches)
                    {
                        const auto clip = Clip(batch.scissor, packet.targetSize);
                        if (!clip.width || !clip.height || !batch.indexCount) continue;
                        const auto& image = *Find(batch.texture ? batch.texture : m_white);
                        const auto pipeline = m_pipelines[(image.info.format == TextureFormat::R8 ? 2 : 0) +
                                                         (batch.blendMode == BlendMode::Opaque ? 0 : 1)];
                        if (lastImage != &image || lastPipeline != pipeline)
                        {
                            const auto filter = image.info.filter == TextureFilter::Nearest ? G::Filter::Nearest : G::Filter::Linear;
                            const G::Binding bindings[] = {{vertices.buffer}, {image.texture}, {{}, filter}};
                            if (auto r = commands.Bind(pipeline, bindings); !r) return r;
                            lastImage = &image;
                            lastPipeline = pipeline;
                        }
                        if (auto r = commands.Scissor(clip); !r) return r;
                        if (auto r = commands.DrawIndexed({batch.indexCount, 1, batch.firstIndex, 0, 0}); !r) return r;
                    }
                }
                return commands.EndRendering();
            }

            G::Device& m_device;
            std::array<G::Pipeline, 4> m_pipelines{};
            std::unordered_map<UInt32, Image> m_images;
            std::vector<TextureHandle> m_uploads;
            std::vector<RenderVertex> m_vertices;
            TextureHandle m_white{};
            UInt32 m_generation{};
            UInt32 m_next{};
        };
    }

    auto CreateGraphicsRenderer(G::Device& device, G::Format format) noexcept
        -> UIResult<std::unique_ptr<IGraphicsRenderer>>
    {
        try
        {
            auto renderer = std::make_unique<Renderer>(device);
            if (auto result = renderer->Prepare(format); !result) return std::unexpected(result.error());
            return std::unique_ptr<IGraphicsRenderer>(std::move(renderer));
        }
        catch (...)
        {
            return Failure(UIErrorCode::OutOfMemory, "Renderer allocation failed", "CreateGraphicsRenderer");
        }
    }
}
