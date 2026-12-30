#include "Recipe.hpp"
#include <fstream>
#include <iostream>

namespace
{
    auto Read(const char* path) -> std::string
    {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const auto size = file.tellg();
        if (size <= 0 || size > std::streamoff(Embers::MaxBytes)) throw std::runtime_error("Missing or oversized effect file");
        std::string bytes(std::size_t(size), '\0');
        file.seekg(0);
        if (!file.read(bytes.data(), size)) throw std::runtime_error("Could not read effect");
        return bytes;
    }
}

int main(int argc, char** argv)
try
{
    using namespace Embers;
    if (argc == 4 && std::string_view(argv[1]) == "--cook")
    {
        const auto baked = Cook(Parse(Read(argv[2])));
        (void)Load(baked);
        std::ofstream output(argv[3], std::ios::binary | std::ios::noreplace);
        if (!output) throw std::runtime_error("Use an unused output path");
        output << baked;
        output.close();
        if (!output) throw std::runtime_error("Cannot write cooked effect");
        return 0;
    }
    if (argc != 2) throw std::runtime_error("Use EffectPlayer cooked.json or EffectPlayer --cook source.json output.json");
    const auto p = Load(Read(argv[1]));
    std::cout << "{\"snapshots\":[";
    for (const int tick : {0, 60, 240}) std::cout << (tick ? "," : "") << Replay(p, tick).Snapshot();
    std::cout << "]}\n";
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
