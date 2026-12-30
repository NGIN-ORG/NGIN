#pragma once

#include "Grove.hpp"
#include <NGIN/Renderer/Woodland/Frame.hpp>
#include <NGIN/Sync/Mutex.hpp>
#include <array>
#include <cstdint>
#include <thread>

namespace Forest
{
    class Route;

    // A copyable snapshot. No borrowed frame spans cross the thread boundary.
    struct Listener
    {
        Vec3 eye{}, forward{0, 0, -1};
        float sunlight = 1, wind = 1;
        bool audible = true;
    };

    class AmbienceMixer
    {
    public:
        static constexpr unsigned Rate = 48000, Frames = Rate / 100;
        using Block = std::array<std::int16_t, Frames * 2>;
        explicit AmbienceMixer(const Route& route) : m_route(route) {}
        void Mix(Listener listener, Block& output);

    private:
        struct Band
        {
            float bass{}, body{}, air{};
            float phase{}, rise{}, bubble{};
            auto Filter(float sample, bool stream) -> float;
        };
        struct Call
        {
            unsigned wait{}, pulses{}, age{}, duration{};
            Vec3 source{};
            float phase{}, pitch{}, sweep{};
        };
        struct Stereo
        {
            float left{}, right{};
        };

        const Route& m_route;
        unsigned m_noise = 1473321, m_gustTime{};
        float m_gust = .65f, m_target = .65f, m_wind{}, m_gain{};
        Band m_leaves[2]{}, m_water[3]{};
        Call m_calls[4]{{42}, {236}, {13}, {71}};
        Stereo m_pan[7]{};

        auto Random() -> float;
        void Begin(Call& call, bool cricket, Vec3 eye);
    };

    // The route outlives the player. A device is only opened by the first
    // audible frame. The worker joins before its listener or route can expire.
    class Ambience
    {
    public:
        explicit Ambience(const Route& route) : m_route(route) {}
        // Explicit diagnostic. Send a single silent block to the default device.
        [[nodiscard]] static auto CheckOutput() -> bool;
        void Listen(const Frame& frame);
        void Silence();
        [[nodiscard]] auto Started() const -> bool { return m_worker.joinable(); }

    private:
        const Route& m_route;
        NGIN::Sync::Mutex m_mutex;
        Listener m_listener{};
        bool m_attempted{};
        std::jthread m_worker;

        void Play(std::stop_token stop);
    };
}
