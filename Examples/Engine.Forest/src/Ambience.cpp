#include "Ambience.hpp"
#include "Route.hpp"

#include <NGIN/Execution/ThisThread.hpp>
#include <NGIN/Sync/LockGuard.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#pragma comment(lib, "ole32.lib")
#elif defined(__linux__)
#include <NGIN/IO/DynamicLibrary.hpp>
#include <bit>
#include <cerrno>
#include <cstdarg>
#endif

namespace Forest
{
    namespace
    {
        constexpr float Tau = 6.28318530718f;
    }

    auto AmbienceMixer::Random() -> float
    {
        m_noise ^= m_noise << 13;
        m_noise ^= m_noise >> 17;
        m_noise ^= m_noise << 5;
        return float(m_noise >> 8) / 16777216.f;
    }

    auto AmbienceMixer::Band::Filter(float sample, bool stream) -> float
    {
        // Difference bands remove DC. Running water has much more upper
        // midrange than the wind, which only rustles at the tips.
        bass += (sample - bass) * (stream ? .018f : .003f);
        body += (sample - body) * (stream ? .14f : .024f);
        air += (sample - air) * (stream ? .51f : .22f);
        if (!stream) return (body - bass) * .54f + (air - body) * .037f;
        auto value = (body - bass) * .25f + (air - body) * .09f;
        // Rare pressure peaks excite short rising bubble resonances in
        // each reach. End each decay before denormals become significant.
        if (sample > .99972f && bubble <= .0001f)
        {
            phase = 0;
            rise = Tau * (450 + 6200000 * (sample - .99972f)) / Rate;
            bubble = .057f;
        }
        if (bubble > .0001f)
        {
            value += std::sin(phase) * bubble;
            phase += rise;
            rise *= 1.00013f;
            bubble *= .996f;
        }
        return value;
    }

    void AmbienceMixer::Begin(Call& call, bool cricket, Vec3 eye)
    {
        if (!call.pulses)
        {
            // A whole burst comes from one world point even if the player turns or flies away.
            const float angle = Random() * Tau, radius = (cricket ? 4.f : 7.f) + 10 * Random();
            const float x = eye.x + std::cos(angle) * radius, z = eye.z + std::sin(angle) * radius;
            const float y = Height(x, z, m_route.Landscape());
            call.source = {x, y + (cricket ? .25f : 5 + 6 * Random()), z};
            call.pulses = (cricket ? 4 : 1) + unsigned(3 * Random());
            call.pitch = cricket ? 3850 + 1000 * Random() : 1750 + 1350 * Random();
        }
        call.age = 0;
        call.duration = cricket ? 3 : 8 + unsigned(13 * Random());
        call.sweep = cricket ? 55.f : 1700 * Random() - 1150;
        call.phase = 0;
    }

