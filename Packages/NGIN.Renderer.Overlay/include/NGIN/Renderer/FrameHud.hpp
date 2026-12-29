#pragma once

#include <NGIN/Graphics/Graphics.hpp>
#include <chrono>
#include <memory>

namespace NGIN::Renderer
{
    enum class StatsView { Compact, Graph, Off };

    // Draw after finishing the swapchain image in Present state. Call Presented
    // only after successful presentation. Reset after a pause or surface change.
    class FrameHud
    {
    public:
        explicit FrameHud(Graphics::Device&, StatsView mode = StatsView::Compact);
        ~FrameHud();
        void Cycle();
        void Reset();
        [[nodiscard]] auto Expanded() const -> bool;
        [[nodiscard]] auto Refreshing() const -> bool;
        auto Draw(const Graphics::AcquiredImage&, std::span<const std::string> details = {}) -> Graphics::QueuePoint;
        void Presented(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
