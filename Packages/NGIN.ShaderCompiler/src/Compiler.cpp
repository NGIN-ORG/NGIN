#include "Compiler.hpp"

#include <NGIN/Hashing/FNV.hpp>
#include <NGIN/IO/Process.hpp>

#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

namespace NGIN::ShaderCompiler::Driver
{
    auto Read(const fs::path& path) -> std::string
    {
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("cannot open " + path.string());
        return {std::istreambuf_iterator<char>(input), {}};
    }

    auto Run(const std::string& executable, std::vector<std::string> arguments) -> std::string
    {
        NGIN::IO::ProcessOptions options;
        options.executable = NGIN::IO::Path(executable);
        options.arguments = std::move(arguments);
        options.standardOutput.mode = NGIN::IO::ProcessStreamMode::Capture;
        options.standardError.mode = NGIN::IO::ProcessStreamMode::Capture;
        const auto result = NGIN::IO::RunProcess(std::move(options));
        if (!result) throw std::runtime_error("cannot start " + executable + ": " + result.error().message.CStr());
        const auto& process = result.value();
        if (process.exitCode != 0 || process.terminationSignal)
            throw std::runtime_error(executable + " failed (" + std::to_string(process.exitCode) + ")\n" +
                                     process.standardOutput + process.standardError);
        if (!process.standardError.empty()) std::cerr << process.standardError;
        return process.standardOutput;
    }

    auto MakeCompiler(Format format) -> Compiler
    {
        if (format == Format::Glsl && std::string_view(NGIN_SPIRV_CROSS).empty())
            throw std::runtime_error("configure NGIN_SPIRV_CROSS to the spirv-cross executable");
        const bool spirv = format != Format::Dxil;
        const std::string executable = spirv ? NGIN_DXC_SPIRV : NGIN_DXC_DXIL;
        if (executable.empty())
            throw std::runtime_error(spirv ? "configure NGIN_DXC_SPIRV to a DXC with SPIR-V support"
                                            : "configure NGIN_DXC_DXIL to a DXC with DXIL support");
        const auto id = (spirv ? NGIN_DXC_SPIRV_ID : NGIN_DXC_DXIL_ID) + Run(executable, {"--version"});
        return {format, executable, id};
    }

    auto Compile(const Compiler& compiler, const fs::path& input, const Scratch& scratch,
                 std::set<fs::path>& dependencies) -> Variant
    {
        const auto name = input.stem().string();
        const auto stage = input.stem().extension().string();
        const bool mesh = stage == ".ms" || stage == ".as";
        const bool rayQuery = name.ends_with(".ray.cs");
        if (!mesh && stage != ".vs" && stage != ".ps" && stage != ".cs")
            throw std::runtime_error("expected a .vs.hlsl, .ps.hlsl, .cs.hlsl, .ms.hlsl or .as.hlsl stage");
        std::vector<std::string> arguments = {"-E", "main", "-T", stage.substr(1) + (mesh || rayQuery ? "_6_5" : "_6_0"),
                                              "-HV", "2021", "-Zpr", "-O3", "-WX", "-Vi"};
        const bool spirv = compiler.format != Format::Dxil;
        const bool glsl = compiler.format == Format::Glsl;
        if (glsl && rayQuery) throw std::runtime_error("Inline ray queries require a Vulkan or DXIL shader");
        if (glsl) arguments.push_back("-DNGIN_OPENGL=1");
        if (spirv && mesh) arguments.push_back("-fspv-extension=SPV_EXT_mesh_shader");
        if (spirv && rayQuery) arguments.push_back("-fspv-extension=SPV_KHR_ray_query");
        // DXC lowers clip() to OpKill for Vulkan 1.2. The newer demote
        // instruction requires a Vulkan-only GLSL extension in SPIRV-Cross.
        if (spirv)
            arguments.insert(arguments.end(), {"-spirv", glsl ? "-fspv-target-env=vulkan1.2"
                                                              : "-fspv-target-env=vulkan1.3"});

        std::ostringstream identity;
        identity << compiler.id << name;
        for (const auto& option : arguments) identity << '\0' << option;
        identity << '\0' << Read(input);

        arguments.insert(arguments.end(), {"-Fo", scratch.binary.string(), "-Fc", scratch.listing.string(), input.string()});
        const auto log = Run(compiler.executable, std::move(arguments));
        // DXC's -Vi reports actual transitive includes, including conditional paths.
        std::istringstream lines(log);
        std::string line;
        constexpr std::string_view prefix = "; Opening file [";
        while (std::getline(lines, line))
        {
            if (!line.starts_with(prefix)) continue;
            const auto end = line.rfind("], stack top");
            if (end == line.npos) throw std::runtime_error("unrecognized DXC include trace " + line);
            const auto path = fs::canonical(line.substr(prefix.size(), end - prefix.size()));
            dependencies.insert(path);
            identity << '\0' << path.filename().string() << '\0' << Read(path);
        }
        auto code = Read(scratch.binary);
        if (code.size() < 20 || code.size() % 4 != 0 ||
            !code.starts_with(spirv ? "\x03\x02\x23\x07" : "DXBC"))
            throw std::runtime_error("invalid DXC output");
        if (!spirv && code.substr(4, 16) == std::string(16, '\0'))
            throw std::runtime_error("unsigned DXIL, use a Windows SDK DXC with dxil.dll");
        const auto listing = Read(scratch.listing);
        const auto format = spirv ? Format::SpirV : Format::Dxil;
        const auto bindings = Reflect(listing, format);
        const auto outputs = stage == ".ps" ? ColorOutputs(listing, format) : 0u;
        identity << '\0' << code;
        if (glsl)
        {
            // Combined GLSL samplers use the source texture slot. The OpenGL
            // backend binds the pipeline's filter to each occupied unit.
            std::vector<std::string> options{"--version", "460", "--combined-samplers-inherit-bindings"};
            identity << '\0' << NGIN_SPIRV_CROSS_ID;
            for (const auto& option : options) identity << '\0' << option;
            options.push_back(scratch.binary.string());
            code = Run(NGIN_SPIRV_CROSS, std::move(options));
            if (!code.starts_with("#version 460") || code.contains('\0'))
                throw std::runtime_error("invalid SPIRV-Cross output");
            identity << '\0' << code;
        }
        return {name, compiler.format, code, bindings, NGIN::Hashing::FNV1a64(identity.str()), outputs};
    }
}
