#include "Devices.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <Xinput.h>
#pragma comment(lib, "xinput.lib")
#pragma comment(lib, "winmm.lib")
#elif defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <linux/joystick.h>
#include <unistd.h>
#endif

namespace Moss
{
    Pad::~Pad()
    {
#ifdef __linux__
        if (m_fd >= 0) close(m_fd);
#endif
    }

    auto Pad::Poll(bool focused) -> const Platform::InputFrame&
    {
        using K = Platform::Key;
        const auto now = std::chrono::steady_clock::now();
        m_frame.BeginFrame();
        if (!focused || now < m_probe)
        {
            m_frame.LoseFocus();
            return m_frame;
        }
#ifdef _WIN32
        XINPUT_STATE state{};
        if (XInputGetState(0, &state) == ERROR_SUCCESS)
        {
            const auto& pad = state.Gamepad;
            const auto held = [&](WORD key) { return bool(pad.wButtons & key); };
            m_frame.Set(K::Left, held(XINPUT_GAMEPAD_DPAD_LEFT) || pad.sThumbLX < -12000);
            m_frame.Set(K::Right, held(XINPUT_GAMEPAD_DPAD_RIGHT) || pad.sThumbLX > 12000);
            m_frame.Set(K::Up, held(XINPUT_GAMEPAD_DPAD_UP) || pad.sThumbLY > 12000);
            m_frame.Set(K::Down, held(XINPUT_GAMEPAD_DPAD_DOWN) || pad.sThumbLY < -12000);
            m_frame.Set(K::Space, held(XINPUT_GAMEPAD_A));
            m_frame.Set(K::Delete, held(XINPUT_GAMEPAD_B));
            m_frame.Set(K::F5, held(XINPUT_GAMEPAD_X));
            m_frame.Set(K::R, held(XINPUT_GAMEPAD_Y));
            m_frame.Set(K::Q, held(XINPUT_GAMEPAD_LEFT_SHOULDER));
            m_frame.Set(K::E, held(XINPUT_GAMEPAD_RIGHT_SHOULDER));
            m_frame.Set(K::Tab, held(XINPUT_GAMEPAD_BACK));
            m_frame.Set(K::P, held(XINPUT_GAMEPAD_START));
            m_frame.Set(K::F, held(XINPUT_GAMEPAD_RIGHT_THUMB));
            m_frame.Set(K::Z, pad.bLeftTrigger > 80);
            m_frame.Set(K::Y, pad.bRightTrigger > 80);
            return m_frame;
        }
#elif defined(__linux__)
        if (m_fd < 0) m_fd = open("/dev/input/js0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (m_fd >= 0)
        {
            // Standard Xbox-style joydev layout. Unknown buttons are ignored.
            constexpr K buttons[]{K::Space, K::Delete, K::F5, K::R, K::Q, K::E, K::Tab, K::P, K::Unbound, K::Unbound, K::F};
            js_event event{};
            while (read(m_fd, &event, sizeof(event)) == sizeof(event))
            {
                if (event.type & JS_EVENT_BUTTON)
                {
                    if (event.number < std::size(buttons)) m_frame.Set(buttons[event.number], event.value);
                    continue;
                }
                const auto axis = [&](K low, K high) {
                    m_frame.Set(low, event.value < -12000);
                    m_frame.Set(high, event.value > 12000);
                };
                if (event.number == 0 || event.number == 6) axis(K::Left, K::Right);
                if (event.number == 1 || event.number == 7) axis(K::Up, K::Down);
                if (event.number == 2) m_frame.Set(K::Z, event.value > 4000);
                if (event.number == 5) m_frame.Set(K::Y, event.value > 4000);
            }
            if (errno == EAGAIN) return m_frame;
            close(m_fd);
            m_fd = -1;
        }
#endif
        m_probe = now + std::chrono::seconds(2);
        m_frame.LoseFocus();
        return m_frame;
    }

    void Sound(Cue cue)
    {
#ifdef _WIN32
        // Short original effects. Static storage outlives asynchronous playback.
        // No audio device is opened by replay, capture or verification.
        constexpr int rate = 22050, n = 6615;
        using Wave = std::array<unsigned char, 44 + n + 1>;
        static const auto waves = [] {
            std::array<Wave, 8> clips{};
            constexpr double hz[]{0, 130, 345, 160, 1040, 610, 230, 840};
            for (unsigned i = 1; i < clips.size(); ++i)
            {
                auto& w = clips[i];
                const auto word = [&](int pos, unsigned value) { std::memcpy(w.data() + pos, &value, 4); };
                std::memcpy(w.data(), "RIFF", 4);
                word(4, w.size() - 8);
                std::memcpy(w.data() + 8, "WAVEfmt ", 8);
                word(16, 16); word(20, 0x00010001); word(24, rate); word(28, rate); word(32, 0x00080001);
                std::memcpy(w.data() + 36, "data", 4);
                word(40, n);
                for (int j = 0; j < n; ++j)
                {
                    const double t = double(j) / rate;
                    const double envelope = std::min(t * 400, 1.) * std::exp(-t * (i == 1 ? 80 : i == 7 ? 10 : 24));
                    const double sweep = i == 2 ? 1100 : i == 6 ? -360 : 35;
                    double a = std::sin(6.2831853 * (hz[i] + t * sweep) * t);
                    if (i == 1 || i == 3 || i == 6)
                        a *= int((unsigned(j) * 2654435761u) >> 24) / 128. - 1.;
                    w[j + 44] = static_cast<unsigned char>(128 + 32 * envelope * a);
                }
            }
            return clips;
        }();
        if (cue != Cue::None)
            PlaySoundA(reinterpret_cast<const char*>(waves[unsigned(cue)].data()), nullptr,
                       SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
#else
        (void)cue;
#endif
    }
}
