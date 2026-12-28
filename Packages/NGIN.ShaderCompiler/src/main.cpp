#include "Reflection.hpp"

#include <NGIN/Hashing/FNV.hpp>
#include <NGIN/IO/Process.hpp>
#include <NGIN/Serialization/XML/XmlParser.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    using namespace NGIN::ShaderCompiler;

    struct Request
    {
        fs::path output;
        fs::path depfile;
        std::vector<fs::path> inputs;
#ifdef _WIN32
        std::string target{"both"};
#else
        std::string target{"spirv"};
#endif
        std::string bundle{"Shaders"};
        bool context{};
    };

    auto Read(const fs::path& path) -> std::string
    {
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("cannot open " + path.string());
        return {std::istreambuf_iterator<char>(input), {}};
    }

    auto Write(const fs::path& path, std::string_view contents) -> void
    {
        std::ofstream output;
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output.open(path, std::ios::binary);
        output << contents;
        output.close();
    }

    auto ReadContext(const fs::path& path) -> Request
    {
        namespace XML = NGIN::Serialization::XML;
        const auto document = XML::Parser::Parse(Read(path));
        if (!document) throw std::runtime_error("invalid XML generator context " + path.string());
        const auto root = document.value().Root();
        if (root.Name() != "GeneratorContext" || !root.Attribute("Version") ||
            root.Attribute("Version")->Value() != "1" || !root.FirstChild("Sources") || !root.FirstChild("Outputs"))
            throw std::runtime_error("expected version 1 GeneratorContext with Sources and Outputs");
        Request request;
        request.context = true;
        const auto os = root.Attribute("OperatingSystem");
        if (os && !os->Value().empty())
            request.target = os->Value() == "windows" ? "both" : "spirv";
        if (const auto options = root.FirstChild("Options"))
        {
            for (const auto option : options->Children("Option"))
            {
                const auto name = option.Attribute("Name");
                if (!name || name->Value() != "OpenGL") continue;
                const auto value = option.Attribute("Value");
                if (!value || (value->Value() != "true" && value->Value() != "false"))
                    throw std::runtime_error("OpenGL expects true or false");
                if (os && os->Value() == "linux" && value->Value() == "true")
                    request.target = "spirv-glsl";
            }
        }
        for (const auto file : root.FirstChild("Sources")->Children("File"))
        {
            if (!file.Attribute("Path")) throw std::runtime_error("missing input Path");
            request.inputs.emplace_back(file.Attribute("Path")->Value());
        }
        for (const auto output : root.FirstChild("Outputs")->Children("Generated"))
        {
            if (!request.output.empty() || !output.Attribute("Path") || !output.Attribute("Role") ||
                output.Attribute("Role")->Value() != "Source")
                throw std::runtime_error("CompileShaders requires a single generated C++ source");
            request.output = output.Attribute("Path")->Value();
        }
        return request;
    }

    auto Parse(int argc, char** argv) -> Request
    {
        if (argc == 3 && std::string_view(argv[1]) == "--context") return ReadContext(argv[2]);
        Request request;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view arg = argv[i];
            if (arg == "--output" && i + 1 < argc) request.output = argv[++i];
            else if (arg == "--depfile" && i + 1 < argc) request.depfile = argv[++i];
            else if (arg == "--bundle" && i + 1 < argc) request.bundle = argv[++i];
            else if (arg == "--target" && i + 1 < argc) request.target = argv[++i];
            else if (arg.starts_with('-')) throw std::runtime_error("invalid argument " + std::string(arg));
            else request.inputs.emplace_back(arg);
        }
        return request;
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

    auto Compile(const Compiler& compiler, const fs::path& input, const Scratch& scratch,
                 std::set<fs::path>& dependencies) -> Variant
    {
        const auto name = input.stem().string();
        const auto stage = input.stem().extension().string();
        const bool mesh = stage == ".ms" || stage == ".as";
        if (!mesh && stage != ".vs" && stage != ".ps" && stage != ".cs")
            throw std::runtime_error("expected a .vs.hlsl, .ps.hlsl, .cs.hlsl, .ms.hlsl or .as.hlsl stage");
        std::vector<std::string> arguments = {"-E", "main", "-T", stage.substr(1) + (mesh ? "_6_5" : "_6_0"),
                                              "-HV", "2021", "-Zpr", "-O3", "-WX", "-Vi"};
        const bool spirv = compiler.format != Format::Dxil;
        const bool glsl = compiler.format == Format::Glsl;
        if (glsl) arguments.push_back("-DNGIN_OPENGL=1");
        if (spirv && mesh) arguments.push_back("-fspv-extension=SPV_EXT_mesh_shader");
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

    auto Emit(const std::vector<Variant>& variants, std::string_view bundle) -> std::string
    {
        std::ostringstream out;
        out << "// Generated by ngin-shader-compiler.\n#include <NGIN/ShaderCompiler/Bundle.hpp>\n\n"
               "namespace NGIN::ShaderCompiler\n{\nnamespace\n{\n";
        constexpr const char* formats[] = {"SpirV", "Dxil", "Glsl"};
        constexpr const char* kinds[] = {"ConstantBuffer", "ShaderResource", "UnorderedAccess", "Sampler"};
        for (std::size_t n = 0; n < variants.size(); ++n)
        {
            const auto& shader = variants[n];
            out << "alignas(4) constexpr unsigned char code" << n << "[] = {";
            std::size_t column{};
            for (const unsigned char byte : shader.code)
            {
                if (column++ % 24 == 0) out << "\n    ";
                out << static_cast<unsigned>(byte) << ',';
            }
            out << "\n};\n";
            if (shader.bindings.empty()) continue;
            out << "constexpr Binding resources" << n << "[] = {\n";
            for (const auto& [name, resource] : shader.bindings)
            {
                out << "    {" << std::quoted(name) << ", BindingKind::" << kinds[static_cast<int>(resource.kind)]
                    << ", " << resource.slot << ", " << resource.space
                    << ", " << resource.count << ", " << resource.stride
                    << (resource.texture2D ? ", true" : ", false");
                if (resource.storageFloats) out << ", " << resource.storageFloats;
                out << "},\n";
            }
            out << "};\n";
        }
        out << "}\nauto " << bundle << "() noexcept -> std::span<const Shader>\n{\n    static const Shader bundle[] = {\n";
        for (std::size_t n = 0; n < variants.size(); ++n)
        {
            const auto& shader = variants[n];
            out << "        {" << std::quoted(shader.name) << ", Format::"
                << formats[static_cast<int>(shader.format)]
                << ", std::as_bytes(std::span(code" << n << ")), "
                << (shader.bindings.empty() ? "{}" : "resources" + std::to_string(n))
                << ", " << shader.fingerprint << "ULL, " << shader.colorOutputs << "},\n";
        }
        out << "    };\n    return bundle;\n}\n}\n";
        return out.str();
    }

    auto EscapeDependency(const fs::path& path) -> std::string
    {
        std::string result;
        for (const char c : path.generic_string())
        {
            if (c == ' ' || c == '#') result += '\\';
            if (c == '$') result += '$';
            result += c;
        }
        return result;
    }

    auto Generate(const Request& request) -> void
    {
        if (request.output.empty() || request.inputs.empty())
            throw std::runtime_error("usage: ngin-shader-compiler --context file.xml | --output file.cpp "
                                     "[--target spirv|dxil|both|spirv-glsl] [--depfile file.d] stage.hlsl ...");
        if (request.bundle.empty() || request.bundle.front() < 'A' || request.bundle.front() > 'Z' ||
            request.bundle.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
                != request.bundle.npos)
            throw std::runtime_error("expected a PascalCase shader bundle identifier");
        const auto output = fs::absolute(request.output);
        fs::create_directories(output.parent_path());
        const auto destination = fs::weakly_canonical(output);
        const auto depfile = request.depfile.empty() ? fs::path{} : fs::weakly_canonical(fs::absolute(request.depfile));
        if (depfile == destination) throw std::runtime_error("dependency and source outputs must be distinct");
        std::vector<Compiler> compilers;
        if (request.target == "spirv" || request.target == "both" || request.target == "spirv-glsl")
            compilers.push_back(MakeCompiler(Format::SpirV));
        if (request.target == "spirv-glsl") compilers.push_back(MakeCompiler(Format::Glsl));
        if (request.target == "dxil" || request.target == "both") compilers.push_back(MakeCompiler(Format::Dxil));
        if (compilers.empty()) throw std::runtime_error("expected target spirv, dxil, both or spirv-glsl");
        std::map<std::string, fs::path> stages;
        std::set<fs::path> inputs;
        for (const auto& path : request.inputs)
        {
            const auto input = fs::canonical(path);
            inputs.insert(input);
            if (input.extension() == ".hlsli") continue;
            if (input.extension() != ".hlsl") throw std::runtime_error("unknown shader input " + input.string());
            if (input.stem().string().find_first_of("\r\n") != std::string::npos)
                throw std::runtime_error("shader names cannot contain line breaks");
            if (!stages.emplace(input.stem().string(), input).second)
                throw std::runtime_error("duplicate shader name " + input.stem().string());
        }
        if (stages.empty()) throw std::runtime_error("no shader stages selected");
        auto dependencies = inputs;
        std::vector<Variant> variants;
        const Scratch scratch(output);
        for (const auto& [name, input] : stages)
        {
            try
            {
                // OpenGL uses the indexed fallback. Keep the native Vulkan mesh variants in a mixed bundle.
                const bool mesh = name.ends_with(".ms") || name.ends_with(".as");
                for (const auto& compiler : compilers)
                    if (!mesh || compiler.format != Format::Glsl)
                        variants.push_back(Compile(compiler, input, scratch, dependencies));
                if (!mesh && request.target == "spirv-glsl" && variants[variants.size() - 2].bindings != variants.back().bindings)
                    throw std::runtime_error("different resources in SPIR-V and GLSL");
                if (request.target == "both")
                    VerifyCompatibility(variants[variants.size() - 2].bindings, variants.back().bindings);
                if (name.ends_with(".ps") && compilers.size() == 2 &&
                    variants[variants.size() - 2].colorOutputs != variants.back().colorOutputs)
                    throw std::runtime_error("fragment outputs differ between shader variants");
            }
            catch (const std::exception& error)
            {
                throw std::runtime_error(input.string() + ": " + error.what());
            }
        }
        for (const auto& dep : dependencies)
        {
            if (dep == destination || dep == depfile)
                throw std::runtime_error("output path would replace a shader input " + dep.string());
            if (request.context && !inputs.contains(dep))
                throw std::runtime_error("declare the included file in Generate inputs: " + dep.string());
        }
        if (!request.depfile.empty())
        {
            std::string text = EscapeDependency(output) + ":";
            for (const auto& path : dependencies) text += " " + EscapeDependency(path);
            Write(request.depfile, text + "\n");
        }
        const auto generated = Emit(variants, request.bundle);
        if (fs::exists(output) && Read(output) == generated) return;
        Write(scratch.pending, generated);
        fs::rename(scratch.pending, output);
    }
}

auto main(int argc, char** argv) -> int
{
    try
    {
        Generate(Parse(argc, argv));
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ngin-shader-compiler: " << error.what() << '\n';
        return 1;
    }
}
