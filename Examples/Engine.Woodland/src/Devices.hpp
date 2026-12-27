#pragma once

#include "Game.hpp"

#include <NGIN/Platform/Input.hpp>
#include <chrono>

namespace Moss
{
    // The game consumes actions. This desktop adapter translates a pad
    // into the same logical keys, independently of the replay and tests.
    class Pad
    {
    public:
        Pad() = default;
        Pad(const Pad&) = delete;
        auto operator=(const Pad&) -> Pad& = delete;
        ~Pad();
        auto Poll(bool focused) -> const Platform::InputFrame&;

    private:
        Platform::InputFrame m_frame;
        std::chrono::steady_clock::time_point m_probe{};
#ifdef __linux__
        int m_fd{-1};
#endif
    };

    void Sound(Cue cue);
}
