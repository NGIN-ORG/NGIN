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
            for (const auto& chain : m_chains)
                for (auto level : chain) static_cast<void>(m_device.Destroy(level));
        }

        auto OwnChain(Graphics::Result<std::vector<Graphics::Texture>> result)
            -> Graphics::Result<std::span<const Graphics::Texture>>
        {
            if (!result) return std::unexpected(result.error());
            try { m_chains.push_back(std::move(*result)); }
            catch (...)
            {
                for (auto handle : *result) static_cast<void>(m_device.Destroy(handle));
                throw;
            }
            return std::span<const Graphics::Texture>(m_chains.back());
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
        std::vector<std::vector<Graphics::Texture>> m_chains;
    };

    [[nodiscard]] auto Geometry(Handles&, Graphics::CommandRecorder&, std::span<const Byte>, Graphics::Access)
        -> Graphics::Result<Graphics::Buffer>;
    [[nodiscard]] auto Texture(Handles&, Graphics::CommandRecorder&, const Assets::TextureView&)
        -> Graphics::Result<Graphics::Texture>;
}
