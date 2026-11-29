#include "CommandHelp.hpp"
#include "ManifestCli.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

#ifdef NGIN_BUNDLED_TOOLS_DIR
#include "Support.hpp"
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#endif

#if defined(NGIN_BUNDLED_TOOLS_DIR) && defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif

#ifndef NGIN_CLI_VERSION
#define NGIN_CLI_VERSION "0.0.0-dev"
#endif

#ifdef NGIN_BUNDLED_TOOLS_DIR
namespace
{
    auto ToolDirectory(const std::filesystem::path &root, NGIN::Serialization::JSON::ValueView value,
                       std::string_view tool, std::string_view host) -> std::filesystem::path
    {
        for (std::string_view key : {std::string_view{"tools"}, tool, std::string_view{"hosts"}, host,
                                     std::string_view{"executable"}})
        {
            const auto object = value.TryObject();
            const auto child = object ? object->Find(key) : std::nullopt;
            if (!child) throw std::runtime_error("missing bundled tool entry for " + std::string(tool));
            value = *child;
        }
        const auto path = value.TryString();
        if (!path) throw std::runtime_error("invalid bundled tool path for " + std::string(tool));
        const auto executable = root / std::string(*path);
        if (!std::filesystem::is_regular_file(executable))
            throw std::runtime_error("missing bundled executable: " + executable.string());
        return executable.parent_path();
    }

