#pragma once

#include "Scene.hpp"

#include <NGIN/Graphics/Graphics.hpp>

#include <filesystem>
#include <memory>

namespace Harbor
{
    struct StreamingStats
    {
        std::uint64_t uploadedBytes{}; ///< Includes the initial fallback images.
        std::uint64_t readBytes{};     ///< Disk payload consumed, including stale reads.
        std::uint64_t replaced{};      ///< Published changes to a resident level.
        std::uint64_t evicted{};       ///< Replacements that released a higher level.
        std::uint64_t residentBytes{}; ///< Published RGBA8 bytes, excluding retired images.
        std::uint64_t budgetBytes{};
        std::uint64_t pending{};       ///< Materials still awaiting their desired level.
        std::uint64_t cacheHits{};     ///< Valid material packs reused at startup.
        std::uint64_t generated{};     ///< Material packs built or repaired.
    };

    /// Single render-thread owner. The graphics device must outlive the stream.
    class Streaming
    {
    public:
        /// Precompute and validate all four residency levels without a graphics device.
        static void Cook(const std::filesystem::path& cacheDirectory);

        Streaming(NGIN::Graphics::Device& device, std::filesystem::path cacheDirectory,
                  std::uint64_t budgetBytes);
        ~Streaming();

        /// Call before importing the current textures into a frame's render graph.
        /// Tests can wait for one disk request to make progress reproducible.
        void Update(Vec3 eye, bool deterministic);
        [[nodiscard]] auto Textures() const noexcept -> const std::array<NGIN::Graphics::Texture, MapCount>&;
        [[nodiscard]] auto Stats() const noexcept -> StreamingStats;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
