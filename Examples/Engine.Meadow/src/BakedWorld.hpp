#pragma once

#include "WorldData.hpp"
#include <array>
#include <filesystem>
#include <memory>
#include <vector>

namespace Meadow
{
    namespace Archive
    {
        struct Index;
    }

    struct WorldRevision
    {
        std::uint64_t world{}, inputs{}, assets{};
        bool reach{};
        auto operator==(const WorldRevision&) const -> bool = default;
    };

    struct BakedPage
    {
        std::array<WorldVertex, 33 * 33> ground{};
        std::vector<WorldTree> trees;
    };

    // No scene parser, graph evaluator, renderer or editor is needed. The
    // immutable index pins the generation even while a cook publishes a new
    // one. Reads validate the requested ranges, Validate scans the whole set.
    class BakedWorld
    {
    public:
        [[nodiscard]] static auto Open(const std::filesystem::path& file) -> BakedWorld;
        [[nodiscard]] auto Revision() const -> WorldRevision;
        [[nodiscard]] auto Read(int x, int z, unsigned level) const -> BakedPage;
        [[nodiscard]] auto Height(float x, float z) const -> float;
        void Validate() const;

    private:
        explicit BakedWorld(std::shared_ptr<const Archive::Index> index);
        std::shared_ptr<const Archive::Index> m_index;
    };
}
