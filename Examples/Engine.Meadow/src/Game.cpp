#include "Game.hpp"
#include "Geometry.hpp"
#include <NGIN/Assets/Collision.hpp>
#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>

namespace Meadow
{
    namespace fs = std::filesystem;
    namespace A = NGIN::Assets;
    using V = NGIN::Math::Vector3F;
    using Matrix = NGIN::Math::AffineMatrix3D;
    using SnapshotType = NGIN::World::Snapshot;

    namespace
    {
        constexpr float Dt = 1.f / 60, Radius = .26f;
        constexpr unsigned LiftTicks = 56;
        // Only persistent simulation values belong in a save. Collision shapes
        // and render poses are reconstructed from the authored objects.
        struct State
        {
            unsigned tick{}, lift{};
            float x{}, z{13.f}, yaw{}, pitch{-.055f}, height{}, vy{};
            bool latched{}, won{};
        };

        auto Find(const SnapshotType& snapshot, unsigned id, unsigned mesh) -> unsigned
        {
            for (unsigned i = 0; i < snapshot.objects.Size(); ++i)
                if (snapshot.objects[i].id == id && snapshot.objects[i].mesh.value == mesh)
                    return i;
            throw std::runtime_error(std::format("Alder Reach needs object {} with mesh {}", id, mesh));
        }

        auto Check(A::CollisionResult value) -> A::Collision
        {
            if (!value)
                throw std::runtime_error(std::string(value.error()));
            return std::move(*value);
        }

        auto Proxy(const A::PackView& pack, A::AssetId id, const fs::path& scene, const CollisionSource& live)
            -> A::Collision
        {
            auto validate = [&](A::Collision data) {
                if (id.value == 109)
                    for (const auto& shape : data.shapes)
                        if (shape.kind == A::CollisionKind::Triangles)
                            throw std::runtime_error("Moving gate requires convex or primitive collision");
                return data;
            };
            // A live edit session supersedes any previous export on disk.
            if (live)
                if (const auto* shapes = live(id.value))
                    return validate(*shapes);
            auto path = scene;
            path += "." + std::to_string(id.value) + ".ngcl";
            if (!live && fs::exists(path))
            {
                const auto n = fs::file_size(path);
                if (n > 16 * 1024 * 1024)
                    throw std::runtime_error("Collision sidecar exceeds 16 MiB");
                std::vector<NGIN::Byte> bytes(n);
                if (!std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(bytes.data()), n))
                    throw std::runtime_error("Could not read collision proxy");
                return validate(Check(A::ReadCollision(pack, id, bytes)));
            }
            const auto view = pack.Mesh(id);
            if (!view)
                throw std::runtime_error("Missing collision mesh");
            return Check(A::BuildCollision(*view, {.kind = A::CollisionKind::Box, .moving = id.value == 109}));
        }

