#include <NGIN/Effects/Runtime.hpp>
#include "Read.hpp"
#include <iostream>

int main(int argc, char** argv)
{
    using namespace NGIN::Effects;
    try
    {
        if (argc != 2 && argc != 3) throw std::runtime_error("Usage: EffectReplay program.fx [tick]");
        const auto program = LoadProgram(Read(argv[1]));
        auto ticks = program.duration;
        if (argc == 3)
        {
            const std::string_view text(argv[2]);
            const auto end = text.data() + text.size();
            const auto [last, ec] = std::from_chars(text.data(), end, ticks);
            if (last != end || ec != std::errc{} || ticks > program.duration)
                throw std::runtime_error("Invalid effect tick");
        }
        Instance player(program);
        player.Seek(ticks);
        const auto& frame = player.State();
        std::cout << "{\"tick\":" << frame.tick << ",\"rejectedEvents\":" << frame.rejectedEvents << ",\"emitters\":[";
        for (std::size_t i = 0; i < frame.emitters.size(); ++i)
        {
            const auto& e = frame.emitters[i];
            if (i) std::cout << ',';
            std::cout << "{\"id\":\"" << program.emitters[i].id << "\",\"alive\":" << e.particles.size()
                      << ",\"requested\":" << e.requested << ",\"rejected\":" << e.rejected
                      << ",\"retired\":" << e.retired << '}';
        }
        std::cout << "]}\n";
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