    void AmbienceMixer::Mix(Listener listener, Block& output)
    {
        const auto gain = std::clamp(listener.audible ? 1.f : 0.f, m_gain - .25f, m_gain + .25f);
        if (!gain && !m_gain)
        {
            output.fill(0);
            return;
        }
        const Vec3 lateral = Unit(Cross(listener.forward, {0, 1, 0}));
        Stereo pan[7]{};
        const auto place = [&](unsigned i, Vec3 source, float level, float spread) {
            const auto v = source - listener.eye;
            const auto d2 = v.x * v.x + v.y * v.y + v.z * v.z;
            if (!(d2 < 900.f)) return;
            const auto balance = (lateral.x * v.x + lateral.z * v.z) / std::sqrt(4 + d2);
            const auto amplitude = level * (1 - d2 / 900.f) / (1 + d2 / (spread * spread));
            // Contributions to a bus combine by energy. Multiple nearby
            // samples represent the width of one continuous source.
            pan[i].left += amplitude * amplitude * (1 - balance);
            pan[i].right += amplitude * amplitude * (1 + balance);
        };
        unsigned tap = 0;
        for (auto point : m_route.BrookSamples())
            place(tap++ % 3, point, .78f, 6);
        for (int i = -1; i <= 1; ++i)
        {
            const auto x = listener.eye.x + 5 * i;
            place(i + 1, {x, Waterline(x), ChannelZ(x, listener.eye.z)}, .78f, 6);
        }

        for (unsigned i = 0; i < 4; ++i)
        {
            auto& call = m_calls[i];
            if (call.wait) continue;
            const bool cricket = i >= 2;
            if (!call.age) Begin(call, cricket, listener.eye);
            const auto level = cricket ? .024f * (1 - listener.sunlight) : .064f * listener.sunlight;
            place(i + 3, call.source, level, 16);
        }
        for (auto& side : pan)
        {
            side.left = std::sqrt(std::min(side.left, 1.6f));
            side.right = std::sqrt(std::min(side.right, 1.6f));
        }

        if (!m_gustTime)
        {
            m_target = .36f + .86f * Random();
            m_gustTime = 28 + unsigned(175 * Random());
        }
        --m_gustTime;
        m_gust += .019f * (m_target - m_gust);
        const auto wind = m_wind + .08f * (m_gust * std::clamp(listener.wind, 0.f, 2.f) - m_wind);
        const auto sample = [](float value) { return std::int16_t(32767 * value / (1 + std::abs(value))); };
        for (unsigned n = 0; n < Frames; ++n)
        {
            const auto t = float(n + 1) / Frames;
            const auto air = std::lerp(m_wind, wind, t);
            float left = m_leaves[0].Filter(2 * Random() - 1, false) * air;
            float right = m_leaves[1].Filter(2 * Random() - 1, false) * air;
            const auto add = [&](unsigned i, float value) {
                left += value * std::lerp(m_pan[i].left, pan[i].left, t);
                right += value * std::lerp(m_pan[i].right, pan[i].right, t);
            };
            for (unsigned i = 0; i < 3; ++i)
                add(i, m_water[i].Filter(2 * Random() - 1, true));

            for (unsigned i = 0; i < 4; ++i)
            {
                auto& call = m_calls[i];
                if (call.wait) continue;
                const float u = (call.age + t) / call.duration;
                const float arc = 4 * u * (1 - u);
                const auto pitch = call.pitch + u * call.sweep + (i >= 2 ? 0.f : 450 * arc + 52 * std::sin(34 * u));
                call.phase += pitch / Rate;
                if (call.phase >= 1) call.phase -= 1;
                add(i + 3, arc * arc * std::sin(Tau * call.phase));
            }
            const auto volume = std::lerp(m_gain, gain, t);
            output[n * 2] = sample(left * volume);
            output[n * 2 + 1] = sample(right * volume);
        }
        for (unsigned i = 0; i < 4; ++i)
        {
            auto& call = m_calls[i];
            if (call.wait) --call.wait;
            else if (++call.age == call.duration)
            {
                call.age = 0;
                if (--call.pulses) call.wait = i >= 2 ? 2 : 5 + unsigned(14 * Random());
                else call.wait = i >= 2 ? 26 + unsigned(94 * Random()) : 310 + unsigned(720 * Random());
            }
        }
        m_gain = gain;
        m_wind = wind;
        std::copy_n(pan, 7, m_pan);
    }

    namespace
    {
        using Block = AmbienceMixer::Block;
        constexpr auto Frames = AmbienceMixer::Frames;
        constexpr auto Rate = AmbienceMixer::Rate;
        namespace Worker = NGIN::Execution::ThisThread;

        // Only the audio worker touches the device. Never wait for a full
        // buffer on the render thread, or hold the listener lock during I/O.
#ifdef _WIN32
        template<class T>
        using Com = Microsoft::WRL::ComPtr<T>;

        struct Apartment
        {
            HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
        };

        class Output
        {
        public:
            auto Open() -> bool
            {
                Com<IMMDeviceEnumerator> enumerator;
                Com<IMMDevice> speakers;
                const WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, Rate, Rate * 4, 4, 16, 0};
                const auto flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                return SUCCEEDED(m_com.status) &&
                       SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                                  IID_PPV_ARGS(&enumerator))) &&
                       SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &speakers)) &&
                       SUCCEEDED(speakers->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                                   reinterpret_cast<void**>(m_client.GetAddressOf()))) &&
                       SUCCEEDED(m_client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 600000, 0, &format, nullptr)) &&
                       SUCCEEDED(m_client->GetBufferSize(&m_capacity)) && m_capacity >= Frames &&
                       SUCCEEDED(m_client->GetService(IID_PPV_ARGS(&m_render)));
            }

            auto Write(const Block& block, std::stop_token stop) -> bool
            {
                while (!stop.stop_requested())
                {
                    UINT32 used{};
                    if (FAILED(m_client->GetCurrentPadding(&used))) return false;
                    if (used + Frames > m_capacity)
                    {
                        Worker::SleepFor(NGIN::Units::Milliseconds(3));
                        continue;
                    }
                    BYTE* data{};
                    if (FAILED(m_render->GetBuffer(Frames, &data))) return false;
                    std::memcpy(data, block.data(), block.size() * sizeof(block[0]));
                    if (FAILED(m_render->ReleaseBuffer(Frames, 0))) return false;
                    if (!m_running) m_running = SUCCEEDED(m_client->Start());
                    return m_running;
                }
                return false;
            }

            ~Output() { if (m_running) m_client->Stop(); }

        private:
            Apartment m_com;
            Com<IAudioClient> m_client;
            Com<IAudioRenderClient> m_render;
            UINT32 m_capacity{};
            bool m_running{};
        };