        auto Articulate(const Matrix& base, unsigned lift) -> Matrix
        {
            const double t = double(lift) / LiftTicks;
            const double angle = 1.48 * t * t * (3 - 2 * t);
            Matrix result = base;
            for (unsigned i = 0; i < 3; ++i)
            {
                result(i, 0) = base(i, 0) * std::cos(angle) + base(i, 1) * std::sin(angle);
                result(i, 1) = base(i, 1) * std::cos(angle) - base(i, 0) * std::sin(angle);
            }
            return result;
        }
    } // namespace

    auto ReadInput(const NGIN::Platform::InputFrame& input) -> Controls
    {
        using K = NGIN::Platform::Key;
        if (!input.focused)
            return {};
        auto axis = [&](K a, K b) { return float(input.Down(a)) - float(input.Down(b)); };
        return {axis(K::W, K::S),
                axis(K::D, K::A),
                axis(K::Right, K::Left),
                axis(K::Up, K::Down),
                input.Down(K::E) || input.Pressed(K::E),
                input.Down(K::Space) || input.Down(K::J) || input.Pressed(K::Space) || input.Pressed(K::J)};
    }

    auto ReplayInput(unsigned tick) -> Controls
    {
        return {.forward = tick < 450 ? 1.f : 0.f, .lift = tick == 148, .jump = tick == 259};
    }

    struct Game::Impl
    {
        State s;
        SnapshotType snapshot;
        unsigned gate;
        Matrix hinge;
        double targetX, targetZ;
        A::Collision scenery, gateLocal;
        std::optional<A::Collision> cell;
        unsigned contacts{}, evictions{}, returns{};

        Impl(const SnapshotType& source, const A::PackView& pack, const fs::path& file, const CollisionSource& live)
            : snapshot(source), gate(Find(source, 1, 109)), hinge(source.objects[gate].current),
              gateLocal(Proxy(pack, {109}, file, live))
        {
            const auto& marker = source.objects[Find(source, 5, 112)].current;
            targetX = marker(0, 3);
            targetZ = marker(2, 3);
            (void)Find(source, 4, 111);
            for (const auto& item : source.objects)
            {
                const auto id = item.mesh.value;
                if (item.id == 1 || id == 102 || id == 104 || (id >= 105 && id <= 107) || id == 114)
                    continue;
                auto shapes = Check(A::TransformCollision(Proxy(pack, item.mesh, file, live), item.current));
                for (auto& shape : shapes.shapes)
                    scenery.shapes.push_back(std::move(shape));
            }
            snapshot.tick = 0;
            Refresh(true);
        }

        auto DistanceToGate() const -> double
        {
            return std::hypot(s.x - hinge(0, 3) - 1.48 * hinge(0, 0), s.z - hinge(2, 3) - 1.48 * hinge(2, 0));
        }

        void Refresh(bool rebuild)
        {
            auto& item = snapshot.objects[gate];
            item.previous = item.current;
            if (rebuild)
                item.current = Articulate(hinge, s.lift);
            const bool near = DistanceToGate() <= 11;
            if (!near && cell)
            {
                cell.reset();
                ++evictions;
            }
            if (near && (!cell || rebuild))
            {
                if (!cell && evictions)
                    ++returns;
                cell = Check(A::TransformCollision(gateLocal, item.current));
            }
        }

        void Move(float dx, float dz)
        {
            if (dx == 0 && dz == 0)
                return;
            const float floor = Ground(s.x, s.z) + s.height;
            const V a{s.x, floor + Radius, s.z}, b{s.x, floor + 1.39f, s.z}, delta{dx, 0, dz};
            float fraction = 1;
            auto sweep = [&](const A::Collision& shapes) {
                if (auto h = A::SweepCapsule(shapes, a, b, Radius, delta); h && h->fraction < fraction)
                {
                    if (h->fraction == 0 && h->normal.X() * dx + h->normal.Z() * dz >= 0)
                        return;
                    ++contacts;
                    fraction = std::max(0.f, h->fraction - .002f);
                }
            };
            sweep(scenery);
            if (cell)
                sweep(*cell);
            s.x = std::clamp(s.x + dx * fraction, -15.7f, 15.7f);
            s.z = std::clamp(s.z + dz * fraction, -15.7f, 15.7f);
        }

        void Step(Controls input)
        {
            ++s.tick;
            snapshot.tick = s.tick;
            s.yaw = std::remainder(s.yaw + input.turn * .032f, 6.2831853f);
            s.pitch = std::clamp(s.pitch + input.look * .022f, -1.28f, 1.28f);
            if (input.lift && DistanceToGate() < 2.45)
                s.latched = true;
            const bool moving = s.latched && s.lift < LiftTicks;
            if (moving)
                ++s.lift;
            Refresh(moving);
            if (input.jump && s.height == 0)
                s.vy = 4.75f;
            s.vy -= 11.5f * Dt;
            s.height = std::max(0.f, s.height + s.vy * Dt);
            if (s.height == 0)
                s.vy = 0;
            const float d = 3.3f * Dt / std::max(1.f, std::hypot(input.forward, input.right));
            Move((input.forward * std::sin(s.yaw) + input.right * std::cos(s.yaw)) * d, 0);
            Move(0, (input.right * std::sin(s.yaw) - input.forward * std::cos(s.yaw)) * d);
            if (s.lift == LiftTicks && std::hypot(s.x - targetX, s.z - targetZ) < 1.38)
                s.won = true;
        }
    };

    Game::Game(const SnapshotType& source, const A::PackView& pack, const fs::path& file, const CollisionSource& live)
        : m_state(std::make_unique<Impl>(source, pack, file, live))
    {
    }
    Game::~Game() = default;
    void Game::Step(Controls input)
    {
        m_state->Step(input);
    }
    auto Game::Snapshot() const -> const SnapshotType&
    {
        return m_state->snapshot;
    }
    auto Game::Won() const -> bool
    {
        return m_state->s.won;
    }

    auto Game::Eye() const -> std::array<float, 3>
    {
        const auto& s = m_state->s;
        return {s.x, Ground(s.x, s.z) + s.height + 1.58f, s.z};
    }

    auto Game::Forward() const -> std::array<float, 3>
    {
        const auto& s = m_state->s;
        return {std::sin(s.yaw) * std::cos(s.pitch), std::sin(s.pitch), -std::cos(s.yaw) * std::cos(s.pitch)};
    }

    auto Game::Status() const -> std::string
    {
        const auto& s = m_state->s;
        if (s.won)
            return "Survey 06 reached";
        if (!s.latched)
            return m_state->DistanceToGate() < 2.45 ? "E  Lift the gate" : "WASD  Walk to the gate    Arrows  Look";
        if (s.lift < LiftTicks)
            return "Gate opening";
        if (s.z > 0)
            return "J  Jump the fallen log";
        return "Find orange survey marker 06";
    }

    auto Game::Summary() const -> std::string
    {
        const auto& s = m_state->s;
        return std::format("tick={} x={:.4f} z={:.4f} lift={} contacts={} evictions={} returns={} won={}", s.tick, s.x,
                           s.z, s.lift, m_state->contacts, m_state->evictions, m_state->returns, s.won);
    }

    void Game::Save(const fs::path& path) const
    {
        auto temp = path;
        temp += "." + std::to_string(std::random_device{}()) + ".tmp";
        const auto& s = m_state->s;
        std::ofstream out(temp, std::ios::binary);
        out.imbue(std::locale::classic());
        out << "ALDER 2 " << std::setprecision(9) << s.tick << ' ' << s.x << ' ' << s.z << ' ' << s.yaw << ' '
            << s.pitch << ' ' << s.height << ' ' << s.vy << ' ' << s.latched << ' ' << s.lift << ' ' << s.won << '\n';
        out.close();
        std::error_code ec;
        if (out)
            fs::rename(temp, path, ec);
        if (!out || ec)
        {
            fs::remove(temp, ec);
            throw std::runtime_error("Could not replace Alder Reach save");
        }
    }

    void Game::Restore(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        in.imbue(std::locale::classic());
        std::string tag;
        int version = 0;
        State next;
        if (!in || fs::file_size(path) > 512 || !(in >> tag >> version) || tag != "ALDER")
            throw std::runtime_error("Missing or invalid Alder Reach save");
        if (version == 1)
        {
            // The first save stored only the latched gate flag.
            in >> next.latched;
            next.lift = next.latched ? LiftTicks : 0;
        }
        else if (version == 2)
            in >> next.tick >> next.x >> next.z >> next.yaw >> next.pitch >> next.height >> next.vy >> next.latched >>
                next.lift >> next.won;
        else
            throw std::runtime_error("Unsupported Alder Reach save version");
        if (!in ||
            !(std::abs(next.x) <= 15.7f && std::abs(next.z) <= 15.7f && std::abs(next.yaw) <= 3.142f &&
              std::abs(next.pitch) <= 1.28f && next.height >= 0 && next.height <= 1.2f && std::abs(next.vy) < 6) ||
            next.lift > LiftTicks || next.latched != (next.lift != 0) || (next.won && next.lift != LiftTicks) ||
            next.tick > 4000000000U || !(in >> std::ws).eof())
            throw std::runtime_error("Invalid Alder Reach save values");
        auto& game = *m_state;
        game.s = next;
        game.snapshot.tick = next.tick;
        game.cell.reset();
        game.Refresh(true);
        auto& gate = game.snapshot.objects[game.gate];
        gate.previous = gate.current;
    }

    void VerifyGame(const SnapshotType& source, const A::PackView& pack, const fs::path& file)
    {
        const auto scratch = fs::temp_directory_path() / std::format("NGIN-Alder-{}", std::random_device{}());
        if (!fs::create_directory(scratch))
            throw std::runtime_error("Need a fresh save folder");
        const auto save = scratch / "slot";
        struct Remove
        {
            fs::path file;
            ~Remove()
            {
                std::error_code ec;
                fs::remove(file, ec);
                fs::remove(file.parent_path(), ec);
            }
        } cleanup{save};
        auto require = [](bool pass, const char* why) {
            if (!pass)
                throw std::runtime_error(why);
        };
        Game replay(source, pack, file), restored(source, pack, file), closed(source, pack, file),
            grounded(source, pack, file);
        const auto gate = Find(source, 1, 109);
        for (unsigned tick = 0; tick < ReplayTicks; ++tick)
        {
            auto input = ReplayInput(tick);
            replay.Step(input);
            if (tick == 176)
            {
                replay.Save(save);
                restored.Restore(save);
            }
            if (tick > 176)
            {
                restored.Step(input);
                require(restored.Eye() == replay.Eye() && restored.Forward() == replay.Forward() &&
                            restored.Snapshot().objects[gate].current == replay.Snapshot().objects[gate].current,
                        "Restore diverged mid-lift");
            }
            input.jump = false;
            grounded.Step(input);
            input.lift = false;
            closed.Step(input);
        }
        std::cout << "Closed " << closed.Summary() << "\nNo jump " << grounded.Summary() << "\nReplay "
                  << replay.Summary() << '\n';
        require(closed.Eye()[2] > 6 && grounded.Eye()[2] > .35f && grounded.Eye()[2] < .7f && !grounded.Won() &&
                    !closed.Won(),
                "Gate or log collision failed");
        require(replay.Won() && restored.Won() && replay.m_state->evictions == 1 && !replay.m_state->cell,
                "Replay did not reach survey and evict the gate");
        const auto pose = replay.Snapshot().objects[gate].current;
        replay.Save(save);
        restored.Restore(save);
        for (int i = 0; i < 320; ++i)
            restored.Step({.forward = -1, .jump = i == 134});
        std::cout << "Return " << restored.Summary() << '\n';
        require(restored.Eye()[2] > 6 && restored.m_state->returns == 1 && restored.m_state->cell &&
                    restored.Snapshot().objects[gate].current == pose,
                "Re-entered gate was closed");
        std::ofstream(save) << "ALDER 1 1\n";
        restored.Restore(save);
        require(restored.Snapshot().objects[gate].current == pose, "Old save did not migrate");
        const auto prior = restored.Summary();
        for (auto bad : {"ALDER 7", "ALDER 1 1 junk", "ALDER 2 82 0", "ALDER 2 82 22 0 0 0 0 0 1 56 1"})
        {
            std::ofstream(save) << bad;
            bool failed = false;
            try
            {
                restored.Restore(save);
            }
            catch (const std::runtime_error&)
            {
                failed = true;
            }
            require(failed && prior == restored.Summary(), "Malformed save changed state");
        }
        std::cout << "Save, migration, invalid input and gate re-entry passed\n";
    }
} // namespace Meadow
