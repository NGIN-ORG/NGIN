#pragma once

#include <NGIN/Renderer/Pipeline.hpp>
#include <NGIN/Containers/Vector.hpp>

namespace NGIN::Renderer::Detail
{
    // Graph callbacks share the resident and frame handles. After recording,
    // command lists pin native resources independently until GPU retirement.
    class Handles
    {
    public:
        explicit Handles(Graphics::Device& device) : m_device(device) {}
        Handles(const Handles&) = delete;
        auto operator=(const Handles&) -> Handles& = delete;
        ~Handles()
        {
            for (auto handle : m_handles) static_cast<void>(m_device.Destroy(handle));
        }

        template<class T>
        auto Own(Graphics::Result<T> result) -> Graphics::Result<T>
        {
            if (result)
            {
                try { m_handles.PushBack(*result); }
                catch (...)
                {
                    static_cast<void>(m_device.Destroy(*result));
                    throw;
                }
            }
            return result;
        }

        auto Upload(std::span<const std::byte> bytes) -> Graphics::Result<Graphics::Buffer>
        {
            auto src = Own(m_device.CreateBuffer({bytes.size(), Graphics::Memory::Upload, "Renderer upload"}));
            if (!src) return std::unexpected(src.error());
            if (auto result = m_device.Write(*src, 0, bytes); !result) return std::unexpected(result.error());
            return src;
        }

        auto Device() const -> Graphics::Device& { return m_device; }

    private:
        Graphics::Device& m_device;
        Containers::Vector<Graphics::ResourceHandle> m_handles;
    };

    [[nodiscard]] auto Geometry(Handles&, Graphics::CommandRecorder&, std::span<const Byte>, Graphics::Access)
        -> Graphics::Result<Graphics::Buffer>;
    [[nodiscard]] auto Texture(Handles&, Graphics::CommandRecorder&, const Assets::TextureView&)
        -> Graphics::Result<Graphics::Texture>;
}