#elif defined(__linux__)
        // The small non-blocking PCM subset of the ALSA 2 ABI is optional.
        // Resolve all functions before opening a stream. No SDK is required.
        class Output
        {
            struct Pcm;
            using WriteFrames = long (*)(Pcm*, const void*, unsigned long);
            using OpenDevice = int (*)(Pcm**, const char*, int, int);
            using SetParams = int (*)(Pcm*, int, int, unsigned, unsigned, int, unsigned);
            using Control = int (*)(Pcm*);
            using Error = void (*)(const char*, int, const char*, int, const char*, std::va_list);
            using Log = void (*)(int, int, const char*, int, const char*, int, const char*, std::va_list);
            NGIN::IO::DynamicLibrary m_alsa{std::string_view{"libasound.so.2"}};
            WriteFrames m_write = m_alsa.Resolve<WriteFrames>("snd_pcm_writei");
            Control m_prepare = m_alsa.Resolve<Control>("snd_pcm_prepare");
            Control m_close = m_alsa.Resolve<Control>("snd_pcm_close");
            static void Ignore(const char*, int, const char*, int, const char*, std::va_list) {}
            Log (*m_setLog)(Log){};
            Error (*m_setError)(Error){};
            Log m_log{};
            Error m_error{};
            Pcm* m_device{};

        public:
            auto Open() -> bool
            {
                constexpr int playback = 0, nonBlocking = 1, interleaved = 3;
                constexpr int signed16 = std::endian::native == std::endian::little ? 2 : 3;
                const auto open = m_alsa.Resolve<OpenDevice>("snd_pcm_open");
                const auto configure = m_alsa.Resolve<SetParams>("snd_pcm_set_params");
                // A missing default device is routine on headless systems.
                // Keep ALSA diagnostics local to this worker, even on 1.2.15+.
                m_setLog = m_alsa.TryResolve<decltype(m_setLog)>("snd_lib_log_set_local").value_or(nullptr);
                if (m_setLog)
                    m_log = m_setLog([](int, int, const char*, int, const char*, int, const char*, std::va_list) {});
                else
                {
                    m_setError = m_alsa.TryResolve<decltype(m_setError)>("snd_lib_error_set_local").value_or(nullptr);
                    if (m_setError) m_error = m_setError(Ignore);
                }
                Pcm* pcm{};
                if (open(&pcm, "default", playback, nonBlocking) < 0) return false;
                m_device = pcm;
                return configure(pcm, signed16, interleaved, 2, Rate, 1, 60000) >= 0;
            }

            auto Write(const Block& block, std::stop_token stop) -> bool
            {
                unsigned done = 0;
                unsigned retries = 0;
                while (done != Frames && !stop.stop_requested() && retries++ < 200)
                {
                    const auto n = m_write(m_device, block.data() + 2 * done, Frames - done);
                    if (n > 0) done += unsigned(n);
                    else if (n == -EAGAIN || !n) Worker::SleepFor(NGIN::Units::Milliseconds(3));
                    else if (n == -EPIPE && m_prepare(m_device) == 0) continue;
                    else if (n != -EINTR) return false;
                }
                return done == Frames;
            }

            ~Output()
            {
                if (m_device) m_close(m_device);
                if (m_setError) m_setError(m_error);
                if (m_setLog) m_setLog(m_log);
            }
        };
#else
        struct Output
        {
            auto Open() -> bool { return false; }
            auto Write(const Block&, std::stop_token) -> bool { return false; }
        };
#endif
    }

    auto Ambience::CheckOutput() -> bool
    {
        try
        {
            Output output;
            return output.Open() && output.Write(Block{}, {});
        }
        catch (const std::exception&) { return false; }
    }

    void Ambience::Listen(const Frame& frame)
    {
        {
            NGIN::Sync::LockGuard guard(m_mutex);
            m_listener = {frame.eye, frame.forward, frame.sunlight, frame.wind};
        }
        if (m_attempted) return;
        m_attempted = true;
        try
        {
            m_worker = std::jthread([this](std::stop_token stop) {
                try { Play(stop); }
                catch (const std::exception&) {} // Optional device or system library unavailable.
            });
        }
        catch (const std::exception&) {} // No worker available. The forest remains playable.
    }

    void Ambience::Silence()
    {
        NGIN::Sync::LockGuard guard(m_mutex);
        m_listener.audible = false;
    }

    void Ambience::Play(std::stop_token stop)
    {
        (void)Worker::SetName("Briar ambience");
        Output output;
        if (!output.Open()) return;
        AmbienceMixer mixer(m_route);
        Block block;
        auto limit = NGIN::Time::MonotonicClock::Now().ToNanoseconds();
        while (!stop.stop_requested())
        {
            Listener listener;
            {
                NGIN::Sync::LockGuard guard(m_mutex);
                listener = m_listener;
            }
            mixer.Mix(listener, block);
            if (!output.Write(block, stop)) return;
            // Keep at most five blocks ahead even on devices such as
            // ALSA null sinks which acknowledge every write immediately.
            limit = std::max(limit, NGIN::Time::MonotonicClock::Now().ToNanoseconds()) + 10000000;
            if (limit > 50000000) Worker::SleepUntil(NGIN::Time::TimePoint::FromNanoseconds(limit - 50000000));
        }
    }
}
