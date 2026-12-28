#pragma once

#include <NGIN/World/World.hpp>
#include <NGIN/Platform/Input.hpp>
#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace NGIN::Assets
{
    struct Collision;
}

namespace Meadow
{
    using CollisionSource = std::function<const NGIN::Assets::Collision*(std::uint64_t)>;

    struct Controls
    {
        float forward{}, right{}, turn{}, look{};
        bool lift{}, jump{};
    };

    // Held input. Clock ownership stays with the host. One Step is 1/60 s.
    [[nodiscard]] auto ReadInput(const NGIN::Platform::InputFrame&) -> Controls;
    [[nodiscard]] auto ReplayInput(unsigned tick) -> Controls;
    inline constexpr unsigned ReplayTicks = 540;

    class Game
    {
      public:
        Game(const NGIN::World::Snapshot& source, const NGIN::Assets::PackView& pack,
             const std::filesystem::path& sceneFile, const CollisionSource& live = {});
        ~Game();
        void Step(Controls input);
        [[nodiscard]] auto Eye() const -> std::array<float, 3>;
        [[nodiscard]] auto Forward() const -> std::array<float, 3>;
        [[nodiscard]] auto Status() const -> std::string;
        [[nodiscard]] auto Summary() const -> std::string;
        [[nodiscard]] auto Won() const -> bool;
        [[nodiscard]] auto Snapshot() const -> const NGIN::World::Snapshot&;
        void Save(const std::filesystem::path&) const;
        void Restore(const std::filesystem::path&);

      private:
        friend void VerifyGame(const NGIN::World::Snapshot&, const NGIN::Assets::PackView&,
                               const std::filesystem::path&);
        struct Impl;
        std::unique_ptr<Impl> m_state;
    };

    void VerifyGame(const NGIN::World::Snapshot&, const NGIN::Assets::PackView&,
                    const std::filesystem::path& sceneFile);
} // namespace Meadow
