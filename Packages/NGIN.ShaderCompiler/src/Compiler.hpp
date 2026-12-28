#pragma once

#include "Reflection.hpp"
#include <chrono>
#include <filesystem>
#include <set>
#include <stdexcept>

namespace NGIN::ShaderCompiler::Driver
{
    namespace fs = std::filesystem;

    struct Variant
    {
        std::string name;
        Format format;
        std::string code;
        Resources bindings;
        std::uint64_t fingerprint;
        std::uint32_t colorOutputs;
    };

    struct Compiler
    {
        Format format;
        std::string executable;
        std::string id;
    };

    struct Scratch
    {
        // Keep temporary artifacts on the destination volume for atomic publication.
        // Never truncate or remove an unrelated file next to the generated source.
        explicit Scratch(const fs::path& output)
            : directory(output.parent_path() / (".ngin-shader-" +
                        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
        {
            if (!fs::create_directory(directory))
                throw std::runtime_error("could not reserve shader scratch directory " + directory.string());
        }

        fs::path directory;
        fs::path binary = directory / "bytecode";
        fs::path listing = directory / "listing";
        fs::path pending = directory / "bundle";

        ~Scratch()
        {
            std::error_code error;
            fs::remove(binary, error);
            fs::remove(listing, error);
            fs::remove(pending, error);
            fs::remove(directory, error);
        }
    };

    auto Read(const fs::path& path) -> std::string;
    auto MakeCompiler(Format format) -> Compiler;
    auto Compile(const Compiler& compiler, const fs::path& input, const Scratch& scratch,
                 std::set<fs::path>& dependencies) -> Variant;
}