    void SelectBundledBuildTools()
    {
#ifdef _WIN32
        std::wstring executable(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (!length || length == executable.size()) throw std::runtime_error("cannot locate the installed CLI");
        executable.resize(length);
        const auto prefix = std::filesystem::path(executable).parent_path().parent_path();
#if defined(_M_ARM64) || defined(__aarch64__)
        constexpr auto host = "windows-arm64";
#else
        constexpr auto host = "windows-x86_64";
#endif
#else
        const auto prefix = std::filesystem::canonical("/proc/self/exe").parent_path().parent_path();
#if defined(__aarch64__)
        constexpr auto host = "linux-aarch64";
#else
        constexpr auto host = "linux-x86_64";
#endif
#endif
        const auto root = prefix / NGIN_BUNDLED_TOOLS_DIR;
        const auto manifest = root / "toolchains.json";
        // The bootstrap binary also runs in the build tree before its payload is installed.
        if (!std::filesystem::exists(manifest)) return;
        const auto metadata = NGIN::Serialization::JSON::Parse(NGIN::CLI::ReadBinary(manifest));
        if (!metadata) throw std::runtime_error("invalid bundled tools manifest: " + manifest.string());
        const auto cmake = ToolDirectory(root, metadata->Root(), "cmake", host);
        const auto ninja = ToolDirectory(root, metadata->Root(), "ninja", host);
#ifdef _WIN32
        const auto *previous = _wgetenv(L"PATH");
        const auto path = cmake.wstring() + L";" +
                          ninja.wstring() + L";" + (previous ? previous : L"");
        if (_wputenv_s(L"PATH", path.c_str()) != 0) throw std::runtime_error("cannot select bundled build tools");
#else
        const auto *previous = std::getenv("PATH");
        const auto path = cmake.string() + ":" +
                          ninja.string() + ":" + (previous ? previous : "");
        if (setenv("PATH", path.c_str(), 1) != 0) throw std::runtime_error("cannot select bundled build tools");
#endif
    }
}
#endif

auto main(const int argc, char **argv) -> int
{
    try
    {
#ifdef NGIN_BUNDLED_TOOLS_DIR
        SelectBundledBuildTools();
#endif
        if (argc < 2) { NGIN::CLI::PrintHelp(); return 0; }
        const std::string command = argv[1];
        if (command == "--version" || command == "version") { std::cout << "ngin " << NGIN_CLI_VERSION << '\n'; return 0; }
        const auto helpName = [&](const int first, const int end) {
            std::string name{};
            for (int i = first; i < end && argv[i][0] != '-'; ++i)
            {
                if (!name.empty() && name != "add" && name != "editor" && name != "package" && name != "tooling") break;
                if (!name.empty()) name += ' ';
                name += argv[i];
            }
            return name;
        };
        if (command == "--help" || command == "help")
        {
            NGIN::CLI::PrintHelp(helpName(2, argc));
            return 0;
        }
        for (int i = 2; i < argc && std::string_view{argv[i]} != "--"; ++i)
            if (std::string_view{argv[i]} == "--help")
            {
                NGIN::CLI::PrintHelp(helpName(1, i));
                return 0;
            }
        if (command == "completion")
        {
            if (argc != 3 || std::string_view{argv[2]} != "bash") throw std::runtime_error("usage: ngin completion bash");
            NGIN::CLI::PrintBashCompletion();
            return 0;
        }
        const auto root = std::filesystem::current_path();
        if (command == "new")
        {
            if (argc < 4) throw std::runtime_error("new requires a kind and name");
            return NGIN::CLI::NewProject(root, argv[2], argv[3], NGIN::CLI::ParseCliArguments(argc, argv, 4));
        }
        if (command == "doctor") return NGIN::CLI::Doctor(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "context") return NGIN::CLI::PrintBuildContext(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "validate") return NGIN::CLI::ValidateManifest(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "schema") return NGIN::CLI::PrintSchema(NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "editor")
        {
            if (argc < 3) throw std::runtime_error("editor requires workspace, snapshot, or plan");
            const std::string operation = argv[2];
            const auto arguments = NGIN::CLI::ParseCliArguments(argc, argv, 3);
            if (operation == "symbols") return NGIN::CLI::WorkspaceCatalog(root, arguments, true);
            if (operation == "workspace") return NGIN::CLI::PrintEditorWorkspaceSnapshot(root, arguments);
            if (operation == "snapshot") return NGIN::CLI::PrintEditorProductSnapshot(root, arguments);
            if (operation == "plan") return NGIN::CLI::PlanEditorAuthoring(root, arguments);
            throw std::runtime_error("unknown editor operation '" + operation + "'");
        }
        if (command == "inspect" || command == "graph")
            return NGIN::CLI::InspectComposition(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "diff")
            return NGIN::CLI::DiffComposition(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "explain")
            return NGIN::CLI::ExplainComposition(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "configure") return NGIN::CLI::ConfigureProject(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "build") return NGIN::CLI::BuildProject(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "stage") return NGIN::CLI::StageProject(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "run") return NGIN::CLI::RunProject(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "test") return NGIN::CLI::TestProject(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "benchmark") return NGIN::CLI::BenchmarkProject(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "publish") return NGIN::CLI::PublishProject(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "format") return NGIN::CLI::FormatManifest(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "analyze")
            return NGIN::CLI::ExecuteProjectActions(root, NGIN::CLI::ParseCliArguments(argc, argv, 2), command);
        if (command == "tooling")
        {
            if (argc < 3 || std::string{argv[2]} != "format")
                throw std::runtime_error("tooling requires format");
            return NGIN::CLI::ExecuteProjectActions(root, NGIN::CLI::ParseCliArguments(argc, argv, 3), "format");
        }
        if (command == "restore") return NGIN::CLI::RestorePackages(root, NGIN::CLI::ParseCliArguments(argc, argv, 2));
        if (command == "package")
        {
            if (argc >= 3 && std::string{argv[2]} == "search")
                return NGIN::CLI::WorkspaceCatalog(root, NGIN::CLI::ParseCliArguments(argc, argv, 3), false);
            if (argc >= 3 && std::string{argv[2]} == "lock")
                return NGIN::CLI::WriteDependencyLock(root, NGIN::CLI::ParseCliArguments(argc, argv, 3));
            if (argc >= 3 && std::string{argv[2]} == "verify-lock")
                return NGIN::CLI::VerifyDependencyLockFile(root, NGIN::CLI::ParseCliArguments(argc, argv, 3));
            if (argc < 4) throw std::runtime_error("package requires add, update, or remove and a name");
            const std::string operation = argv[2];
            auto arguments = NGIN::CLI::ParseCliArguments(argc, argv, 4);
            arguments.packageName = argv[3];
            if (operation == "add") return NGIN::CLI::AddPackage(root, arguments);
            if (operation == "update") return NGIN::CLI::UpdatePackage(root, arguments);
            if (operation == "remove") return NGIN::CLI::RemovePackage(root, arguments);
            throw std::runtime_error("unknown package operation '" + operation + "'");
        }
        if (command == "add")
        {
            if (argc < 4) throw std::runtime_error("add requires a kind and value");
            const std::string kind = argv[2];
            auto arguments = NGIN::CLI::ParseCliArguments(argc, argv, 4);
            if (kind == "package") { arguments.packageName = argv[3]; return NGIN::CLI::AddPackage(root, arguments); }
            arguments.positional.insert(arguments.positional.begin(), argv[3]);
            if (kind == "project-reference") return NGIN::CLI::AddProjectReference(root, arguments);
            if (kind == "action") return NGIN::CLI::AddAction(root, arguments);
            throw std::runtime_error("unknown add kind '" + kind + "'");
        }
        throw std::runtime_error("unknown command '" + command + "'");
    }
    catch (const std::exception &error)
    {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
