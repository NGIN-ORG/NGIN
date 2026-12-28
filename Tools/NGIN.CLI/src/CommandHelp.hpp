#pragma once

#include "ManifestCli.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace NGIN::CLI
{
    struct CommandHelp
    {
        std::string_view name;
        int (*execute)(const fs::path &, const CliArguments &);
        unsigned minPositionals, maxPositionals;
        std::string_view usage, description, example, options;
        bool selection{};
    };

    inline constexpr std::string_view SelectionOptions =
        "--project --workspace --configuration --platform --toolchain --run --profile --option";

    inline auto ScaffoldCommand(const fs::path &root, const CliArguments &arguments) -> int
    {
        auto options = arguments;
        options.positional.clear();
        return NewProject(root, arguments.positional[0], arguments.positional[1], options);
    }

    inline constexpr CommandHelp Commands[] = {
        {"cook", [](const auto &p, const auto &a) { return ExecuteProjectActions(p, a, "cook"); }, 0, 0, "[--output DIR]", "Run the product's generators and their prerequisites.", "cook --configuration Release", "--lock --output --output-root", true},
        {"run", RunProject, 0, 0, "[--run NAME] [-- ARGS...]", "Build, stage and run an application.", "run --project App.nginproj -- \"two words\"", "--output --output-root --lock --launch-plan --no-stage", true},
        {"build", BuildProject, 0, 0, "[--output DIR]", "Build the selected product.", "build --configuration Release", "--output --output-root --lock --configure-preset --build-preset --target", true},
        {"test", TestProject, 0, 1, "[NAME] [-- ARGS...]", "Run all registrations or one named test.", "test smoke", "--output --output-root --lock --launch-plan --no-stage --test-preset --test-name --configure-preset", true},
        {"context", PrintBuildContext, 0, 0, "", "Show the effective native build directory.", "context", "--output --output-root", true},
        {"doctor", Doctor, 0, 1, "<build|debug>", "Check the selected operation and its prerequisites.", "doctor build", "--configure-preset --debugger --format", true},
        {"package search", [](const auto &p, const auto &a) { return WorkspaceCatalog(p, a, false); }, 0, 1, "[QUERY]", "Search workspace packages, exports and capabilities.", "package search NGIN.UI.Backend", "--workspace --format"},
        {"editor symbols", [](const auto &p, const auto &a) { return WorkspaceCatalog(p, a, true); }, 0, 0, "", "Resolve workspace manifest references.", "editor symbols --workspace NGIN.ngin", "--lock", true},
        {"new", ScaffoldCommand, 2, 2, "<executable|library|static|shared|interface|plugin> NAME", "Create a C++ project.", "new executable Hello", "--layout --source-root --header-root --format"},
        {"configure", ConfigureProject, 0, 0, "[--output DIR]", "Generate and configure backend build files.", "configure", "--output --output-root --lock --configure-preset", true},
        {"stage", StageProject, 0, 0, "[--output DIR]", "Build and assemble runtime files.", "stage", "--output --output-root --lock", true},
        {"benchmark", BenchmarkProject, 0, 1, "[NAME]", "Run a benchmark registration.", "benchmark", "--output --output-root --lock", true},
        {"publish", PublishProject, 0, 1, "[NAME]", "Prepare a publication.", "publish", "--output --output-root --lock", true},
        {"validate", ValidateManifest, 0, 0, "", "Check the authored manifest.", "validate", "--project --workspace --quiet"},
        {"explain", ExplainComposition, 1, 1, "<FILE|IDENTITY>", "Explain project-relative file membership or graph provenance.", "explain src/main.cpp", "--format --lock", true},
        {"graph", InspectComposition, 0, 0, "[--format json]", "Display the resolved Composition Graph.", "graph --format json", "--format --lock", true},
        {"inspect", InspectComposition, 0, 0, "[--effective]", "Inspect the project and its selected rules.", "inspect --effective", "--effective --format", true},
        {"diff", DiffComposition, 0, 1, "--against PROJECT", "Compare resolved projects.", "diff --against Other.nginproj", "--against --format", true},
        {"format", FormatManifest, 0, 0, "[--check]", "Format a manifest or check its formatting.", "format --check", "--check --project"},
        {"analyze", [](const auto &p, const auto &a) { return ExecuteProjectActions(p, a, "analyze"); }, 0, 0, "[--file PATH]...", "Run selected analyzer actions.", "analyze --file src/main.cpp", "--file --lock --output --output-root --format --quiet", true},
        {"tooling format", [](const auto &p, const auto &a) { return ExecuteProjectActions(p, a, "format"); }, 0, 0, "[--file PATH]...", "Run selected source formatters.", "tooling format --file src/main.cpp", "--file --lock --output --output-root --format --quiet", true},
        {"restore", RestorePackages, 0, 0, "", "Resolve package dependencies.", "restore", "", true},
        {"package lock", WriteDependencyLock, 0, 0, "[--output FILE]", "Lock every declared profile.", "package lock", "--project --workspace --output --quiet", false},
        {"package update-lock", UpdateDependencyLock, 0, 0, "[--profile NAME] [--output FILE]", "Update every profile or just one named profile.", "package update-lock --profile release", "--project --workspace --profile --output --quiet", false},
        {"package verify-lock", VerifyDependencyLockFile, 0, 0, "[--profile NAME] [--lock FILE]", "Verify all declared profiles or one named profile.", "package verify-lock", "--project --workspace --profile --lock", false},
        {"package add", AddPackage, 1, 1, "NAME", "Add a package requirement.", "package add Demo --exact 1.0.0", "--exact --version --at-least --after --at-most --before --export --option --project"},
        {"package update", UpdatePackage, 1, 1, "NAME", "Update a package requirement.", "package update Demo --version 2.0.0", "--exact --version --at-least --after --at-most --before --export --option --project"},
        {"package remove", RemovePackage, 1, 1, "NAME", "Remove a direct package requirement.", "package remove Demo", "--project"},
        {"add project-reference", AddProjectReference, 1, 1, "PATH", "Reference another project.", "add project-reference ../Lib/Lib.nginproj", "--project"},
        {"add action", AddAction, 1, 1, "PACKAGE/ACTION --kind KIND", "Select a package action.", "add action Tools/Lint --kind Analyze", "--kind --project"},
        {"schema", [](const auto &, const auto &a) { return PrintSchema(a); }, 0, 0, "--format json", "Print manifest editor metadata.", "schema --format json", "--format"},
        {"editor workspace", PrintEditorWorkspaceSnapshot, 0, 0, "", "Discover workspace projects.", "editor workspace", "--workspace"},
        {"editor snapshot", PrintEditorProductSnapshot, 0, 0, "", "Inspect a project for an editor.", "editor snapshot --project App.nginproj", "--configure-preset", true},
        {"editor plan", PlanEditorAuthoring, 0, 0, "--intent INTENT", "Preview a manifest authoring operation.", "editor plan --intent IncludeItems --item 'Source|Private|src/main.cpp'", "--intent --item --from --to --package --version --exact --export --precondition", true},
        {"completion", nullptr, 1, 1, "bash", "Generate a Bash completion script.", "completion bash", ""},
        {"version", nullptr, 0, 0, "", "Print the CLI version.", "version", ""},
        {"help", nullptr, 0, 2, "[COMMAND]", "Show command usage.", "help run", ""}
    };

    inline auto LookupCommand(int argc, char **argv) -> const CommandHelp &
    {
        std::string name = argv[1];
        if (argc > 2 && std::ranges::any_of(Commands, [&](const auto &entry) { return entry.name.starts_with(name + " "); }))
            name += ' ' + std::string(argv[2]);
        const auto *command = std::ranges::find(Commands, name, &CommandHelp::name);
        if (command == std::end(Commands)) throw std::runtime_error("unknown or incomplete command '" + name + "'");
        return *command;
    }

    inline auto PrintHelp(const std::string &name = {}) -> void
    {
        if (name.empty()) std::cout << "usage: ngin <command> [options]\n\n";
        bool found = false;
        for (const auto &entry : Commands)
        {
            if (entry.name == name)
            {
                std::cout << "usage: ngin " << name << ' ' << entry.usage << "\n" << entry.description
                          << "\n\nExample:\n  ngin " << entry.example << '\n';
                if (entry.selection) std::cout << "\nSelection:\n  --project FILE  --workspace FILE  --configuration NAME  --platform NAME\n"
                                                 "  --toolchain NAME  --run NAME  --profile NAME  --option NAME=VALUE\n";
                if (!entry.options.empty()) std::cout << "Options: " << entry.options << '\n';
                return;
            }
            if (name.empty() || entry.name.starts_with(name + " "))
            {
                found = true;
                std::cout << "  " << entry.name << "  " << entry.description << '\n';
            }
        }
        if (!found) throw std::runtime_error("unknown command '" + name + "'");
    }

    inline auto PrintBashCompletion() -> void
    {
        std::cout << "_ngin_complete() {\n  local words='' candidate cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
                     "  case \"${COMP_WORDS[1]} ${COMP_WORDS[2]-}\" in\n";
        for (const auto &entry : Commands)
        {
            std::cout << "    '" << entry.name << (entry.name.contains(' ') ? "'" : " '*")
                      << ") words='" << entry.options << ' ' << (entry.selection ? SelectionOptions : "") << " --help' ;;\n";
        }
        std::cout << "  esac\n  if (( COMP_CWORD == 1 )); then words='";
        std::set<std::string_view> roots{};
        for (const auto &entry : Commands) roots.insert(entry.name.substr(0, entry.name.find(' ')));
        for (const auto root : roots) std::cout << root << ' ';
        std::cout << "'; elif (( COMP_CWORD == 2 )); then case \"${COMP_WORDS[1]}\" in\n";
        for (const auto group : {"add", "package", "editor", "tooling"})
        {
            std::cout << "    " << group << ") words='";
            for (const auto &entry : Commands)
                if (entry.name.starts_with(std::string(group) + " ")) std::cout << entry.name.substr(entry.name.find(' ') + 1) << ' ';
            std::cout << "' ;;\n";
        }
        std::cout << "    new) words='executable library static shared interface plugin' ;;\n    completion) words=bash ;;\n  esac; fi\n"
                     "  COMPREPLY=(); while IFS= read -r candidate; do COMPREPLY+=(\"$candidate\"); done < <(compgen -W \"$words\" -- \"$cur\")\n}\ncomplete -o default -F _ngin_complete ngin\n";
    }
}
