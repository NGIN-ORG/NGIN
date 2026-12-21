#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <NGIN/UI/Rendering.hpp>

#include <memory>

namespace NGIN::UI
{
/// @brief UI resource service and draw recorder for a host-owned device.
/// The host serializes access, submits on the graphics queue and presents.
class IGraphicsRenderer : public IRenderBackend
{
public:
    /// @brief Record one preserving overlay. The target must be in ColorAttachment
    /// state and stays in that state. All borrowed packet data is consumed before
    /// return. Discard the recorder if this call fails.
    [[nodiscard]] virtual auto Record(Graphics::CommandRecorder& commands,
                                      Graphics::Texture target, const RenderPacket& packet) noexcept
        -> UIResult<void> = 0;

    /// @brief Record into a dedicated UI target, with Clear or Preserve load action.
    [[nodiscard]] virtual auto RecordOffscreen(Graphics::CommandRecorder& commands,
                                               Graphics::Texture target, const RenderPacket& packet) noexcept
        -> UIResult<void> = 0;

    /// @brief Acknowledge the last successful recording after its submission,
    /// before recording again. Omit this call for an abandoned command list.
    virtual auto OnSubmitted() noexcept -> void = 0;
};

/// @brief Create an initialized renderer. The device must outlive the renderer.
[[nodiscard]] auto CreateGraphicsRenderer(Graphics::Device& device,
                                          Graphics::Format format = Graphics::Format::RGBA8) noexcept
    -> UIResult<std::unique_ptr<IGraphicsRenderer>>;
} // namespace NGIN::UI
