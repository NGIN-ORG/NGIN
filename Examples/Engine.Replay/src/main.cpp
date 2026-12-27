#include <NGIN/Core/Core.hpp>
#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <NGIN/World/World.hpp>

#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace
{
    using namespace NGIN;
    constexpr UInt64 TickCount = 600;
    constexpr UInt64 GroveRoot = 1;
    constexpr F64 Speed = 3.0;

    struct Input
    {
        UInt64 tick;
        int x, z;
    };

    auto Read(const char* path) -> Text::String
    {
        IO::LocalFileSystem files;
        auto text = IO::ReadAllText(files, IO::Path(path));
        if (!text) throw std::runtime_error(std::string(path) + ": " + text.error().message.CStr());
        return std::move(*text);
    }

    auto Recording() -> Containers::Vector<Input>
    {
        const auto text = Read("content/route.txt");
        std::istringstream lines(std::string(text.Data(), text.Size()));
        Containers::Vector<Input> result;
        for (std::string line; std::getline(lines, line);)
        {
            std::istringstream fields(line);
            Input input{};
            char extra;
            if (!(fields >> input.tick >> input.x >> input.z) || fields >> extra ||
                input.tick >= TickCount || input.x < -1 || input.x > 1 || input.z < -1 || input.z > 1 ||
                (result.Size() && input.tick <= result[result.Size() - 1].tick))
                throw std::runtime_error("Invalid route.txt line " + std::to_string(result.Size() + 1));
            result.PushBack(input);
        }
        if (result.Size() == 0) throw std::runtime_error("Empty route.txt");
        return result;
    }

    void VerifyReplay(Core::IApplicationHost& host)
    {
        const auto bytes = Read("content/grove.scene.json");
        const auto scene = Scene::Parse({bytes.Data(), bytes.Size()});
        if (!scene) throw std::runtime_error(scene.error().CStr());
        const auto inputs = Recording();
        World::World live(*scene), replay(*scene);
        const auto initial = live.Extract();
        if (!initial.objects.Size()) throw std::runtime_error("Grove has no mesh instances");

        UIntSize next{};
        bool moved{};
        for (UInt64 tick = 0; tick < TickCount; ++tick)
        {
            if (host.IsStopRequested()) throw std::runtime_error("Replay interrupted");
            if (auto result = host.Tick(); !result) throw std::runtime_error(result.error().message);
            if (next < inputs.Size() && inputs[next].tick == tick)
            {
                const auto input = inputs[next++];
                const Math::Vector3D velocity{input.x * Speed, 0, input.z * Speed};
                if (!live.SetVelocity(GroveRoot, velocity) || !replay.SetVelocity(GroveRoot, velocity))
                    throw std::runtime_error("Missing grove root");
            }
            live.Advance(World::World::FixedSeconds);
            replay.Step();
            const auto frame = live.Extract();
            if (frame.tick != tick + 1 || frame != replay.Extract())
                throw std::runtime_error("Replay diverged at tick " + std::to_string(tick + 1));
            moved |= frame.objects[0].current != initial.objects[0].current;
        }
        if (!moved) throw std::runtime_error("Recorded movement did not reach the grove");
        std::cout << "Matched " << live.Tick() << " ticks in two worlds with "
                  << initial.objects.Size() << " mesh instances each\n";
    }

    class ReplayLoop final : public Core::IHostRunLoop
    {
    public:
        auto Run(Core::IApplicationHost& host) noexcept -> Core::CoreResult<void> override
        {
            if (auto started = host.Start(); !started) return started;
            try
            {
                VerifyReplay(host);
            }
            catch (const std::exception& error)
            {
                host.RequestStop("Replay failed");
                if (auto shutdown = host.Shutdown(); !shutdown) return shutdown;
                return Utilities::Unexpected<Core::KernelError>(Core::MakeKernelError(
                    Core::KernelErrorCode::InvalidState, "Replay", {}, error.what()));
            }
            host.RequestStop("Replay complete");
            return host.Shutdown();
        }

        void Wake() noexcept override {} // No blocking waits in the headless loop.
    };
}

int main(int argc, char** argv)
{
    auto builder = NGIN::Core::CreateApplicationBuilder(argc, argv);
    builder->SetApplicationName("Engine.Replay")
        .AddDefaultServices()
        .UseRunLoop(std::make_shared<ReplayLoop>());
    auto host = builder->Build();
    if (!host)
    {
        std::cerr << host.error().message << '\n';
        return 1;
    }
    if (auto result = (*host)->Run(); !result)
    {
        std::cerr << result.error().message << '\n';
        return 2;
    }
    return 0;
}
