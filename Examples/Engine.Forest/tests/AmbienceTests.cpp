#include "../src/Ambience.hpp"
#include "../src/Route.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace Forest;
    using Block = AmbienceMixer::Block;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    struct Power
    {
        double left{}, right{};
        auto Total() const -> double { return left + right; }
    };

    auto Measure(const Route& route, Listener listener, unsigned first, unsigned end) -> Power
    {
        AmbienceMixer mixer(route);
        Block block;
        Power energy;
        for (unsigned i = 0; i < end; ++i)
        {
            mixer.Mix(listener, block);
            if (i < first) continue;
            for (unsigned j = 0; j < block.size(); j += 2)
            {
                energy.left += double(block[j]) * block[j];
                energy.right += double(block[j + 1]) * block[j + 1];
            }
        }
        return energy;
    }

    void Test()
    {
        const Route route("briar.scene.json"), hidden("tint.scene.json");
        Ambience player(route);
        player.Silence();
        Check(!player.Started(), "Muted player opened an audio worker");
        Check(!route.BrookSamples().empty() && hidden.BrookSamples().empty(), "Hidden brook still emits sound");

        // Before the first bird call. Look east from the near bank, then turn around.
        Listener bank{{0, 1, River(0) + 4}, {1, 0, 0}, 1, 0};
        const auto east = Measure(route, bank, 4, 35);
        bank.forward.x = -1;
        const auto west = Measure(route, bank, 4, 35);
        Check(east.left > 3 * east.right && east.left == west.right && east.right == west.left,
              "Turning away from the brook did not reverse the stereo image");
        Check(Measure(hidden, bank, 4, 35).Total() == 0, "Hidden water was audible");
        const auto scene = NGIN::Scene::Parse(R"({"version":1,"objects":[
            {"id":1,"mesh":3900},
            {"id":2,"mesh":3901,"local":[1,0,0,88,0,1,0,0,0,0,1,0]},
            {"id":3,"mesh":3905,"parent":2}]})");
        Check(bool(scene), "Invalid transformed brook fixture");
        const Route moved(NGIN::World::World(*scene).Extract(), scene->landscape);
        auto translated = bank;
        translated.eye.x += 88;
        Check(Measure(moved, bank, 4, 35).Total() == 0 && Measure(moved, translated, 4, 35).Total() == west.Total(),
              "Sound did not follow its parent transform");
        bank.eye.y += 20;
        Check(Measure(route, bank, 4, 35).Total() < .05 * east.Total(), "Water failed to attenuate with altitude");

        Listener wild{{190, Waterline(190) + 1, ChannelZ(190, -117)}, {0, 0, -1}, 1, 0};
        Check(Measure(hidden, wild, 4, 35).Total() > 0, "Wilderness channel is silent");
        Listener clearing{{103, 3, 0}, {0, 0, -1}, 1, 0};
        Check(Measure(route, clearing, 4, 35).Total() == 0, "Water still audible outside the channel");
        Check(Measure(route, clearing, 42, 63).Total() > 0, "No bird calls in daylight");
        clearing.wind = 1;
        Check(Measure(route, clearing, 4, 35).Total() > 0, "Wind control has no effect");
        clearing.wind = 0;
        clearing.sunlight = 0;
        Check(Measure(route, clearing, 4, 35).Total() > 0, "No insects at dusk");

        AmbienceMixer a(route), b(route);
        Block left, right;
        for (unsigned i = 0; i < 1400; ++i)
        {
            wild.wind = 2;
            wild.sunlight = (i / 260) % 2;
            wild.forward = Unit({std::sin(.03f * i), .3f, std::cos(.03f * i)});
            a.Mix(wild, left);
            b.Mix(wild, right);
            Check(left == right, "The same listener sequence did not replay identically");
            Check(std::ranges::all_of(left, [](auto s) { return std::abs(int(s)) < 30000; }), "Mix clipped");
        }
        wild.audible = false;
        a.Mix(wild, left);
        Check(left != Block{}, "Mute cut off the current block without a fade");
        for (int i = 0; i < 4; ++i) a.Mix(wild, left);
        Check(left == Block{}, "Muted ambience leaked samples");
        wild.audible = true;
        a.Mix(wild, left);
        Check(left != Block{}, "Unmute failed");
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc == 2 && std::string_view(argv[1]) == "--silent-device")
        {
            if (!Forest::Ambience::CheckOutput())
            {
                std::cout << "No output device available. Forest playback disabled.\n";
                return 77;
            }
            std::cout << "Submitted 480 silent frames at 48 kHz to the default output\n";
            return 0;
        }
        Check(argc == 1, "Expected no arguments or --silent-device");
        Test();
        std::cout << "Matched 14 seconds of stereo replay and verified water, bird, insect, wind and mute controls\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
