#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <NGIN/ECS/World.hpp>
#include <NGIN/IO/Path.hpp>
#include <NGIN/World/World.hpp>

#include <array>
#include <string_view>

namespace Moss
{
    using namespace NGIN;

    constexpr int Tile = 16, Columns = 112, Rows = 18, Chunk = 16;
    constexpr int Width = Columns * Tile, Height = Rows * Tile, Ticks = 120;
    constexpr std::string_view Brushes = "#=/\\^~*CPH.";
    struct Point
    {
        int x{}, y{};
        auto operator==(const Point&) const -> bool = default;
    };

    // Authored grid, top left origin. Each strip owns its collision and paint cells.
    struct Level
    {
        std::array<std::array<char, Chunk * Rows>, Columns / Chunk> strips{};
        Level();
        [[nodiscard]] auto Get(int x, int y) const -> char;
        void Set(int x, int y, char tile);
        [[nodiscard]] auto Find(char tile) const -> Point;
        [[nodiscard]] auto Count(char tile) const -> int;
        [[nodiscard]] auto Serialize() const -> Text::String;
        static auto Parse(std::string_view text) -> Level;
        static auto Load(const IO::Path& path) -> Level;
        static auto LoadScene(const IO::Path& path) -> Level;
        static auto FromTiles(const World::Snapshot& snapshot, bool playing) -> Level;
        void Save(const IO::Path& path) const;
        auto operator==(const Level&) const -> bool = default;
    };

    struct Action
    {
        int axis{};
        bool jump{}, restart{};
    };
    enum class Cue { None, Step, Jump, Land, Ember, Lantern, Thorns, Home };

    struct Runner
    {
        Point foot{}, spawn{};
        int vx{}, vy{}, rx{}, ry{}; // 1/256 px per tick and residual subpixels
        int grace{}, buffer{}, direction{1}, stride{}, jumps{}, deaths{}, checkpoint{-1};
        int flash{}, hint{};
        UInt64 collected{};
        bool grounded{}, held{}, won{};
        auto operator==(const Runner&) const -> bool = default;
    };

    struct Wisp
    {
        Point position;
        unsigned index;
        bool lit;
    };

    struct Mote
    {
        int x{}, y{}, vx{}, vy{}, life{};
        unsigned color{};
    };

    class Game
    {
    public:
        explicit Game(const Level& level);
        void Reset();
        auto Step(Action action) -> Cue;
        [[nodiscard]] auto Hero() const -> const Runner& { return m_ecs.Get<Runner>(m_runner); }
        [[nodiscard]] auto Ember(ECS::EntityId id) const -> const Wisp& { return m_ecs.Get<Wisp>(id); }
        [[nodiscard]] auto Time() const -> unsigned { return m_tick; }
        [[nodiscard]] auto Embers() const -> const auto& { return m_embers; }
        [[nodiscard]] auto Particles() const -> const auto& { return m_motes; }
        [[nodiscard]] auto Ledges() const -> const auto& { return m_ledges; }
        [[nodiscard]] auto Terrain() const -> const Level& { return m_level; }
        [[nodiscard]] auto Gate() const -> Point { return m_gate; }
        [[nodiscard]] auto Count() const -> int;
        [[nodiscard]] auto Offset() const -> int;

    private:
        Level m_level;
        ECS::World m_ecs;
        ECS::EntityId m_runner{};
        Containers::Vector<ECS::EntityId> m_embers;
        Containers::Vector<Point> m_ledges;
        std::array<Mote, 96> m_motes{};
        Point m_gate;
        unsigned m_tick{}, m_next{};
        void Burst(Point p, unsigned rgb, int count);
        [[nodiscard]] auto Solid(Point p) const -> bool;
        [[nodiscard]] auto Surface(int x, int low, int high) const -> int;
    };

    // Each run records a number of identical fixed-step inputs.
    using Replay = Containers::Vector<Action>;
    auto ReadReplay(const IO::Path& path) -> Replay;
}
