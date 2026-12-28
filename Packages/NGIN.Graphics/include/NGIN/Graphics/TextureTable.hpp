#pragma once

#include <NGIN/Graphics/Graphics.hpp>

namespace NGIN::Graphics
{
    namespace Detail
    {
        struct TextureVersion;
        struct TexturePool;
    }

    /// Stable material reference. A recycled slot has a different generation.
    struct TextureId
    {
        std::uint64_t table{};
        std::uint32_t slot{}, generation{};
        auto operator==(const TextureId&) const -> bool = default;
    };

    struct TextureBudget
    {
        std::uint32_t slots{};
        std::uint64_t imageBytes{}, stagingBytes{};
    };

    struct TextureUsage
    {
        std::uint32_t allocated{}, resident{};
        std::uint64_t publishedBytes{}, imageBytes{}, stagingBytes{};
        std::uint64_t uploads{}, evictions{}, budgetMisses{};
    };

    /// One row per requested ID, ready to copy into a shader indirection buffer.
    struct TextureEntry
    {
        std::uint32_t descriptor, firstMip, mipCount, revision;
    };
    static_assert(sizeof(TextureEntry) == 16);

    /// Keeps the published versions alive through graph setup and recording.
    /// The device must outlive the snapshot. Command lists acquire independent pins.
    class TextureSnapshot
    {
    public:
        [[nodiscard]] auto Entries() const -> std::span<const TextureEntry> { return m_entries; }
        /// Unique chains in descriptor order. Import every level as FragmentRead.
        [[nodiscard]] auto Views() const -> std::span<const std::span<const Texture>>
        {
            return std::span(m_views).first(m_versions.size());
        }
        [[nodiscard]] auto Ready(std::size_t descriptor) const -> QueuePoint;
        [[nodiscard]] auto Textures() const -> Binding;

    private:
        friend class TextureTable;
        std::vector<std::shared_ptr<const Detail::TextureVersion>> m_versions;
        std::vector<std::span<const Texture>> m_views;
        std::vector<TextureEntry> m_entries;
    };

    /// A single owner publishes on the graphics queue. Immutable snapshots may be
    /// read on recording workers. Image budgets count encoded blocks, including
    /// replaced versions still pinned by a snapshot, recording or submission.
    class TextureTable
    {
    public:
        TextureTable(Device& device, TextureBudget budget);
        ~TextureTable();
        TextureTable(const TextureTable&) = delete;
        auto operator=(const TextureTable&) -> TextureTable& = delete;

        [[nodiscard]] auto Reserve() -> Result<TextureId>;
        [[nodiscard]] auto Release(TextureId id) -> Result<void>;
        /// Supply tightly packed consecutive levels starting at firstMip of fullSize.
        /// A failed upload preserves the current version. Never waits for GPU completion.
        [[nodiscard]] auto Publish(TextureId id, TextureDesc fullSize, std::uint32_t firstMip,
                                   std::span<const std::span<const std::byte>> levels) -> Result<QueuePoint>;
        /// A supplied fallback replaces evicted or unpopulated IDs. Stale IDs always fail.
        /// The array is padded to the pipeline's declared descriptor count.
        [[nodiscard]] auto Snapshot(std::span<const TextureId> ids, std::uint32_t descriptors,
                                    std::optional<TextureId> fallback = {}) -> Result<TextureSnapshot>;
        /// Evict least recently sampled versions until published payload fits.
        /// Logical IDs remain valid. Issued snapshots retain their original contents.
        auto Trim(std::uint64_t publishedBytes) -> std::uint32_t;
        [[nodiscard]] auto Usage() const -> TextureUsage;

    private:
        std::unique_ptr<Detail::TexturePool> m_pool;
    };
}
