#include <NGIN/Effects/Compiler.hpp>
#include "Read.hpp"
#include <filesystem>
#include <iostream>

int main(int argc, char** argv)
{
    using namespace NGIN::Effects;
    try
    {
        if (argc != 4 || std::string_view(argv[1]) != "--cook")
            throw std::runtime_error("Usage: EffectCook --cook effect.json program.fx");
        const auto bytes = Cook(ParseSource(Read(argv[2])));
        (void)LoadProgram(bytes);
        const std::filesystem::path destination(argv[3]);
        if (std::filesystem::exists(destination) && std::filesystem::equivalent(argv[2], destination))
            throw std::runtime_error("Refusing to overwrite source");
        auto temporary = destination;
        temporary += ".writing";
        std::ofstream file(temporary, std::ios::binary | std::ios::noreplace);
        if (!file) throw std::runtime_error("Cannot create output temporary file");
        try
        {
            file.write(bytes.data(), bytes.size());
            file.close();
            if (!file) throw std::runtime_error("Effect write failed");
            std::filesystem::rename(temporary, destination);
        }
        catch (...)
        {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw;
        }
        std::cout << bytes.size() << " bytes " << destination << '\n';
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
