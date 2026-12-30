#pragma once

#include <NGIN/Effects/Program.hpp>
#include <fstream>
#include <stdexcept>

inline auto Read(const char* path) -> std::string
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > std::streamoff(NGIN::Effects::MaxBytes))
        throw std::runtime_error(std::string("Missing, empty or oversized input ") + path);
    std::string result(static_cast<std::size_t>(size), '\0');
    if (!file.seekg(0).read(result.data(), size)) throw std::runtime_error("Effect read failed");
    return result;
}
