#include "ManifestCli.hpp"
#include "ExclusiveFileLock.hpp"
#include "CommandHelp.hpp"

#include "ActionDiagnostics.hpp"
#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include "AuthoredManifest.hpp"
#include "CMakeAdapter.hpp"
#include "Canonical.hpp"
#include "DependencyLock.hpp"
#include "DeploymentPlans.hpp"
#include "EditorProtocol.hpp"
#include "CMakeProjectSystem.hpp"
#include "ManifestArtifacts.hpp"
#include "ManifestFormatter.hpp"
#include "PackageModel.hpp"
#include "ProjectModel.hpp"
#include "SemanticResolver.hpp"
#include "WorkspaceModel.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <type_traits>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace NGIN::CLI
{
    [[nodiscard]] auto FindWorkspace(const fs::path &start, const CliArguments &arguments)
        -> std::optional<fs::path>
    {
        if (arguments.workspacePath) return fs::weakly_canonical(*arguments.workspacePath);
        auto directory = fs::is_directory(start) ? start : start.parent_path();
        while (!directory.empty())
        {
            const auto candidate = directory / "NGIN.ngin";
            if (fs::is_regular_file(candidate)) return fs::weakly_canonical(candidate);
            const auto parent = directory.parent_path();
            if (parent == directory) break;
            directory = parent;
        }
        return std::nullopt;
    }

    namespace
    {
        [[nodiscard]] auto EditorEventsEnabled() -> bool
        {
#if defined(_WIN32)
            char value[2]{};
            return GetEnvironmentVariableA("NGIN_EDITOR_EVENTS", value, static_cast<DWORD>(std::size(value))) == 1 &&
                   value[0] == '1';
#else
            const auto *value = std::getenv("NGIN_EDITOR_EVENTS");
            return value != nullptr && std::string_view{value} == "1";
#endif
        }

        auto EmitEditorEvent(const std::string_view event, const std::string_view target = {},
                             const std::string_view detail = {},
                             const std::optional<std::size_t> count = std::nullopt) -> void
        {
            if (!EditorEventsEnabled()) return;
            CanonicalValue::Object fields{{"event", std::string{event}}, {"kind", "NGIN.EditorEvent"}};
            if (!target.empty()) fields.emplace("target", std::string{target});
            if (!detail.empty()) fields.emplace("detail", std::string{detail});
            if (count.has_value()) fields.emplace("count", static_cast<std::int64_t>(*count));
            std::cout << '\x1e' << "NGIN " << SerializeCanonical(fields) << '\n' << std::flush;
        }

        [[nodiscard]] auto ReadText(const fs::path &path) -> std::string
        {
            std::ifstream input(path, std::ios::binary);
            if (!input) throw std::runtime_error(path.string() + ": cannot read file");
            std::ostringstream text{};
            text << input.rdbuf();
            return text.str();
        }

        auto WriteText(const fs::path &path, const std::string &text) -> void
        {
            fs::create_directories(path.parent_path());
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            if (!output) throw std::runtime_error(path.string() + ": cannot write file");
            output << text;
        }

        [[nodiscard]] auto WriteTextIfChanged(const fs::path &path, const std::string &text) -> bool
        {
            if (fs::is_regular_file(path) && ReadText(path) == text) return false;
            WriteText(path, text);
            return true;
        }

        [[nodiscard]] auto EscapeXml(const std::string_view value) -> std::string
        {
            std::string escaped{};
            for (const auto character : value)
            {
                if (character == '&')
                    escaped += "&amp;";
                else if (character == '<')
                    escaped += "&lt;";
                else if (character == '>')
                    escaped += "&gt;";
                else if (character == '"')
                    escaped += "&quot;";
                else
                    escaped += character;
            }
            return escaped;
        }

        [[nodiscard]] auto EscapeJson(const std::string_view value) -> std::string
        {
            std::string escaped{};
            for (const auto character : value)
            {
                switch (character)
                {
                case '"': escaped += "\\\""; break;
                case '\\': escaped += "\\\\"; break;
                case '\n': escaped += "\\n"; break;
                case '\r': escaped += "\\r"; break;
                case '\t': escaped += "\\t"; break;
                default: escaped += character; break;
                }
            }
            return escaped;
        }

        [[nodiscard]] auto LoadProject(const fs::path &path) -> AuthoredProjectManifest
        {
            const auto parsed = ParseAuthoredManifest(path);
            if (!parsed.Succeeded())
                throw std::runtime_error(
                    path.string() + ": " +
                    (parsed.diagnostics.empty() ? "invalid manifest" : parsed.diagnostics[0].message));
            if (!std::holds_alternative<AuthoredProjectManifest>(*parsed.value))
                throw std::runtime_error(path.string() + ": expected Project manifest");
            return std::get<AuthoredProjectManifest>(*parsed.value);
        }

        auto PrintDiagnostics(const std::vector<ManifestDiagnostic> &diagnostics, const fs::path &fallback) -> int
        {
            int errors = 0;
            for (const auto &diagnostic : diagnostics)
            {
                if (diagnostic.severity == ManifestDiagnosticSeverity::Error) ++errors;
                const auto &path = diagnostic.source.path.empty() ? fallback : diagnostic.source.path;
                std::cerr << path.string() << ':' << diagnostic.source.begin.line << ':'
                          << diagnostic.source.begin.column << ": "
                          << (diagnostic.severity == ManifestDiagnosticSeverity::Error ? "error" : "warning") << ' '
                          << diagnostic.code << ": " << diagnostic.message << '\n';
                for (const auto &related : diagnostic.relatedSources)
                    if (!related.path.empty() && related != diagnostic.source)
                        std::cerr << "  related: " << related.path.string() << ':' << related.begin.line << ':' << related.begin.column << '\n';
                if (diagnostic.fixHint) std::cerr << "  hint: " << *diagnostic.fixHint << '\n';
            }
            return errors;
        }

        auto SaveProjectEdit(const fs::path &path, const std::string &before, const std::string &after) -> int
        {
            if (const auto errors = PrintDiagnostics(ValidateProjectText(after, path), path))
                return errors;
            if (ReadText(path) != before) throw std::runtime_error("project changed during authoring");
            NGIN::IO::LocalFileSystem filesystem{};
            const auto encoded = path.generic_u8string();
            const NGIN::IO::Path destination(std::string(encoded.begin(), encoded.end()));
            if (!NGIN::IO::WriteAllTextAtomic(filesystem, destination, after).has_value())
                throw std::runtime_error("cannot replace project manifest: " + path.string());
            return 0;
        }

        auto EditPackage(const fs::path &path, const CliArguments &arguments, const std::string &intent) -> int
        {
            if (!arguments.packageName) throw std::runtime_error("a package name is required");
            const auto before = ReadText(path);
            const auto parsed = ParseAuthoredManifestText(before, path);
            if (!parsed.Succeeded()) return PrintDiagnostics(parsed.diagnostics, path);
            EditorPlanRequest request{.intent = intent, .packageName = arguments.packageName,
                                      .version = arguments.exactVersion ? arguments.exactVersion : arguments.version,
                                      .exactVersion = arguments.exactVersion.has_value(), .exports = arguments.exportSelections};
            for (const auto &[name, bound] : std::initializer_list<std::pair<std::string, std::optional<std::string>>>{
                    {"AtLeast", arguments.atLeastVersion}, {"After", arguments.afterVersion},
                    {"AtMost", arguments.atMostVersion}, {"Before", arguments.beforeVersion}})
                if (bound) request.bounds.emplace(name, *bound);
            if ((arguments.exactVersion && arguments.version) || (request.version && !request.bounds.empty()))
                throw std::runtime_error("choose one version constraint form");
            for (const auto &option : arguments.optionAssignments)
            {
                const auto split = option.find('=');
                if (split == std::string::npos || !request.options.emplace(option.substr(0, split), option.substr(split + 1)).second)
                    throw std::runtime_error("expected a unique --option Name=Value");
            }
            const auto edit = PlanPackageEdit(std::get<AuthoredProjectManifest>(*parsed.value), before, request);
            auto after = before;
            after.replace(edit.start, edit.end - edit.start, edit.text);
            return SaveProjectEdit(path, before, after);
        }

        [[nodiscard]] auto HostTarget() -> Target
        {
            Target result{.name = "host", .aliases = {"native"}};
#if defined(_WIN32)
            result.operatingSystem = "windows";
#elif defined(__APPLE__)
            result.operatingSystem = "macos";
#elif defined(__linux__)
            result.operatingSystem = "linux";
#else
            result.operatingSystem = "unknown";
#endif
#if defined(_M_X64) || defined(__x86_64__)
            result.architecture = "x64";
#elif defined(_M_IX86) || defined(__i386__)
            result.architecture = "x86";
#elif defined(_M_ARM64) || defined(__aarch64__)
            result.architecture = "arm64";
#elif defined(_M_ARM) || defined(__arm__)
            result.architecture = "arm";
#else
            result.architecture = "unknown";
#endif
            return result;
        }

        auto CompilerExecutable(const std::string &compiler) -> std::string
        {
            if (compiler == "MSVC" || compiler == "msvc") return "cl";
            if (compiler == "Clang" || compiler == "clang") return "clang++";
            if (compiler == "GCC" || compiler == "gcc") return "g++";
            return compiler;
        }

        [[nodiscard]] auto DefaultToolchain() -> Toolchain
        {
            return Toolchain{.name = "default", .compiler = "default", .linker = "default"};
        }

        [[nodiscard]] auto RequestedSelection(const CliArguments &arguments) -> SelectionRequest
        {
            SelectionRequest result{
                .configuration = arguments.configuration,
                .target = arguments.target,
                .toolchain = arguments.toolchain,
                .run = arguments.run};
            for (const auto &assignment : arguments.optionAssignments)
            {
                const auto separator = assignment.find('=');
                if (separator == std::string::npos || separator == 0)
                    throw std::runtime_error("--option expects Name=Value");
                const auto name = assignment.substr(0, separator);
                const auto value = assignment.substr(separator + 1);
                if (const auto [found, inserted] = result.options.emplace(name, value);
                    !inserted && found->second != value)
                    throw std::runtime_error("conflicting --option values for '" + name + "'");
            }
            return result;
        }

        [[nodiscard]] auto DependencyContextsForCommand(const std::string_view command) -> std::set<DependencyContext>
        {
            if (command == "test") return {DependencyContext::Target, DependencyContext::Test};
            if (command == "benchmark") return {DependencyContext::Target, DependencyContext::Benchmark};
            if (command == "publish") return {DependencyContext::Target, DependencyContext::Publish};
            if (command == "configure" || command == "build" || command == "stage" || command == "run" ||
                command == "analyze" || command == "format" || command == "cook")
                return {DependencyContext::Target};
            return {DependencyContext::Target, DependencyContext::Test, DependencyContext::Benchmark,
                    DependencyContext::Publish};
        }

        [[nodiscard]] auto ActionKindsForCommand(const std::string_view command) -> std::set<ActionKind>
        {
            if (command == "analyze") return {ActionKind::Analyze};
            if (command == "format") return {ActionKind::Format};
            if (command == "configure" || command == "build" || command == "stage" || command == "run" ||
                command == "test" || command == "benchmark" || command == "publish" || command == "cook")
                return {ActionKind::Generate};
            return {ActionKind::Generate, ActionKind::Analyze, ActionKind::Format, ActionKind::Validate,
                    ActionKind::Custom};
        }

        struct LoadedComposition;
        using ApplicationProducts = std::map<std::string, std::shared_ptr<const LoadedComposition>>;

        class UnavailablePackageProvider final : public PackageProvider
        {
          public:
            UnavailablePackageProvider(std::string kind, std::string identity)
                : kind_(std::move(kind)), identity_(std::move(identity))
            {
            }

            [[nodiscard]] auto Kind() const -> std::string_view override { return kind_; }

            [[nodiscard]] auto Resolve(const PackageProviderRequest &request) const
                -> PackageProviderResolution override
            {
                PackageProviderResolution result{};
                if (request.sourceBinding.has_value() && *request.sourceBinding != identity_) return result;
                result.diagnostics.push_back(
                    ManifestDiagnostic{.code = "NGIN4019",
                                       .message = "PackageProvider Source '" + identity_ + "' uses " + kind_ +
                                                  ", but this installation implements only Directory acquisition",
                                       .source = request.source});
                return result;
            }

          private:
            std::string kind_{};
            std::string identity_{};
        };

        struct LoadedProjectReference
        {
            std::string name{};
            DependencyContext context{DependencyContext::Target};
            std::string pluginIdentity{};
            fs::path path{};
            std::shared_ptr<const LoadedComposition> composition{};
        };

        auto ExplainFileRules(const SemanticProject &project, const SelectionFacts &selection, const std::string &path)
            -> std::vector<GraphProvenance>
        {
            std::vector<GraphProvenance> evidence{};
            const auto record = [&](const BuildItemDeclaration &rule, const std::string &condition) {
                if (rule.kind != BuildItemKind::Source && rule.kind != BuildItemKind::Header &&
                    rule.kind != BuildItemKind::CxxModule && rule.kind != BuildItemKind::Resource) return;
                if (!GlobMatchesPortable(rule.pattern, path)) return;
                auto reason = condition + (rule.operation == BuildItemOperation::Remove ? "Remove " :
                                           rule.operation == BuildItemOperation::Update ? "Update " : "Include ") + rule.pattern;
                if (rule.exclude && GlobMatchesPortable(*rule.exclude, path)) reason += " (excluded by " + *rule.exclude + ")";
                evidence.push_back({.kind = "BuildRule", .owner = project.name, .document = rule.source.path.generic_string(),
                                    .line = rule.source.begin.line, .column = rule.source.begin.column, .reason = reason});
            };
            const auto effective = ApplyProjectRefinements(project, selection);
            if (effective.Succeeded())
                for (const auto &rule : effective.value->build.declarations) record(rule, "");
            for (const auto &when : project.refinements)
                if (!RefinementMatches(when.semantic.selector, selection))
                    for (const auto &rule : when.build.declarations)
                        record(rule, "inactive When" + (when.semantic.selector.configuration ?
                            " Configuration=" + *when.semantic.selector.configuration : std::string{}) +
                            " at line " + std::to_string(when.semantic.source.begin.line) + ": ");
            return evidence;
        }

        struct LoadedComposition
        {
            std::optional<ResolvedCompositionGraph> graph{};
            std::shared_ptr<const ApplicationProducts> application{};
            fs::path manifest{};
            std::string lockConsumer{};
            std::map<std::pair<fs::path, std::size_t>, PackageCoordinate> navigation{};
            ResolvedCMakeIntegrationBindings cmake{};
            fs::path projectDirectory{};
            fs::path workspaceRoot{};
            std::map<std::string, fs::path, std::less<>> packageRoots{};
            std::map<std::string, fs::path, std::less<>> pluginArtifacts{};
            ActionTrustPolicy actionTrustPolicy{};
            WorkspaceStageCollisionPolicy stageCollision{WorkspaceStageCollisionPolicy::Error};
            bool allowSymlinks{false};
            bool providerLockRequired{false};
            bool locked{false};
            fs::path outputDirectory{};
            std::optional<std::string> selectedRun{};
            SelectionFacts selection{};
            std::vector<Profile> profiles{};
            std::string defaultProfile{};
            SelectionRequest workspaceDefaults{};
            SelectionRequest selectedInputs{};
            std::vector<GraphProvenance> fileRules{};
            std::vector<LoadedProjectReference> projectReferences{};
            std::vector<ManifestDiagnostic> diagnostics{};
        };

        struct ProjectInput
        {
            std::shared_ptr<LoadedComposition> product{std::make_shared<LoadedComposition>()};
            SemanticResolutionRequest request{};
            std::vector<std::unique_ptr<PackageProvider>> providers{};
            std::map<std::string, fs::path, std::less<>> localRoots{};
            std::multimap<std::string, fs::path, std::less<>> workspaceProjects{};
            std::vector<std::pair<ProjectDependencyRequest, fs::path>> references{};
        };

        auto LoadProjectInput(ProjectInput &input, const fs::path &projectPath, const CliArguments &arguments,
                              const std::string_view command, const bool isReferenced) -> void
        {
            auto &loaded = *input.product;
            loaded.manifest = projectPath;
            loaded.projectDirectory = projectPath.parent_path();
            const auto authored = ParseAuthoredManifest(projectPath);
            loaded.diagnostics = authored.diagnostics;
            if (!authored.Succeeded()) return;
            if (!std::holds_alternative<AuthoredProjectManifest>(*authored.value))
            {
                loaded.diagnostics.push_back({.code = "NGIN3005", .message = "expected a project manifest", .source = {.path = projectPath}});
                return;
            }
            auto project = ParseSemanticProject(std::get<AuthoredProjectManifest>(*authored.value));
            loaded.diagnostics.insert(loaded.diagnostics.end(), project.diagnostics.begin(), project.diagnostics.end());
            if (!project.Succeeded()) return;

            auto requested = RequestedSelection(arguments);
            SelectionFacts selection{};
            selection.configuration = Configuration{.name = requested.configuration.value_or("Debug")};
            selection.target = HostTarget();
            if (requested.target.has_value()) selection.target.name = *requested.target;
            selection.toolchain = DefaultToolchain();
            if (requested.toolchain.has_value()) selection.toolchain.name = *requested.toolchain;
            for (const auto &[name, definition] : project.value->options)
                selection.options.emplace(name, definition.defaultValue);

            auto &providers = input.providers;
            auto &localRoots = input.localRoots;
            std::map<std::string, std::vector<SourcedVersionConstraint>, std::less<>> central{};
            std::map<std::string, std::string, std::less<>> packageSourceBindings{};
            std::map<std::string, std::string, std::less<>> capabilityPreferences{};
            auto &workspaceProjects = input.workspaceProjects;
            bool allowSymlinks = false;
            bool providerIntegrityRequired = false;
            bool allowNonHermeticProviders = true;
            auto workspaceRoot = projectPath.parent_path();
            bool foundWorkspace = false;
            const auto workspacePath = FindWorkspace(projectPath, arguments);
            if (workspacePath)
            {
                foundWorkspace = true;
                const auto workspaceAuthored = ParseAuthoredManifest(*workspacePath);
                loaded.diagnostics.insert(loaded.diagnostics.end(), workspaceAuthored.diagnostics.begin(),
                                          workspaceAuthored.diagnostics.end());
                if (workspaceAuthored.Succeeded() &&
                    std::holds_alternative<AuthoredWorkspaceManifest>(*workspaceAuthored.value))
                {
                    auto workspace =
                        ParseSemanticWorkspace(std::get<AuthoredWorkspaceManifest>(*workspaceAuthored.value));
                    loaded.diagnostics.insert(loaded.diagnostics.end(), workspace.diagnostics.begin(),
                                              workspace.diagnostics.end());
                    if (workspace.Succeeded())
                    {
                        workspaceRoot = workspace.value->root;
                        loaded.profiles = workspace.value->selection.profiles;
                        loaded.defaultProfile = workspace.value->selection.defaultProfile;
                        loaded.workspaceDefaults = workspace.value->selection.profileDefaults;
                        for (const auto &entry : workspace.value->projects)
                            if (entry.project.has_value()) workspaceProjects.emplace(entry.project->name, entry.path);
                        loaded.actionTrustPolicy = workspace.value->actionTrustPolicy;
                        loaded.stageCollision = workspace.value->stageCollision;
                        loaded.allowSymlinks = workspace.value->pathPolicy.allowSymlinks;
                        allowSymlinks = workspace.value->pathPolicy.allowSymlinks;
                        loaded.providerLockRequired = workspace.value->providerPolicy.locked;
                        providerIntegrityRequired = workspace.value->providerPolicy.integrityRequired;
                        allowNonHermeticProviders = workspace.value->providerPolicy.allowNonHermetic;
                        if (arguments.profile.has_value())
                        {
                            const auto name = *arguments.profile;
                            const auto profile = std::ranges::find(loaded.profiles, name, &Profile::name);
                            Profile builtin{.name = name, .selection = {.configuration = name}};
                            if (profile == loaded.profiles.end() && !(loaded.profiles.empty() && (name == "Debug" || name == "Release")))
                            {
                                std::string available = loaded.profiles.empty() ? "Debug, Release" : "";
                                for (const auto &p : loaded.profiles) available += (available.empty() ? "" : ", ") + p.name;
                                throw std::runtime_error("unknown Profile '" + name + "'; available profiles: " + available);
                            }
                            auto expansion = ExpandProfile(profile == loaded.profiles.end() ? builtin : *profile, requested);
                            loaded.diagnostics.insert(loaded.diagnostics.end(), expansion.diagnostics.begin(),
                                                      expansion.diagnostics.end());
                            if (!expansion.Succeeded()) return;
                            requested = std::move(*expansion.value);
                        }
                        const auto selectByName = [](const auto &items, const std::optional<std::string> &requested,
                                                     const std::optional<std::string> &fallback)
                            -> const typename std::decay_t<decltype(items)>::value_type * {
                            const auto name = requested ? requested : fallback;
                            if (name)
                            {
                                if (const auto found =
                                        std::ranges::find(items, *name, &std::decay_t<decltype(items[0])>::name);
                                    found != items.end())
                                    return &*found;
                                throw std::runtime_error("unknown selection '" + *name + "'");
                            }
                            return items.empty() ? nullptr : &items.front();
                        };
                        if (const auto *value =
                                selectByName(workspace.value->selection.configurations, requested.configuration,
                                             workspace.value->selection.defaults.configuration))
                            selection.configuration = *value;
                        const auto selectedTargetName =
                            requested.target ? requested.target : workspace.value->selection.defaults.target;
                        if (selectedTargetName)
                        {
                            const auto target =
                                std::ranges::find_if(workspace.value->selection.targets, [&](const Target &candidate) {
                                    return candidate.name == *selectedTargetName ||
                                           candidate.aliases.contains(*selectedTargetName);
                                });
                            if (target == workspace.value->selection.targets.end())
                                throw std::runtime_error("unknown Target '" + *selectedTargetName + "'");
                            selection.target = *target;
                        }
                        else if (!workspace.value->selection.targets.empty())
                            selection.target = workspace.value->selection.targets.front();
                        if (const auto *value = selectByName(workspace.value->selection.toolchains, requested.toolchain,
                                                             workspace.value->selection.defaults.toolchain))
                            selection.toolchain = *value;
                        if (!workspace.value->compatibilityPolicy.targets.empty() &&
                            !workspace.value->compatibilityPolicy.targets.contains(selection.target.name))
                            throw std::runtime_error("Target '" + selection.target.name +
                                                     "' is rejected by workspace Compatibility policy");
                        if (!workspace.value->compatibilityPolicy.toolchains.empty() &&
                            !workspace.value->compatibilityPolicy.toolchains.contains(selection.toolchain.name))
                            throw std::runtime_error("Toolchain '" + selection.toolchain.name +
                                                     "' is rejected by workspace Compatibility policy");
                        const auto applyWorkspaceOption = [&](const std::string &name, const std::string &value) {
                            const auto definition = project.value->options.find(name);
                            if (definition == project.value->options.end()) return;
                            const auto parsed = ParseOptionValue(definition->second, value);
                            if (!parsed.Succeeded()) throw std::runtime_error(parsed.diagnostics.front().message);
                            selection.options[name] = *parsed.value;
                        };
                        for (const auto &[name, value] : workspace.value->selection.defaults.options)
                            applyWorkspaceOption(name, value);
                        for (const auto &[name, value] : selection.configuration.options)
                            if (project.value->options.contains(name)) selection.options[name] = value;
                        std::map<std::string, std::vector<DirectoryPackageRelease>, std::less<>> releasesBySource{};
                        std::set<fs::path> explicitManifests{};
                        const auto sourceForRoot = [&](const fs::path &rootPath) {
                            for (const auto &[sourceName, source] : workspace.value->packageSources)
                            {
                                if (source.kind != "Directory" || !source.path.has_value()) continue;
                                const auto sourceRoot = fs::weakly_canonical(workspaceRoot / source.path->value);
                                const auto relative = fs::weakly_canonical(rootPath).lexically_relative(sourceRoot);
                                if (!relative.empty() && !relative.is_absolute() && *relative.begin() != "..")
                                    return sourceName;
                            }
                            return std::string{"workspace"};
                        };
                        for (const auto &[coordinate, local] : workspace.value->localPackages)
                        {
                            const auto &name = coordinate.first;
                            const auto &version = local.coordinate.exactVersion;
                            const auto manifestPath = fs::weakly_canonical(workspaceRoot / local.manifest.value);
                            const auto rootPath = fs::weakly_canonical(workspaceRoot / local.root.value);
                            const auto sourceName = sourceForRoot(rootPath);
                            releasesBySource[sourceName].push_back(
                                DirectoryPackageRelease{.name = name,
                                                        .manifest = manifestPath,
                                                        .root = rootPath,
                                                        .nativeIdentity = name,
                                                        .nativeVersion = version,
                                                        .revision = "workspace",
                                                        .integrity = Sha256Fingerprint(ReadText(manifestPath)),
                                                        .artifactIdentity = name + '@' + version,
                                                        .hermetic = false});
                            explicitManifests.insert(manifestPath);
                            localRoots[name + '@' + version] = rootPath;
                        }
                        for (const auto &[sourceName, source] : workspace.value->packageSources)
                        {
                            if (source.kind != "Directory" || !source.path.has_value()) continue;
                            const auto sourceRoot = fs::weakly_canonical(workspaceRoot / source.path->value);
                            std::error_code enumerationError{};
                            auto options = fs::directory_options::skip_permission_denied;
                            if (allowSymlinks) options |= fs::directory_options::follow_directory_symlink;
                            fs::recursive_directory_iterator iterator(sourceRoot, options, enumerationError);
                            const fs::recursive_directory_iterator end{};
                            for (; !enumerationError && iterator != end; iterator.increment(enumerationError))
                            {
                                if (iterator->is_symlink() && !allowSymlinks)
                                {
                                    loaded.diagnostics.push_back(ManifestDiagnostic{
                                        .code = "NGIN2008",
                                        .message = "symlink encountered in Directory PackageProvider "
                                                   "Source while "
                                                   "workspace policy disallows symlinks",
                                        .source = source.source});
                                    continue;
                                }
                                if (!iterator->is_regular_file() || iterator->path().extension() != ".nginpkg")
                                    continue;
                                const auto manifestPath = fs::weakly_canonical(iterator->path());
                                if (explicitManifests.contains(manifestPath)) continue;
                                const auto packageAuthored = ParseAuthoredManifest(manifestPath);
                                loaded.diagnostics.insert(loaded.diagnostics.end(), packageAuthored.diagnostics.begin(),
                                                          packageAuthored.diagnostics.end());
                                if (!packageAuthored.Succeeded()) continue;
                                const auto *package = std::get_if<AuthoredPackageManifest>(&*packageAuthored.value);
                                if (package == nullptr) continue;
                                releasesBySource[sourceName].push_back(
                                    DirectoryPackageRelease{.name = package->name,
                                                            .manifest = manifestPath,
                                                            .root = manifestPath.parent_path(),
                                                            .nativeIdentity = package->name,
                                                            .nativeVersion = package->version,
                                                            .revision = "workspace",
                                                            .integrity = Sha256Fingerprint(ReadText(manifestPath)),
                                                            .artifactIdentity = package->name + '@' + package->version,
                                                            .hermetic = false});
                                localRoots.try_emplace(package->name + '@' + package->version,
                                                       manifestPath.parent_path());
                            }
                            if (enumerationError)
                                loaded.diagnostics.push_back(ManifestDiagnostic{
                                    .code = "NGIN7001",
                                    .message = "cannot enumerate Directory PackageProvider Source '" + sourceName +
                                               "': " + enumerationError.message(),
                                    .source = source.source});
                        }
                        for (auto &[sourceName, releases] : releasesBySource)
                            if (!releases.empty())
                                providers.push_back(
                                    std::make_unique<DirectoryPackageProvider>(sourceName, std::move(releases)));
                        for (const auto &[sourceName, source] : workspace.value->packageSources)
                            if (source.kind != "Directory")
                                providers.push_back(
                                    std::make_unique<UnavailablePackageProvider>(source.kind, sourceName));
                        for (const auto &[name, constraint] : workspace.value->centralVersions)
                            central[name].push_back(constraint);
                        for (const auto &[name, binding] : workspace.value->packageBindings)
                            packageSourceBindings.emplace(name, binding.sourceName);
                        for (const auto &preference : workspace.value->capabilityPreferences)
                        {
                            if (preference.operatingSystem.has_value() &&
                                *preference.operatingSystem != selection.target.operatingSystem)
                                continue;
                            if (preference.architecture.has_value() &&
                                *preference.architecture != selection.target.architecture)
                                continue;
                            if (preference.configuration.has_value() &&
                                *preference.configuration != selection.configuration.name)
                                continue;
                            if (const auto [existing, inserted] = capabilityPreferences.emplace(
                                    preference.name, preference.provider);
                                !inserted && existing->second != preference.provider)
                                throw std::runtime_error("matching capability preferences conflict for '" +
                                                         preference.name + "'");
                        }
                    }
                }
            }
            loaded.workspaceRoot = workspaceRoot;
            if (arguments.profile && !foundWorkspace)
            {
                if (*arguments.profile != "Debug" && *arguments.profile != "Release")
                    throw std::runtime_error("unknown Profile '" + *arguments.profile + "'; available profiles: Debug, Release");
                if (requested.configuration && requested.configuration != arguments.profile)
                    throw std::runtime_error("configuration conflicts with selected profile");
                selection.configuration.name = *arguments.profile;
            }
            if (!foundWorkspace)
            {
                if (requested.target && *requested.target != "host" && *requested.target != "native")
                    throw std::runtime_error("unknown platform '" + *requested.target + "'");
                if (requested.toolchain && *requested.toolchain != "auto")
                    throw std::runtime_error("unknown toolchain '" + *requested.toolchain + "'");
                if (requested.configuration && *requested.configuration != "Debug" && *requested.configuration != "Release")
                    throw std::runtime_error("unknown configuration '" + *requested.configuration + "'");
                selection.target = HostTarget();
                if (selection.configuration.name == "Release")
                    selection.configuration = Configuration{.name = "Release", .optimization = "Speed",
                                                            .debugSymbols = false, .linkTimeOptimization = true};
            }
            const auto host = HostTarget();
            if (selection.target.name == "host" || selection.target.operatingSystem == "host")
                selection.target.operatingSystem = host.operatingSystem;
            if (selection.target.name == "host" || selection.target.architecture == "host")
                selection.target.architecture = host.architecture;
            if (selection.toolchain.compiler.empty() || selection.toolchain.compiler == "default")
                selection.toolchain.compiler = DefaultToolchain().compiler;
            for (const auto &[name, authoredValue] : requested.options)
            {
                if (!project.value->options.contains(name) &&
                    (isReferenced || !RequestedSelection(arguments).options.contains(name))) continue;
                if (!project.value->options.contains(name))
                    throw std::runtime_error("unknown project Option '" + name + "'");
                const auto parsed = ParseOptionValue(project.value->options.at(name), authoredValue);
                if (!parsed.Succeeded()) throw std::runtime_error(parsed.diagnostics[0].message);
                selection.options[name] = *parsed.value;
            }
            if (command == "explain" && !arguments.positional.empty())
                loaded.fileRules = ExplainFileRules(*project.value, selection,
                    fs::path{arguments.positional.front()}.lexically_normal().generic_string());
            CanonicalValue::Object options{};
            for (const auto &[name, value] : selection.options) options.emplace(name, CanonicalOptionValue(value));
            const auto compilerOverride = selection.toolchain.compiler == "default" && !selection.toolchain.toolchainFile
                ? std::getenv("CXX") : nullptr;
            const auto variant = CanonicalFingerprint("BuildDirectory", {
                {"environmentCompiler", compilerOverride ? compilerOverride : ""},
                {"project", projectPath.generic_string()},
                {"configuration", selection.configuration.name}, {"optimization", selection.configuration.optimization},
                {"debugSymbols", selection.configuration.debugSymbols}, {"lto", selection.configuration.linkTimeOptimization},
                {"targetName", selection.target.name}, {"toolchainName", selection.toolchain.name},
                {"target", CanonicalTargetIdentity(selection.target)}, {"toolchain", CanonicalToolchainIdentity(selection.toolchain)},
                {"workspace", workspacePath.value_or(fs::path{}).generic_string()},
                {"options", std::move(options)}});
            const fs::path outputRoot = arguments.outputRoot ? fs::absolute(*arguments.outputRoot) : workspaceRoot / ".ngin/build";
            loaded.outputDirectory = arguments.outputPath ? fs::weakly_canonical(fs::absolute(*arguments.outputPath))
                : outputRoot / (projectPath.stem().string() + "-" + variant.substr(7, 20));
            loaded.selection = selection;
            loaded.selectedInputs = requested;
            if (command == "context") return;
            loaded.selectedRun = requested.run ? requested.run : loaded.workspaceDefaults.run;
            std::vector<const PackageProvider *> providerViews{};
            for (const auto &provider : providers) providerViews.push_back(provider.get());
            auto hostSelection = selection;
            hostSelection.target = host;
            if (selection.target.operatingSystem != host.operatingSystem || selection.target.architecture != host.architecture)
            {
                hostSelection.toolchain = DefaultToolchain();
                if (const auto *compiler = std::getenv("CXX_FOR_BUILD")) hostSelection.toolchain.compiler = compiler;
            }
            auto refined = ApplyProjectRefinements(*project.value, selection);
            if (!refined.Succeeded())
            {
                loaded.diagnostics.insert(loaded.diagnostics.end(), refined.diagnostics.begin(), refined.diagnostics.end());
                return;
            }
            input.request = SemanticResolutionRequest{.project = std::move(*refined.value),
                                          .projectDirectory = projectPath.parent_path(),
                                          .workspaceRoot = workspaceRoot,
                                          .targetSelection = selection,
                                          .hostSelection = hostSelection,
                                          .packageProviders = std::move(providerViews),
                                          .centralVersions = std::move(central),
                                          .packageSourceBindings = std::move(packageSourceBindings),
                                          .capabilityPreferences = std::move(capabilityPreferences),
                                          .dependencyContexts = DependencyContextsForCommand(command),
                                          .actionKinds = ActionKindsForCommand(command),
                                          .targetCaseInsensitive = selection.target.operatingSystem == "windows",
                                          .allowSymlinks = allowSymlinks,
                                          .providerIntegrityRequired = providerIntegrityRequired,
                                          .allowNonHermeticProviders = allowNonHermeticProviders};
            for (const auto &dependency : input.request.project.dependencies)
            {
                const auto *reference = std::get_if<ProjectDependencyRequest>(&dependency);
                if (!reference || !input.request.dependencyContexts.contains(reference->context)) continue;
                fs::path referencedPath{};
                if (reference->path.has_value())
                    referencedPath = fs::weakly_canonical(projectPath.parent_path() / reference->path->value);
                else if (const auto discovered = workspaceProjects.find(reference->name);
                         discovered != workspaceProjects.end())
                    referencedPath = fs::weakly_canonical(discovered->second);
                else
                {
                    loaded.diagnostics.push_back(ManifestDiagnostic{
                        .code = "NGIN3005",
                        .message = "Project dependency '" + reference->name + "' needs Path or workspace discovery",
                        .source = reference->source});
                    continue;
                }
                if (!fs::is_regular_file(referencedPath))
                {
                    loaded.diagnostics.push_back(ManifestDiagnostic{
                        .code = "NGIN3005",
                        .message = "Project dependency manifest is missing: " + referencedPath.string(),
                        .source = reference->source});
                    continue;
                }
                input.references.emplace_back(*reference, std::move(referencedPath));
            }
        }

        auto ResolveClosure(const fs::path &entryPath, const CliArguments &arguments, const std::string_view command,
                            std::set<fs::path> &ancestry, const ResolvedDependencyLock *lock) -> std::shared_ptr<LoadedComposition>
        {
            std::map<fs::path, ProjectInput> inputs{};
            std::vector<ProjectInput *> postorder{};
            const auto collect = [&](const auto &visit, const fs::path &path) -> std::shared_ptr<LoadedComposition> {
                auto [position, inserted] = inputs.try_emplace(path);
                auto &input = position->second;
                auto &product = *input.product;
                if (!inserted) return input.product;
                LoadProjectInput(input, path, arguments, command, !ancestry.empty());
                product.lockConsumer = entryPath.lexically_relative(product.workspaceRoot).generic_string() + "::" +
                                       path.lexically_relative(product.workspaceRoot).generic_string();
                if (lock)
                {
                    auto &pins = input.request.lockedPackages.emplace();
                    for (const auto &entry : lock->Data().packages)
                        if (entry.consumers.contains(product.lockConsumer))
                            if (!pins.emplace(std::pair{entry.coordinate.name, entry.context}, entry.coordinate).second)
                                throw std::runtime_error("ambiguous locked package in " + input.request.project.name);
                }
                ancestry.insert(path);
                for (const auto &[reference, childPath] : input.references)
                {
                    if (ancestry.contains(childPath))
                    {
                        product.diagnostics.push_back({.code = "NGIN3006", .message = "Project dependency cycle reaches '" +
                                                       reference.name + "'", .source = reference.source});
                        continue;
                    }
                    const bool linked = reference.context == DependencyContext::Target;
                    auto child = linked ? visit(visit, childPath) : ResolveClosure(childPath, arguments, command, ancestry, lock);
                    product.diagnostics.insert(product.diagnostics.end(), child->diagnostics.begin(), child->diagnostics.end());
                    if (std::ranges::find(child->diagnostics, ManifestDiagnosticSeverity::Error, &ManifestDiagnostic::severity) !=
                        child->diagnostics.end()) continue;
                    const auto &childName = linked ? inputs.at(childPath).request.project.name : child->graph->Data().product.name;
                    if (childName != reference.name)
                    {
                        product.diagnostics.push_back({.code = "NGIN3005", .message = "Project dependency Name '" + reference.name +
                                                       "' does not match referenced Project '" + childName + "'", .source = reference.source});
                        continue;
                    }
                    if (linked)
                    {
                        const auto &target = inputs.at(childPath).request.project;
                        if (target.artifactKind != ProductArtifactKind::Library || target.libraryKind == LibraryKind::Plugin)
                        {
                            product.diagnostics.push_back({.code = "NGIN3005", .message = "target Project dependency '" +
                                                           reference.name + "' must produce a Library", .source = reference.source});
                            continue;
                        }
                    }
                    product.projectReferences.push_back({.name = reference.name, .context = reference.context,
                                                         .path = childPath, .composition = std::move(child)});
                }
                ancestry.erase(path);
                postorder.push_back(&input);
                return input.product;
            };

            auto root = collect(collect, entryPath);
            if (command == "context" || std::ranges::find(root->diagnostics, ManifestDiagnosticSeverity::Error,
                                                         &ManifestDiagnostic::severity) != root->diagnostics.end()) return root;
            std::vector<SemanticResolutionRequest> requests{};
            for (auto it = postorder.rbegin(); it != postorder.rend(); ++it)
                requests.push_back(std::move((*it)->request));
            auto resolution = ResolveLinkedCompositions(std::move(requests));
            if (!resolution.diagnostics.empty())
            {
                root->diagnostics = std::move(resolution.diagnostics);
                return root;
            }
            // Complete the dependencies first so every parent edge identifies its final child graph.
            for (auto *input : postorder)
            {
                auto &product = *input->product;
                auto resolved = std::move(resolution.products.back());
                resolution.products.pop_back();
                product.cmake = std::move(resolved.cmakeIntegrations);
                product.navigation = std::move(resolved.navigation);
                product.pluginArtifacts = std::move(resolved.pluginArtifacts);
                for (const auto &package : resolved.graph->Data().packages)
                    if (const auto found = input->localRoots.find(package.coordinate.name + '@' + package.coordinate.exactVersion);
                        found != input->localRoots.end())
                        product.packageRoots.emplace(package.identity, found->second);
                // A package can activate a deployment-only product. Resolve it
                // after export selection, in its own linkage closure. Its
                // dependencies, actions and stage files still belong to it.
                for (const auto &plugin : resolved.graph->Data().plugins)
                {
                    if (plugin.product.empty()) continue;
                    const auto [first, last] = input->workspaceProjects.equal_range(plugin.product);
                    const auto description = "Plugin '" + plugin.exportName + "' Product '" + plugin.product + "'";
                    if (first == last)
                        throw std::runtime_error(description + " is missing from workspace discovery");
                    if (std::next(first) != last)
                        throw std::runtime_error(description + " is ambiguous in workspace discovery");
                    auto chain = ancestry;
                    chain.insert(product.manifest);
                    if (chain.contains(first->second))
                        throw std::runtime_error(description + " creates a deployment cycle");
                    auto child = ResolveClosure(first->second, arguments, command, chain, lock);
                    root->diagnostics.insert(root->diagnostics.end(), child->diagnostics.begin(), child->diagnostics.end());
                    if (!child->graph || std::ranges::find(child->diagnostics, ManifestDiagnosticSeverity::Error,
                                                          &ManifestDiagnostic::severity) != child->diagnostics.end())
                        return root;
                    const auto &target = child->graph->Data();
                    if (target.product.name != plugin.product || target.product.libraryKind != LibraryKind::Plugin)
                        throw std::runtime_error(description + " must produce a Library with Kind=Plugin");
                    const auto &selection = resolved.graph->Data().selection;
                    if (target.selection.targetOperatingSystem != selection.targetOperatingSystem ||
                        target.selection.targetArchitecture != selection.targetArchitecture ||
                        target.selection.configuration != selection.configuration ||
                        target.selection.compiler != selection.compiler || target.selection.runtimeLibrary != selection.runtimeLibrary)
                        throw std::runtime_error(description + " has an incompatible build selection");
                    product.projectReferences.push_back({.name = plugin.product, .pluginIdentity = plugin.identity,
                                                         .path = first->second, .composition = std::move(child)});
                }
                if (product.projectReferences.empty())
                    product.graph = std::move(resolved.graph);
                else
                {
                    auto data = resolved.graph->Data();
                    for (const auto &reference : product.projectReferences)
                    {
                        if (!reference.pluginIdentity.empty())
                        {
                            const auto &plugin = *std::ranges::find(data.plugins, reference.pluginIdentity, &GraphPlugin::identity);
                            data.edges.push_back({.identity = "PluginProduct:" + plugin.identity,
                                                  .from = plugin.identity,
                                                  .to = "Project:" + plugin.product + '@' + reference.composition->graph->CompositionIdentity(),
                                                  .kind = "PluginProduct", .context = "Target", .provenance = plugin.provenance});
                            continue;
                        }
                        for (auto &edge : data.edges)
                            if (edge.kind == "ProjectDependency" && edge.to == "Project:" + reference.name)
                                edge.to += '@' + reference.composition->graph->CompositionIdentity();
                    }
                    product.graph.emplace(std::move(data));
                }
            }
            return root;
        }

        auto IndexApplication(const std::shared_ptr<const LoadedComposition> &root) -> ApplicationProducts
        {
            ApplicationProducts products{};
            const auto visit = [&](const auto &self, const std::shared_ptr<const LoadedComposition> &product) -> void {
                if (!products.emplace(product->graph->CompositionIdentity(), product).second) return;
                for (const auto &reference : product->projectReferences) self(self, reference.composition);
            };
            visit(visit, root);
            return products;
        }

        [[nodiscard]] auto CreateCompositionDependencyLock(const LoadedComposition &composition) -> ResolvedDependencyLock
        {
            std::map<std::string, DependencyLockEntry, std::less<>> entries{};
            std::set<std::string> visited{};
            const auto collect = [&](const auto &self, const LoadedComposition &product) -> void {
                if (!visited.insert(product.lockConsumer).second) return;
                const auto lock = CreateDependencyLock(*product.graph);
                for (const auto &entry : lock.Data().packages)
                    entries.try_emplace(entry.packageInstance, entry).first->second.consumers.insert(product.lockConsumer);
                for (const auto &ref : product.projectReferences) self(self, *ref.composition);
            };
            collect(collect, composition);
            DependencyLockData data{};
            for (auto &[_, entry] : entries) data.packages.push_back(std::move(entry));
            return ResolvedDependencyLock{std::move(data)};
        }

        auto LockSelection(const LoadedComposition &product) -> std::string
        {
            const auto &s = product.selection;
            return CanonicalFingerprint("LockSelection", {{"selection", CanonicalSelection(s)},
                {"target", s.target.name}, {"toolchain", CanonicalToolchainIdentity(s.toolchain)},
                {"toolchainName", s.toolchain.name == "default" ? "auto" : s.toolchain.name}});
        }

        [[nodiscard]] auto Resolve(const fs::path &projectPath, const CliArguments &arguments,
                                   const std::string_view command = "inspect") -> LoadedComposition
        {
            const auto lockPath = arguments.lockPath ? fs::path{*arguments.lockPath} : projectPath.parent_path() / "ngin.lock";
            std::optional<ResolvedDependencyLock> lock{};
            if (command != "update-lock" && command != "context")
            {
                if (fs::is_regular_file(lockPath))
                {
                    ProjectInput input{};
                    LoadProjectInput(input, projectPath, arguments, "context", false);
                    if (!input.product->diagnostics.empty()) return *input.product;
                    const auto selection = LockSelection(*input.product);
                    const auto sections = ReadProfileLocks(ReadText(lockPath));
                    std::string available{};
                    const auto preferred = arguments.profile.value_or(input.product->defaultProfile);
                    for (const auto &[name, section] : sections)
                    {
                        const bool declared = input.product->profiles.empty() ? name == "Debug" || name == "Release" :
                            std::ranges::contains(input.product->profiles, name, &Profile::name);
                        if (!declared) continue;
                        available += (available.empty() ? "" : ", ") + name;
                        if (arguments.profile && name != *arguments.profile) continue;
                        if (section.selection == selection)
                        {
                            if (name == preferred) { lock = section.lock; break; }
                            if (sections.contains(preferred) && sections.at(preferred).selection == selection) continue;
                            if (lock && lock->Fingerprint() != section.lock.Fingerprint())
                                throw std::runtime_error("multiple profiles match this selection; specify --profile");
                            lock = section.lock;
                        }
                    }
                    if (!lock) throw std::runtime_error("unlocked selection " + arguments.profile.value_or(input.product->selection.configuration.name) +
                                                        " (platform " + input.product->selection.target.name + ", toolchain " + input.product->selection.toolchain.name + ")" +
                                                        "; available lock profiles: " + available);
                }
                else if (arguments.lockPath) throw std::runtime_error("specified dependency lock is missing: " + lockPath.string());
            }
            std::set<fs::path> ancestry{};
            auto root = ResolveClosure(fs::weakly_canonical(projectPath), arguments, command, ancestry, lock ? &*lock : nullptr);
            if (!root->graph) return std::move(*root);
            // The index owns the immutable nodes used by every projection, including the build tree.
            auto application = std::make_shared<const ApplicationProducts>(IndexApplication(root));
            auto selected = *root;
            selected.application = std::move(application);
            if (lock)
            {
                const auto verified = VerifyDependencyLock(*lock, CreateCompositionDependencyLock(selected),
                                                           {.allowUnusedInstances = command != "verify-lock"});
                for (const auto &item : verified.invalidations)
                    selected.diagnostics.push_back({.code = "NGIN8002", .message = item.package + " " + item.field + ": " + item.reason});
                selected.locked = verified.reusable;
            }
            return selected;
        }

        [[nodiscard]] auto QuoteProcessArgument(const fs::path &value) -> std::string
        {
            const auto text = value.string();
            if (text.contains('"')) throw std::runtime_error("process path contains an unsupported quote");
            return '"' + text + '"';
        }

        [[nodiscard]] auto QuoteProcessArgument(const std::string &value) -> std::string
        {
            if (value.contains('"')) throw std::runtime_error("process argument contains an unsupported quote");
            return '"' + value + '"';
        }

        auto Execute(const std::string &command) -> void
        {
            const auto result = std::system(command.c_str());
            if (result != 0) throw std::runtime_error("process failed with exit code " + std::to_string(result));
        }

        struct CapturedExecution
        {
            int exitCode{};
            std::string output{};
        };

        [[nodiscard]] auto ExecuteCaptured(const std::string &command, const fs::path &logPath) -> CapturedExecution
        {
            fs::create_directories(logPath.parent_path());
            const auto redirected = command + " > " + QuoteProcessArgument(logPath) + " 2>&1";
            const auto result = std::system(redirected.c_str());
            return CapturedExecution{.exitCode = result, .output = ReadText(logPath)};
        }

        auto ExecuteQuietly(const std::string &command, const fs::path &logPath) -> void
        {
            const auto result = ExecuteCaptured(command, logPath);
            if (result.exitCode == 0) return;
            std::cerr << result.output;
            throw std::runtime_error("process failed with exit code " + std::to_string(result.exitCode));
        }

#if defined(_WIN32)
        [[nodiscard]] auto QuoteWindowsArgument(const std::wstring &value) -> std::wstring
        {
            std::wstring result{L'"'};
            std::size_t slashes = 0;
            for (const auto character : value)
            {
                if (character == L'\\')
                {
                    ++slashes;
                    continue;
                }
                if (character == L'"')
                {
                    result.append(slashes * 2 + 1, L'\\');
                    result += L'"';
                    slashes = 0;
                    continue;
                }
                result.append(slashes, L'\\');
                slashes = 0;
                result += character;
            }
            result.append(slashes * 2, L'\\');
            result += L'"';
            return result;
        }
#endif

        auto ExecuteProcess(const std::string &executable, const std::vector<std::string> &arguments,
                            const std::optional<fs::path> &workingDirectory,
                            const std::map<std::string, std::string, std::less<>> &environment,
                            const std::optional<std::int64_t> timeoutSeconds = std::nullopt) -> void
        {
#if defined(_WIN32)
            struct EnvironmentSnapshot
            {
                std::wstring name{};
                std::optional<std::wstring> value{};
            };
            std::vector<EnvironmentSnapshot> snapshots{};
            for (const auto &[name, value] : environment)
            {
                const auto wideName = fs::path{name}.wstring();
                const auto required = GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
                std::optional<std::wstring> previous{};
                if (required != 0)
                {
                    std::wstring buffer(required, L'\0');
                    const auto written = GetEnvironmentVariableW(wideName.c_str(), buffer.data(), required);
                    buffer.resize(written);
                    previous = std::move(buffer);
                }
                snapshots.push_back(EnvironmentSnapshot{.name = wideName, .value = std::move(previous)});
                const auto wideValue = fs::path{value}.wstring();
                if (!SetEnvironmentVariableW(wideName.c_str(), wideValue.c_str()))
                    throw std::runtime_error("failed to set process environment variable '" + name + "'");
            }
            const auto restoreEnvironment = [&] {
                for (const auto &snapshot : snapshots)
                    SetEnvironmentVariableW(snapshot.name.c_str(),
                                            snapshot.value.has_value() ? snapshot.value->c_str() : nullptr);
            };

            std::wstring commandLine = QuoteWindowsArgument(fs::path{executable}.wstring());
            for (const auto &argument : arguments)
                commandLine += L' ' + QuoteWindowsArgument(fs::path{argument}.wstring());
            std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
            mutableCommand.push_back(L'\0');
            const auto wideDirectory = workingDirectory.has_value() ? workingDirectory->wstring() : std::wstring{};
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            PROCESS_INFORMATION process{};
            const auto created =
                CreateProcessW(nullptr, mutableCommand.data(), nullptr, nullptr, TRUE, 0, nullptr,
                               workingDirectory.has_value() ? wideDirectory.c_str() : nullptr, &startup, &process);
            const auto createError = created ? ERROR_SUCCESS : GetLastError();
            restoreEnvironment();
            if (!created)
                throw std::runtime_error("failed to start process '" + executable + "' (Win32 " +
                                         std::to_string(createError) + ")");

            const auto timeout =
                timeoutSeconds.has_value()
                    ? static_cast<DWORD>(std::min<std::int64_t>(*timeoutSeconds * 1000, INFINITE - 1ULL))
                    : INFINITE;
            const auto waited = WaitForSingleObject(process.hProcess, timeout);
            if (waited == WAIT_TIMEOUT)
            {
                TerminateProcess(process.hProcess, 124);
                WaitForSingleObject(process.hProcess, INFINITE);
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
                throw std::runtime_error("process timed out after " + std::to_string(*timeoutSeconds) + " seconds");
            }
            DWORD exitCode = 1;
            const auto readExit = GetExitCodeProcess(process.hProcess, &exitCode);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            if (!readExit || exitCode != 0)
                throw std::runtime_error("process failed with exit code " + std::to_string(exitCode));
#else
            const auto child = fork();
            if (child < 0) throw std::runtime_error("failed to fork process '" + executable + "'");
            if (child == 0)
            {
                if (workingDirectory.has_value() && chdir(workingDirectory->c_str()) != 0) _exit(126);
                for (const auto &[name, value] : environment) setenv(name.c_str(), value.c_str(), 1);
                std::vector<std::string> storage{};
                storage.reserve(arguments.size() + 1);
                storage.push_back(executable);
                storage.insert(storage.end(), arguments.begin(), arguments.end());
                std::vector<char *> argv{};
                argv.reserve(storage.size() + 1);
                for (auto &value : storage) argv.push_back(value.data());
                argv.push_back(nullptr);
                execvp(executable.c_str(), argv.data());
                _exit(127);
            }

            int status = 0;
            const auto deadline =
                timeoutSeconds.has_value()
                    ? std::optional{std::chrono::steady_clock::now() + std::chrono::seconds(*timeoutSeconds)}
                    : std::nullopt;
            while (waitpid(child, &status, WNOHANG) == 0)
            {
                if (deadline.has_value() && std::chrono::steady_clock::now() >= *deadline)
                {
                    kill(child, SIGKILL);
                    waitpid(child, &status, 0);
                    throw std::runtime_error("process timed out after " + std::to_string(*timeoutSeconds) + " seconds");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
                throw std::runtime_error("process failed with exit code " +
                                         std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : 128));
#endif
        }

        struct PreparedBuild
        {
            LoadedComposition composition{};
            BuildPlan build{};
            ActionPlan actions{};
            fs::path output{};
            fs::path generated{};
            fs::path binary{};
            std::vector<std::unique_ptr<PreparedBuild>> projectDependencies{};
        };

        [[nodiscard]] auto SafePathComponent(std::string value) -> std::string
        {
            for (auto &character : value)
                if (!std::isalnum(static_cast<unsigned char>(character)) && character != '_' && character != '.')
                    character = '_';
            return value;
        }

        [[nodiscard]] auto FilesHaveIdenticalBytes(const fs::path &left, const fs::path &right) -> bool
        {
            std::error_code error{};
            const auto leftSize = fs::file_size(left, error);
            if (error) return false;
            const auto rightSize = fs::file_size(right, error);
            if (error || leftSize != rightSize) return false;
            std::ifstream leftStream(left, std::ios::binary);
            std::ifstream rightStream(right, std::ios::binary);
            return leftStream && rightStream &&
                   std::equal(std::istreambuf_iterator<char>{leftStream}, std::istreambuf_iterator<char>{},
                              std::istreambuf_iterator<char>{rightStream});
        }

        [[nodiscard]] auto DerivePreparedBuild(LoadedComposition composition, const fs::path &projectPath,
                                               const std::string_view command, const fs::path &output,
                                               const fs::path &rootOutput, std::map<fs::path, std::string> &targets) -> PreparedBuild
        {
            const auto actionOutput = output / "actions";
            const auto actionContexts = output / "action-contexts";
            const auto host = HostTarget();
            const auto &selected = composition.graph->Data().selection;
            const auto crossCompiling = selected.targetOperatingSystem != host.operatingSystem ||
                                        selected.targetArchitecture != host.architecture;
            if (crossCompiling && !selected.toolchainFile.has_value())
                throw std::runtime_error("cross-compiling Target '" + selected.targetOperatingSystem + '-' +
                                         selected.targetArchitecture +
                                         "' requires a ToolchainFile in the selected Toolchain");
            auto plans = DeriveCMakePlans(*composition.graph, composition.cmake,
                                          CMakeAdapterContext{.generator = "Ninja",
                                                              .crossCompiling = crossCompiling,
                                                              .projectRoot = projectPath.parent_path().generic_string(),
                                                              .buildRoot = (rootOutput / "cmake").generic_string(),
                                                              .actionOutputRoot = actionOutput.generic_string(),
                                                              .actionContextRoot = actionContexts.generic_string(),
                                                              .actionKinds = ActionKindsForCommand(command)});
            if (PrintDiagnostics(plans.diagnostics, projectPath) != 0 || !plans.Succeeded())
                throw std::runtime_error("CMake plan derivation failed");

            auto references = std::move(composition.projectReferences);
            composition.projectReferences.clear();
            PreparedBuild prepared{.composition = std::move(composition),
                                   .build = std::move(*plans.build),
                                   .actions = std::move(*plans.actions),
                                   .output = output,
                                   .generated = output / "generated",
                                   .binary = rootOutput / "cmake"};
            for (auto &reference : references)
            {
                auto [target, inserted] = targets.try_emplace(reference.path);
                if (inserted)
                {
                    const auto childOutput = rootOutput / "projects" / SafePathComponent(reference.name);
                    auto child = std::make_unique<PreparedBuild>(
                        DerivePreparedBuild(*reference.composition, reference.path, command, childOutput, rootOutput, targets));
                    target->second = child->build.targetName;
                    prepared.projectDependencies.push_back(std::move(child));
                }
                if (!reference.pluginIdentity.empty())
                {
                    const auto &plugins = prepared.composition.graph->Data().plugins;
                    const auto &plugin = *std::ranges::find(plugins, reference.pluginIdentity, &GraphPlugin::identity);
                    prepared.build.items.push_back({.identity = "CMakePluginProduct:" + plugin.identity,
                                                    .graphIdentity = plugin.identity, .operation = "PluginDependency",
                                                    .value = target->second, .provenance = plugin.provenance});
                }
                else if (reference.context == DependencyContext::Target)
                {
                    const auto usage = DeriveProductInterface(prepared.composition.graph->Data());
                    const auto link = std::ranges::find_if(usage.links, [&](const InterfaceLink &item) {
                        return item.project && item.component == reference.name;
                    });
                    if (link == usage.links.end()) throw std::logic_error("missing resolved project link");
                    prepared.build.links.push_back({.identity = "CMakeProjectLink:" + reference.name,
                                                    .graphIdentity = link->graphIdentity, .targetName = target->second,
                                                    .visibility = link->visibility});
                }
            }
            std::ranges::sort(prepared.build.links, [](const BuildPlanLink &left, const BuildPlanLink &right) {
                const auto leftProject = left.identity.starts_with("CMakeProjectLink:");
                const auto rightProject = right.identity.starts_with("CMakeProjectLink:");
                if (leftProject != rightProject) return leftProject;
                return left.identity < right.identity;
            });
            std::ranges::sort(prepared.build.items, {}, &BuildPlanItem::identity);
            prepared.build.plan.identity = FingerprintBuildPlan(prepared.build);
            return prepared;
        }

        auto AuthorizeActions(PreparedBuild &prepared, const bool locked, const CliArguments &arguments,
                              const fs::path &projectPath) -> void
        {
            for (const auto &step : prepared.actions.steps)
            {
                const auto action = std::ranges::find(prepared.composition.graph->Data().actions, step.graphIdentity,
                                                      &GraphAction::identity);
                if (action == prepared.composition.graph->Data().actions.end())
                    throw std::runtime_error("ActionPlan references an unknown graph Action");
                const auto package = std::ranges::find(prepared.composition.graph->Data().packages,
                                                       action->packageInstance, &GraphPackageInstance::identity);
                if (package == prepared.composition.graph->Data().packages.end())
                    throw std::runtime_error("Action references an unknown host PackageInstance");
                PackageProviderResult provider{.coordinate = package->coordinate,
                                               .providerKind = package->providerKind,
                                               .nativeIdentity = package->providerIdentity,
                                               .nativeVersion = package->providerVersion,
                                               .revision = package->revision,
                                               .integrity = package->integrity,
                                               .artifactIdentity = package->artifactIdentity,
                                               .context = package->context,
                                               .hermetic = package->hermetic,
                                               .trust = package->trust,
                                               .signature = package->signature};
                if (const auto rootPath = prepared.composition.packageRoots.find(package->identity);
                    rootPath != prepared.composition.packageRoots.end())
                    provider.root = rootPath->second;
                ResolvedAction trustAction{.qualifiedAction = action->identity,
                                           .kind = action->kind,
                                           .hostInstance = PackageInstance{.providerResult = std::move(provider),
                                                                           .context = package->context,
                                                                           .compatibility = package->compatibility,
                                                                           .artifactOptions = package->artifactOptions,
                                                                           .identity = package->identity},
                                           .actionExport = action->actionExport,
                                           .toolExport = action->toolExport,
                                           .source = {}};
                ActionExecutionContext execution{.locked = locked, .nonInteractive = arguments.quiet || arguments.launchPlan};
                if (!trustAction.hostInstance.providerResult.root.empty())
                    execution.executableOrigin =
                        PortablePath{.value = trustAction.hostInstance.providerResult.root.generic_string(),
                                     .base = PortablePathBase::Workspace};
                auto explanation = EvaluateActionTrust(trustAction, prepared.composition.actionTrustPolicy, execution);
                if (PrintDiagnostics(explanation.diagnostics, projectPath) != 0)
                    throw std::runtime_error("Action trust validation failed for '" + action->identity + "'");
                if (explanation.decision == ActionTrustDecision::Confirm)
                {
                    std::cout << "Run Action " << action->identity << " from " << package->providerIdentity
                              << "? [y/N] " << std::flush;
                    std::string answer{};
                    std::getline(std::cin, answer);
                    if (answer != "y" && answer != "Y" && answer != "yes" && answer != "YES")
                        throw std::runtime_error("Action execution was not authorized");
                }
                else if (!explanation.Allowed())
                    throw std::runtime_error("Action execution denied for '" + action->identity +
                                             "': " + explanation.reason);
                if (!arguments.quiet && !arguments.launchPlan && arguments.format != "json")
                    std::cout << "Authorized Action " << action->identity << ": " << explanation.reason << '\n';
            }
            for (auto &child : prepared.projectDependencies)
                AuthorizeActions(*child, locked, arguments, child->composition.projectDirectory);
        }

        [[nodiscard]] auto PrepareBuild(const fs::path &root, const CliArguments &arguments,
                                        const std::string_view command) -> PreparedBuild
        {
            const auto projectPath = FindProject(root, arguments);
            auto composition = Resolve(projectPath, arguments, command);
            if (PrintDiagnostics(composition.diagnostics, projectPath) != 0 || !composition.graph)
                throw std::runtime_error("composition resolution failed");
            const auto output = composition.outputDirectory;
            const bool locked = composition.locked;
            if (!locked && composition.providerLockRequired &&
                     !CreateCompositionDependencyLock(composition).Data().packages.empty())
                throw std::runtime_error("workspace PackageProvider policy requires a "
                                         "dependency lock; run 'ngin package lock'");
            std::map<fs::path, std::string> targets{};
            auto prepared = DerivePreparedBuild(std::move(composition), projectPath, command, output, output, targets);
            AuthorizeActions(prepared, locked, arguments, projectPath);
            return prepared;
        }

        auto SelectActionInputs(PreparedBuild &prepared, const std::vector<std::string> &requestedFiles) -> bool
        {
            bool matched = false;
            std::set<fs::path> requested{};
            for (const auto &file : requestedFiles) requested.insert(fs::weakly_canonical(file));
            for (auto &child : prepared.projectDependencies)
                matched = SelectActionInputs(*child, requestedFiles) || matched;
            for (auto step = prepared.actions.steps.begin(); step != prepared.actions.steps.end();)
            {
                const auto available = step->inputs;
                std::erase_if(step->inputs, [&](const ActionFile &input) {
                    return !requested.contains(fs::weakly_canonical(input.path));
                });
                if (step->inputs.empty())
                {
                    const auto requestedHeader = std::ranges::find_if(requested, [](const fs::path &file) {
                        const auto extension = file.extension().string();
                        return extension == ".h" || extension == ".hh" || extension == ".hpp" ||
                               extension == ".hxx";
                    });
                    if (requestedHeader != requested.end() && !available.empty())
                    {
                        const auto distance = [&](const ActionFile &input) {
                            const auto relative = fs::path{input.path}.parent_path().lexically_relative(requestedHeader->parent_path());
                            return static_cast<std::size_t>(std::distance(relative.begin(), relative.end()));
                        };
                        step->inputs = {*std::ranges::min_element(available, {}, distance)};
                    }
                }
                if (step->inputs.empty())
                {
                    step = prepared.actions.steps.erase(step);
                    continue;
                }
                matched = true;
                ++step;
            }
            prepared.actions.plan.identity = FingerprintActionPlan(prepared.actions);
            return matched;
        }

        [[nodiscard]] auto GenerateActionContext(const PreparedBuild &prepared, const ActionPlanStep &step)
            -> std::string
        {
            std::ostringstream out{};
            const auto &selection = prepared.composition.graph->Data().selection;
            out << "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                << "<GeneratorContext Version=\"1\" Generator=\"" << EscapeXml(step.graphIdentity) << "\" Project=\""
                << EscapeXml(prepared.composition.graph->Data().product.name) << "\" Configuration=\""
                << EscapeXml(selection.configuration) << "\" OperatingSystem=\""
                << EscapeXml(selection.targetOperatingSystem) << "\" Architecture=\""
                << EscapeXml(selection.targetArchitecture) << "\" ProjectDir=\""
                << EscapeXml(prepared.composition.projectDirectory.generic_string()) << "\" OutputDir=\""
                << EscapeXml(prepared.output.generic_string()) << "\" GeneratedDir=\""
                << EscapeXml((prepared.output / "actions").generic_string()) << "\" CompilationDatabaseDir=\""
                << EscapeXml(prepared.binary.generic_string()) << "\" LanguageStandard=\""
                << EscapeXml(prepared.build.languageStandard) << "\">\n";
            out << "  <Sources>\n";
            for (const auto &input : step.inputs)
            {
                out << "    <File Path=\"" << EscapeXml(input.path) << "\" Role=\"" << ActionFileKindName(input.kind) << "\" />\n";
            }
            out << "  </Sources>\n  <IncludeDirectories>\n";
            std::set<std::string, std::less<>> includeDirectories{};
            for (const auto &input : step.inputs)
                includeDirectories.insert(fs::path{input.path}.parent_path().generic_string());
            for (const auto &directory : includeDirectories)
                out << "    <IncludeDirectory Path=\"" << EscapeXml(directory) << "\" />\n";
            out << "  </IncludeDirectories>\n  <Arguments>\n";
            for (const auto &argument : step.arguments)
                out << "    <Argument Value=\"" << EscapeXml(argument) << "\" />\n";
            out << "  </Arguments>\n  <Options>\n";
            for (const auto &[name, value] : step.options)
                out << "    <Option Name=\"" << EscapeXml(name) << "\" Value=\"" << EscapeXml(value) << "\" />\n";
            out << "  </Options>\n  <Outputs>\n";
            for (const auto &output : step.outputs)
                out << "    <Generated Path=\"" << EscapeXml(output.path) << "\" Role=\"" << ActionFileKindName(output.kind) << "\" />\n";
            out << "  </Outputs>\n</GeneratorContext>\n";
            return out.str();
        }

        auto PrepareIsolatedPackages(const PreparedBuild &prepared, std::set<fs::path> &installed, const bool quietOutput,
                                     const fs::path &buildRoot, bool host, const std::string &configurePrefix) -> void
        {
            for (const auto &package : prepared.build.packages)
            {
                if (package.kind != CMakeIntegrationKind::Isolated || package.nativeHostBuild != host) continue;
                const auto binary = buildRoot / package.binaryDirectory;
                if (!installed.insert(binary).second) continue;
                const auto install = buildRoot / package.installedPrefix;
                auto configure = configurePrefix + " -S " + QuoteProcessArgument(package.source) + " -B " +
                                 QuoteProcessArgument(binary) +
                                 " -G Ninja -DCMAKE_BUILD_TYPE=" + QuoteProcessArgument(prepared.build.configuration) +
                                 " -DCMAKE_INSTALL_PREFIX=" + QuoteProcessArgument(install);
                if (!host && prepared.build.toolchainFile)
                    configure += " -DCMAKE_TOOLCHAIN_FILE=" + QuoteProcessArgument(*prepared.build.toolchainFile);
                for (const auto &cache : package.cache)
                    configure += " -D" + cache.name + ':' + cache.type + '=' + QuoteProcessArgument(cache.value);
                if (quietOutput)
                {
                    ExecuteQuietly(configure, prepared.output / "diagnostics/isolated-configure.log");
                    ExecuteQuietly("cmake --build " + QuoteProcessArgument(binary) + " --target install",
                                   prepared.output / "diagnostics/isolated-build.log");
                }
                else
                {
                    Execute(configure);
                    Execute("cmake --build " + QuoteProcessArgument(binary) + " --target install");
                }
            }
        }

        auto Configure(PreparedBuild &prepared, const bool quietOutput = false, const bool force = false) -> void
        {
            fs::create_directories(prepared.generated);
            std::vector<CMakeProductPlan> products{};
            std::map<std::string, const PreparedBuild *> visited{};
            const auto collect = [&](const auto &self, const PreparedBuild &node) -> void {
                if (!visited.emplace(node.build.targetName, &node).second)
                {
                    throw std::runtime_error("multiple projects produce target " + node.build.targetName);
                }
                for (const auto &child : node.projectDependencies) self(self, *child);
                for (const auto &action : node.actions.steps)
                {
                    for (const auto &output : action.outputs) fs::create_directories(fs::path{output.path}.parent_path());
                    fs::create_directories(action.workingDirectory);
                    if (!action.contextFile.empty()) (void)WriteTextIfChanged(action.contextFile, GenerateActionContext(node, action));
                }
                products.push_back({node.build, node.actions});
            };
            collect(collect, prepared);
            std::set<fs::path> installed{};
            const auto hostProject = GenerateHostToolsProject(products);
            if (!hostProject.empty())
            {
                const auto directory = prepared.output / "host-tools";
                const auto binary = directory / "cmake";
                const auto source = directory / "generated";
                fs::create_directories(source);
                const bool changed = WriteTextIfChanged(source / "CMakeLists.txt", hostProject);
                std::string prefix = "cmake -E env --unset=CMAKE_TOOLCHAIN_FILE --unset=CC --unset=CXX";
                if (const auto *compiler = std::getenv("CXX_FOR_BUILD"))
                    prefix += " " + QuoteProcessArgument(std::string{"CXX="} + compiler);
                prefix += " cmake";
                for (const auto &[_, node] : visited) PrepareIsolatedPackages(*node, installed, quietOutput, binary, true, prefix);
                const auto executeHost = [&](const std::string &command, std::string_view log) {
                    if (quietOutput) ExecuteQuietly(command, prepared.output / "diagnostics" / log);
                    else Execute(command);
                };
                if (force || changed || !fs::is_regular_file(binary / "CMakeCache.txt"))
                    executeHost(prefix + " -S " + QuoteProcessArgument(source) + " -B " + QuoteProcessArgument(binary) +
                                " -G Ninja -DCMAKE_BUILD_TYPE=" + QuoteProcessArgument(prepared.build.configuration),
                                "host-configure.log");
                executeHost("cmake --build " + QuoteProcessArgument(binary) + " --target ngin_host_tools", "host-build.log");
            }
            const auto cmakeSource = GenerateCMakeWorkspace(products);
            const auto sourceChanged = WriteTextIfChanged(prepared.generated / "CMakeLists.txt", cmakeSource);
            std::string configureState{};
            for (const auto &product : products)
                configureState += product.build.plan.identity + '\n' + product.actions.plan.identity + '\n';
            const auto statePath = prepared.output / ".ngin-configure-state";
            if (!force && !sourceChanged && fs::is_regular_file(prepared.binary / "CMakeCache.txt") &&
                fs::is_regular_file(prepared.binary / "compile_commands.json") && fs::is_regular_file(statePath) &&
                ReadText(statePath) == configureState)
            {
                if (!quietOutput) EmitEditorEvent("configure-skip", prepared.build.targetName);
                return;
            }
            if (!quietOutput) EmitEditorEvent("configure-start", prepared.build.targetName);
            for (const auto &[_, node] : visited) PrepareIsolatedPackages(*node, installed, quietOutput, prepared.binary, false, "cmake");
            auto command = "cmake -S " + QuoteProcessArgument(prepared.generated) + " -B " +
                           QuoteProcessArgument(prepared.binary) +
                           " -G Ninja -DCMAKE_BUILD_TYPE=" + QuoteProcessArgument(prepared.build.configuration) +
                           " -DCMAKE_EXPORT_COMPILE_COMMANDS=ON";
            if (std::ranges::none_of(products, [](const CMakeProductPlan &product) {
                    return std::ranges::any_of(product.build.items,
                        [](const BuildPlanItem &item) { return item.operation == "CxxModule"; });
                }))
                command += " -DCMAKE_CXX_SCAN_FOR_MODULES=OFF";
            if (prepared.build.toolchainFile.has_value())
                command += " -DCMAKE_TOOLCHAIN_FILE=" + QuoteProcessArgument(*prepared.build.toolchainFile);
            else if (!prepared.build.compiler.empty() && prepared.build.compiler != "default")
            {
                command += " -DCMAKE_CXX_COMPILER=" + QuoteProcessArgument(CompilerExecutable(prepared.build.compiler));
            }
            if (quietOutput)
                ExecuteQuietly(command, prepared.output / "diagnostics/configure.log");
            else
                Execute(command);
            WriteText(statePath, configureState);
            if (!quietOutput) EmitEditorEvent("configure-end", prepared.build.targetName);
        }

        auto Build(PreparedBuild &prepared, const bool quiet = false) -> void
        {
            Configure(prepared, quiet);
            if (prepared.build.targetKind == "InterfaceLibrary") return;
            if (!quiet) EmitEditorEvent("build-start", prepared.build.targetName);
            const auto command = "cmake --build " + QuoteProcessArgument(prepared.binary) + " --target " +
                                 QuoteProcessArgument(prepared.build.targetName);
            if (quiet) ExecuteQuietly(command, prepared.output / "diagnostics/build.log");
            else Execute(command);
            if (!quiet) EmitEditorEvent("build-end", prepared.build.targetName);
        }

        [[nodiscard]] auto TargetArtifact(const PreparedBuild &prepared, const std::string &target, bool linker = false) -> fs::path
        {
            const auto record = prepared.binary / "artifacts" / (target + (linker ? ".link.path" : ".path"));
            return fs::is_regular_file(record) ? fs::path{ReadText(record)} : fs::path{};
        }

        [[nodiscard]] auto ProductArtifact(const PreparedBuild &prepared, bool linker = false) -> fs::path
        {
            return TargetArtifact(prepared, prepared.build.targetName, linker);
        }

#if defined(_WIN32)
        // Inspect the file without loading code. The eventual host owns trust
        // and API compatibility checks.
        [[nodiscard]] auto IsWindowsPlugin(const fs::path &file, std::string_view architecture) -> bool
        {
            std::ifstream input(file, std::ios::binary);
            IMAGE_DOS_HEADER dos{};
            DWORD signature{};
            IMAGE_FILE_HEADER header{};
            if (!input.read(reinterpret_cast<char *>(&dos), sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
                dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || !input.seekg(dos.e_lfanew) ||
                !input.read(reinterpret_cast<char *>(&signature), sizeof(signature)) || signature != IMAGE_NT_SIGNATURE ||
                !input.read(reinterpret_cast<char *>(&header), sizeof(header)) || !(header.Characteristics & IMAGE_FILE_DLL))
                return false;
            if (architecture == "x64") return header.Machine == IMAGE_FILE_MACHINE_AMD64;
            if (architecture == "x86") return header.Machine == IMAGE_FILE_MACHINE_I386;
            if (architecture == "arm64") return header.Machine == IMAGE_FILE_MACHINE_ARM64;
            return true;
        }
#endif

        auto BindPluginArtifacts(const PreparedBuild &prepared, StagePlanBindings &bindings) -> void
        {
            bindings.pluginArtifacts = prepared.composition.pluginArtifacts;
            for (const auto &item : prepared.build.items)
                if (item.operation == "PluginDependency" &&
                    !bindings.pluginArtifacts.emplace(item.graphIdentity, TargetArtifact(prepared, item.value)).second)
                    throw std::runtime_error("ambiguous Plugin artifact for " + item.graphIdentity);
            const auto &data = prepared.composition.graph->Data();
            for (const auto &plugin : data.plugins)
            {
                const auto found = bindings.pluginArtifacts.find(plugin.identity);
                const auto description = "Plugin '" + plugin.exportName + "'";
                if (found == bindings.pluginArtifacts.end())
                    throw std::runtime_error(description + " requires Product or a CPS module location");
                const auto &file = found->second;
                if (!fs::is_regular_file(file))
                    throw std::runtime_error(description + " missing artifact: " + file.string());
                if (!bindings.allowSymlinks && fs::canonical(file) != fs::absolute(file).lexically_normal())
                    throw std::runtime_error(description + " cannot stage through a symlink: " + file.string());
#if defined(_WIN32)
                if (data.selection.targetOperatingSystem == "windows" && !IsWindowsPlugin(file, data.selection.targetArchitecture))
                    throw std::runtime_error(description + " incompatible Windows DLL for " + data.selection.targetArchitecture +
                                             ": " + file.string());
#endif
            }
        }

        struct PreparedStage
        {
            PreparedBuild build{};
            StagePlanBindings bindings{};
            StagePlan plan{};
        };

        auto AppendReferencedStageItems(const PreparedBuild &prepared, const fs::path &stageRoot, StagePlan &combined, bool installInterface)
            -> void
        {
            for (const auto &child : prepared.projectDependencies)
            {
                StagePlanBindings bindings{.projectRoot = child->composition.projectDirectory,
                                           .workspaceRoot = child->composition.workspaceRoot,
                                           .stageRoot = stageRoot,
                                           .packageRoots = child->composition.packageRoots,
                                           .targetCaseInsensitive =
                                               child->composition.graph->Data().selection.targetOperatingSystem ==
                                               "windows",
                                           .allowSymlinks = child->composition.allowSymlinks,
                                           .installInterface = installInterface, .generatedRoot = child->output / "actions",
                                           .importLibrary = ProductArtifact(*child, true)};
                const auto artifact = ProductArtifact(*child);
                if (fs::exists(artifact))
                    bindings.productArtifacts.emplace(child->composition.graph->Data().product.identity, artifact);
                BindPluginArtifacts(*child, bindings);
                auto stage = DeriveStagePlan(*child->composition.graph, bindings);
                if (PrintDiagnostics(stage.diagnostics, child->composition.projectDirectory) != 0 || !stage.Succeeded())
                    throw std::runtime_error("referenced Project StagePlan derivation failed");
                combined.items.insert(combined.items.end(), stage.plan->items.begin(), stage.plan->items.end());
                AppendReferencedStageItems(*child, stageRoot, combined, installInterface);
            }
        }

        [[nodiscard]] auto Stage(PreparedBuild prepared, const bool reuse = false, const bool quiet = false, const bool installInterface = false) -> PreparedStage
        {
            if (!reuse) Build(prepared, quiet);
            StagePlanBindings bindings{.projectRoot = prepared.composition.projectDirectory,
                                       .workspaceRoot = prepared.composition.workspaceRoot,
                                       .stageRoot = prepared.output / "stage",
                                       .packageRoots = prepared.composition.packageRoots,
                                       .targetCaseInsensitive =
                                           prepared.composition.graph->Data().selection.targetOperatingSystem ==
                                           "windows",
                                       .allowSymlinks = prepared.composition.allowSymlinks,
                                       .installInterface = installInterface, .generatedRoot = prepared.output / "actions",
                                       .importLibrary = ProductArtifact(prepared, true)};
            const auto artifact = ProductArtifact(prepared);
            if (fs::exists(artifact))
                bindings.productArtifacts.emplace(prepared.composition.graph->Data().product.identity, artifact);
            BindPluginArtifacts(prepared, bindings);
            auto stage = DeriveStagePlan(*prepared.composition.graph, bindings);
            if (PrintDiagnostics(stage.diagnostics, prepared.composition.projectDirectory) != 0 || !stage.Succeeded())
                throw std::runtime_error("StagePlan derivation failed");
            AppendReferencedStageItems(prepared, bindings.stageRoot, *stage.plan, installInterface);
            std::map<std::string, StagePlanItem, std::less<>> destinations{};
            for (const auto &item : stage.plan->items)
            {
                auto key = item.destination;
                if (bindings.targetCaseInsensitive)
                    std::ranges::transform(key, key.begin(), [](const unsigned char value) {
                        return static_cast<char>(std::tolower(value));
                    });
                const auto existing = destinations.find(key);
                if (existing != destinations.end() && existing->second.source != item.source)
                {
                    if (prepared.composition.stageCollision != WorkspaceStageCollisionPolicy::IdenticalBytes ||
                        !FilesHaveIdenticalBytes(existing->second.source, item.source))
                        throw std::runtime_error("StagePlan collision at '" + item.destination + "' between '" +
                                                 existing->second.owner + "' and '" + item.owner + "'");
                }
                destinations.try_emplace(std::move(key), item);
            }
            stage.plan->items.clear();
            for (auto &[_, item] : destinations) stage.plan->items.push_back(std::move(item));
            std::ranges::sort(stage.plan->items, {}, &StagePlanItem::identity);
            stage.plan->plan.identity = FingerprintStagePlan(*stage.plan);
            if (!reuse)
            {
                if (!quiet) EmitEditorEvent("stage-start", prepared.build.targetName);
                const auto executed = ExecuteStagePlan(*stage.plan);
                if (PrintDiagnostics(executed.diagnostics, prepared.composition.projectDirectory) != 0)
                    throw std::runtime_error("staging failed");
                if (!quiet) EmitEditorEvent("stage-end", prepared.build.targetName, {}, stage.plan->items.size());
            }
            else
            {
                const auto state = StageTransactionDirectory(bindings.stageRoot);
                if (!fs::is_directory(state) || fs::is_symlink(state) || fs::is_symlink(bindings.stageRoot))
                    throw std::runtime_error("missing verified stage layout; run ngin stage");
                ExclusiveFileLock reader(state / "lock");
                if (!fs::is_regular_file(state / "installed.plan") || ReadText(state / "installed.plan") != stage.plan->plan.identity)
                    throw std::runtime_error("stale stage plan; run ngin stage");
                std::set<fs::path> expected{};
                for (const auto &item : stage.plan->items)
                {
                    const auto file = bindings.stageRoot / item.destination;
                    if (item.symbolicArtifact || fs::is_symlink(file) || !FilesHaveIdenticalBytes(item.source, file))
                        throw std::runtime_error("stale stage layout: " + file.string() + "; run ngin stage");
                    for (auto path = file.lexically_normal(); path != bindings.stageRoot; path = path.parent_path())
                        expected.insert(path);
                }
                for (const auto &file : fs::recursive_directory_iterator(bindings.stageRoot))
                    if (file.is_symlink() || !expected.contains(file.path().lexically_normal()))
                        throw std::runtime_error("unexpected file in stage layout: " + file.path().string());
            }
            return PreparedStage{
                .build = std::move(prepared), .bindings = std::move(bindings), .plan = std::move(*stage.plan)};
        }

        template<typename Plan>
        auto PrintLaunchPlan(const Plan &plan, const fs::path &cwd, const std::vector<std::string> &args) -> int
        {
            if (!fs::is_regular_file(plan.executable))
                throw std::runtime_error("staged executable is missing: " + plan.executable);
            CanonicalValue::Array arguments{};
            for (const auto &argument : args) arguments.emplace_back(argument);
            CanonicalValue::Object environment{};
            for (const auto &[key, value] : plan.environment) environment.emplace(key, value);
            std::cout << SerializeCanonical(CanonicalValue::Object{
                {"kind", "NGIN.Launch"}, {"version", std::int64_t{1}}, {"program", plan.executable},
                {"cwd", cwd.generic_string()}, {"args", std::move(arguments)}, {"environment", std::move(environment)}}) << '\n';
            return 0;
        }
    } // namespace

    auto ParseCliArguments(const int argc, char **argv, const int first) -> CliArguments
    {
        CliArguments result{};
        const auto &spec = LookupCommand(argc, argv);
        const std::string command{spec.name};
        const auto allowed = " " + std::string(spec.options) + " " +
                             (spec.selection ? std::string(SelectionOptions) + " " : "");
        bool cmakeTarget = false;
        const auto value = [&](int &index, const std::string_view option) -> std::string {
            if (++index >= argc) throw std::runtime_error(std::string(option) + " requires a value");
            return argv[index];
        };
        for (int index = first; index < argc; ++index)
        {
            const std::string argument = argv[index];
            if (argument == "--")
            {
                if (command != "run" && command != "test" && command != "benchmark")
                    throw std::runtime_error(command + " does not accept process arguments");
                for (++index; index < argc; ++index) result.trailing.emplace_back(argv[index]);
                break;
            }
            if (argument.starts_with('-') && !allowed.contains(" " + (argument == "-q" ? "--quiet" : argument) + " "))
                throw std::runtime_error(command + " does not accept " + argument);
            if (argument == "--layout") result.layout = value(index, argument);
            else if (argument == "--source-root") result.sourceRoot = value(index, argument);
            else if (argument == "--header-root") result.headerRoot = value(index, argument);
            else if (argument == "--debugger") result.debugger = value(index, argument);
            else if (argument == "--output-root") result.outputRoot = value(index, argument);
            else if (argument == "--launch-plan") result.launchPlan = true;
            else if (argument == "--no-stage") result.noStage = true;
            else if (argument == "--project")
                result.projectPath = value(index, argument);
            else if (argument == "--workspace")
                result.workspacePath = value(index, argument);
            else if (argument == "--output")
                result.outputPath = value(index, argument);
            else if (argument == "--lock")
                result.lockPath = value(index, argument);
            else if (argument == "--against")
                result.againstPath = value(index, argument);
            else if (argument == "--format")
                result.format = value(index, argument);
            else if (argument == "--configuration")
                result.configuration = value(index, argument);
            else if (argument == "--configure-preset")
                result.configurePreset = value(index, argument);
            else if (argument == "--build-preset")
                result.buildPreset = value(index, argument);
            else if (argument == "--test-preset")
                result.testPreset = value(index, argument);
            else if (argument == "--platform" || argument == "--target")
            {
                if (result.target) throw std::runtime_error("choose one platform or build target");
                cmakeTarget = argument == "--target";
                result.target = value(index, argument);
            }
            else if (argument == "--toolchain")
                result.toolchain = value(index, argument);
            else if (argument == "--run")
                result.run = value(index, argument);
            else if (argument == "--profile")
                result.profile = value(index, argument);
            else if (argument == "--exact")
                result.exactVersion = value(index, argument);
            else if (argument == "--version")
                result.version = value(index, argument);
            else if (argument == "--at-least")
                result.atLeastVersion = value(index, argument);
            else if (argument == "--after")
                result.afterVersion = value(index, argument);
            else if (argument == "--at-most")
                result.atMostVersion = value(index, argument);
            else if (argument == "--before")
                result.beforeVersion = value(index, argument);
            else if (argument == "--export")
                result.exportSelections.push_back(value(index, argument));
            else if (argument == "--option")
                result.optionAssignments.push_back(value(index, argument));
            else if (argument == "--kind")
                result.actionKind = value(index, argument);
            else if (argument == "--intent")
                result.editorIntent = value(index, argument);
            else if (argument == "--item")
                result.editorItems.push_back(value(index, argument));
            else if (argument == "--from")
                result.fromPath = value(index, argument);
            else if (argument == "--to")
                result.toPath = value(index, argument);
            else if (argument == "--precondition")
                result.precondition = value(index, argument);
            else if (argument == "--package")
                result.packageName = value(index, argument);
            else if (argument == "--file")
                result.files.push_back(value(index, argument));
            else if (argument == "--test-name")
                result.tests.push_back(value(index, argument));
            else if (argument == "--quiet" || argument == "-q")
                result.quiet = true;
            else if (argument == "--check")
                result.check = true;
            else if (argument == "--effective")
                result.effective = true;
            else if (argument.starts_with('-'))
                throw std::runtime_error("unknown option: " + argument);
            else
                result.positional.push_back(argument);
        }
        if (cmakeTarget && (!result.projectPath || !IsCMakeProject(*result.projectPath)))
            throw std::runtime_error("--target selects a CMake build target. Use --platform for a native project");
        if (!cmakeTarget && result.target && result.projectPath && IsCMakeProject(*result.projectPath))
            throw std::runtime_error("--platform is a native project selection");
        if (result.positional.size() < spec.minPositionals || result.positional.size() > spec.maxPositionals)
            throw std::runtime_error("usage: ngin " + command + " " + std::string(spec.usage));
        if (command == "package add" || command == "package update" || command == "package remove")
            result.packageName = result.positional.front();
        if (result.format && *result.format != "json" &&
            !(*result.format == "text" && (command == "explain" || command == "diff" || command == "doctor" ||
                                           command == "package search")))
            throw std::runtime_error("unsupported output format for " + command + ": " + *result.format);
        if (result.outputRoot && result.outputPath)
            throw std::runtime_error("choose --output or --output-root");
        if ((result.configurePreset || result.buildPreset || result.testPreset || !result.tests.empty()) &&
            result.projectPath && fs::is_regular_file(*result.projectPath))
            throw std::runtime_error("CMake presets and test names require a CMake project directory");
        if (result.launchPlan && (std::string_view{argv[1]} != "run" && std::string_view{argv[1]} != "test"))
            throw std::runtime_error("--launch-plan requires run or test");
        return result;
    }

    auto FindProject(const fs::path &root, const CliArguments &arguments) -> fs::path
    {
        if (arguments.projectPath) return fs::weakly_canonical(*arguments.projectPath);
        std::vector<fs::path> found{};
        for (const auto &entry : fs::directory_iterator(root))
            if (entry.is_regular_file() && entry.path().extension() == ".nginproj") found.push_back(entry.path());
        if (found.size() != 1) throw std::runtime_error("select exactly one project with --project");
        return fs::weakly_canonical(found.front());
    }

    auto Doctor(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto operation = arguments.positional.empty() ? "build" : arguments.positional.front();
        if (operation != "build" && operation != "debug") throw std::runtime_error("doctor expects build or debug");
        bool ready = true;
        CanonicalValue::Array checks{};
        const auto check = [&](std::string id, bool ok, std::string message) {
            ready &= ok;
            if (arguments.format != "json") std::cout << (ok ? "OK   " : "FAIL ") << message << '\n';
            checks.emplace_back(CanonicalValue::Object{{"id", std::move(id)}, {"ok", ok}, {"message", std::move(message)}});
        };
        const auto tool = [&](const std::string &name) {
            const char *env = std::getenv("PATH");
            std::istringstream path{env ? env : ""};
            std::string directory;
#if defined(_WIN32)
            const auto executable = fs::path(name).has_extension() ? name : name + ".exe";
            constexpr char separator = ';';
#else
            const auto &executable = name;
            constexpr char separator = ':';
#endif
            while (std::getline(path, directory, separator))
            {
                const auto candidate = fs::path(directory) / executable;
                if (!fs::is_regular_file(candidate)) continue;
#ifndef _WIN32
                if (access(candidate.c_str(), X_OK) != 0) continue;
#endif
                check("tool", true, name + " found at " + candidate.string());
                return;
            }
            check("tool", false, "Install " + name + " or put it on PATH");
        };
        tool("cmake");
        try
        {
            const auto path = arguments.projectPath ? fs::weakly_canonical(*arguments.projectPath) : root;
            if (IsCMakeProject(path) && (arguments.projectPath || !fs::exists(root / "NGIN.ngin")))
            {
                const auto snapshot = InspectCMakeProject({.projectRoot = path, .workspaceManifest = arguments.workspacePath,
                    .configurePreset = arguments.configurePreset, .configuration = arguments.configuration});
                check("preset", arguments.configurePreset && !snapshot.buildDirectory.empty(), arguments.configurePreset ?
                    "Configure preset " + *arguments.configurePreset : "Select a CMake configure preset");
                for (const auto &diagnostic : snapshot.diagnostics) check("cmake", false, diagnostic);
                if (arguments.configurePreset && !snapshot.configured)
                    check("configure", false, "Configure the project before building");
                if (operation == "debug") check("launch", false, "CMake projects have no NGIN launch contract");
            }
            else
            {
                const auto project = FindProject(root, arguments);
                const auto composition = Resolve(project, arguments, operation == "debug" ? "run" : "build");
                for (const auto &d : composition.diagnostics)
                    check("model", d.severity == ManifestDiagnosticSeverity::Warning, d.code + " " + d.message);
                if (composition.graph)
                {
                    check("model", true, "Resolved " + project.filename().string());
                    tool("ninja");
                    const auto &selection = composition.graph->Data().selection;
                    const auto host = HostTarget();
                    const bool native = selection.targetArchitecture == host.architecture &&
                                        selection.targetOperatingSystem == host.operatingSystem;
                    if (!native && !selection.toolchainFile)
                        check("toolchain", false, "Select a toolchain file for cross-compilation");
                    if (selection.toolchainFile)
                        check("toolchain", fs::is_regular_file(*selection.toolchainFile), "Toolchain file: " + *selection.toolchainFile);
                    else
                    {
                        const auto &compiler = selection.compiler;
                        const char *environmentCompiler = std::getenv("CXX");
#ifdef _WIN32
                        const std::string defaultCompiler = environmentCompiler ? environmentCompiler : "cl";
#else
                        const std::string defaultCompiler = environmentCompiler ? environmentCompiler : "c++";
#endif
                        tool(compiler == "default" || compiler.empty() ? defaultCompiler : CompilerExecutable(compiler));
                    }
                    if (operation == "debug")
                    {
#if defined(__APPLE__)
                        tool(arguments.debugger.value_or("lldb"));
#elif !defined(_WIN32)
                        tool(arguments.debugger.value_or("gdb"));
#endif
                        const auto &runs = composition.graph->Data().runs;
                        const bool launch = composition.selectedRun ? std::ranges::find(runs, *composition.selectedRun, &GraphRun::name) != runs.end() :
                            runs.size() == 1 || std::ranges::any_of(runs, &GraphRun::defaultRun);
                        check("launch", launch, launch ? "Run selected" : "Select a runnable product and a named Run");
                        check("host", native,
                              "Local debugger requires a host-compatible target");
                    }
                }
                else check("model", false, "Could not resolve " + project.string());
            }
        }
        catch (const std::exception &error) { check("model", false, error.what()); }
        if (arguments.format == "json") std::cout << SerializeCanonical(CanonicalValue::Object{
            {"operation", operation}, {"ready", ready}, {"checks", std::move(checks)}}) << '\n';
        return ready ? 0 : 1;
    }

    auto PrintBuildContext(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto project = FindProject(root, arguments);
        const auto result = Resolve(project, arguments, "context");
        if (PrintDiagnostics(result.diagnostics, project) || result.outputDirectory.empty()) return 1;
        std::cout << SerializeCanonical(CanonicalValue::Object{{"outputDirectory", result.outputDirectory.generic_string()}}) << '\n';
        return 0;
    }

    auto ValidateManifest(const fs::path &root, const CliArguments &arguments) -> int
    {
        fs::path path{};
        if (arguments.projectPath)
            path = fs::weakly_canonical(*arguments.projectPath);
        else if (arguments.workspacePath)
            path = fs::weakly_canonical(*arguments.workspacePath);
        else if (fs::is_regular_file(root / "NGIN.ngin"))
            path = fs::weakly_canonical(root / "NGIN.ngin");
        else
            path = FindProject(root, arguments);
        const auto authored = ParseAuthoredManifest(path);
        auto diagnostics = authored.diagnostics;
        std::string kind = "Manifest";
        std::string name = path.filename().string();
        if (authored.value)
            std::visit(
                [&](const auto &manifest) {
                    name = manifest.name;
                    using T = std::decay_t<decltype(manifest)>;
                    if constexpr (std::is_same_v<T, AuthoredProjectManifest>)
                    {
                        kind = "Project";
                        const auto value = ParseSemanticProject(manifest);
                        diagnostics.insert(diagnostics.end(), value.diagnostics.begin(), value.diagnostics.end());
                    }
                    else if constexpr (std::is_same_v<T, AuthoredPackageManifest>)
                    {
                        kind = "Package";
                        const auto value = ParseSemanticPackage(manifest);
                        diagnostics.insert(diagnostics.end(), value.diagnostics.begin(), value.diagnostics.end());
                    }
                    else
                    {
                        kind = "Workspace";
                        const auto value = ParseSemanticWorkspace(manifest);
                        diagnostics.insert(diagnostics.end(), value.diagnostics.begin(), value.diagnostics.end());
                    }
                },
                *authored.value);
        if (PrintDiagnostics(diagnostics, path) != 0) return 1;
        if (!arguments.quiet) std::cout << "Validation passed: " << kind << ' ' << name << '\n';
        return 0;
    }

    auto FormatManifest(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto path =
            arguments.projectPath ? fs::weakly_canonical(*arguments.projectPath) : FindProject(root, arguments);
        const auto formatted = FormatManifestFile(path);
        if (arguments.check)
        {
            if (ReadText(path) == formatted) return 0;
            std::cerr << path << ": manifest formatting differs\n";
            return 1;
        }
        WriteText(path, formatted);
        std::cout << "Formatted " << path << '\n';
        return 0;
    }

    auto PrintSchema(const CliArguments &arguments) -> int
    {
        if (arguments.format && *arguments.format != "json")
            throw std::runtime_error("schema supports only JSON metadata");
        std::cout << GenerateManifestArtifacts().at("manifest-editor-metadata.json");
        return 0;
    }

    auto AddPackage(const fs::path &root, const CliArguments &arguments) -> int
    {
        return EditPackage(FindProject(root, arguments), arguments, "AddPackage");
    }

    auto UpdatePackage(const fs::path &root, const CliArguments &arguments) -> int
    {
        return EditPackage(FindProject(root, arguments), arguments, "ChangePackageRequirement");
    }

    auto RemovePackage(const fs::path &root, const CliArguments &arguments) -> int
    {
        return EditPackage(FindProject(root, arguments), arguments, "RemovePackage");
    }

    auto AddProjectReference(const fs::path &root, const CliArguments &arguments) -> int
    {
        if (arguments.positional.empty()) throw std::runtime_error("project-reference requires a path");
        const auto path = FindProject(root, arguments);
        const auto before = ReadText(path);
        const auto parsed = ParseAuthoredManifestText(before, path);
        if (!parsed.Succeeded()) return PrintDiagnostics(parsed.diagnostics, path);
        const auto &project = std::get<AuthoredProjectManifest>(*parsed.value);
        const auto relative = arguments.positional.front();
        const auto targetPath = fs::weakly_canonical(path.parent_path() / relative);
        if (targetPath == fs::weakly_canonical(path)) throw std::runtime_error("a project cannot reference itself");
        const auto target = LoadProject(targetPath);
        if (target.artifactKind != "Library" || target.libraryKind == "Plugin")
            throw std::runtime_error("target project reference requires a Static, Shared or Interface Library");
        const auto edit = PlanDependencyInsertion(project, before, "<Project Path=\"" + EscapeXml(relative) + "\" />");
        auto after = before;
        after.replace(edit.start, edit.end - edit.start, edit.text);
        return SaveProjectEdit(path, before, after);
    }

    auto AddAction(const fs::path &root, const CliArguments &arguments) -> int
    {
        if (arguments.positional.empty()) throw std::runtime_error("action requires Package/Action");
        const auto qualified = arguments.positional.front();
        if (!qualified.contains('/')) throw std::runtime_error("action must be package-qualified");
        const auto kind = arguments.actionKind.value_or("Generate");
        const auto path = FindProject(root, arguments);
        const auto before = ReadText(path);
        const auto parsed = ParseAuthoredManifestText(before, path);
        if (!parsed.Succeeded()) return PrintDiagnostics(parsed.diagnostics, path);
        const auto &project = std::get<AuthoredProjectManifest>(*parsed.value);
        auto text = before;
        const auto rootClose = "</" + project.root.name + ">";
        auto close = text.rfind(rootClose);
        if (close == std::string::npos)
        {
            const auto end = text.find('>', project.root.source.begin.offset);
            const auto slash = text.find_last_not_of(" \t\r\n", end - 1);
            text.replace(slash, end - slash + 1, ">\n" + rootClose);
            close = text.rfind(rootClose);
        }
        if (kind == "Generate")
            text.insert(close, "  <Generate Using=\"" + EscapeXml(qualified) + "\" />\n");
        else
        {
            if (kind != "Analyze" && kind != "Format" && kind != "Validate" && kind != "Custom")
                throw std::runtime_error("invalid Action kind");
            const auto verb = "<" + kind + " Using=\"" + EscapeXml(qualified) + "\" />";
            const auto tooling = std::ranges::find(project.root.children, "project.tooling", &AuthoredElement::specId);
            if (tooling == project.root.children.end())
                text.insert(close, "  <Tooling>" + verb + "</Tooling>\n");
            else
            {
                const auto start = tooling->source.begin.offset;
                const auto end = tooling->source.end.offset;
                const auto closing = text.rfind("</Tooling>", end);
                if (closing != std::string::npos && closing >= start) text.insert(closing, verb);
                else text.replace(start, end - start, "<Tooling>" + verb + "</Tooling>");
            }
        }
        return SaveProjectEdit(path, before, text);
    }

    auto PrintEditorWorkspaceSnapshot(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto nativeProjectValue = [](const fs::path &path, const SemanticProject &project,
                                           const std::string &id = {},
                                           const std::set<std::string, std::less<>> *resolvedCapabilities = nullptr) {
            const auto canonicalPath = fs::weakly_canonical(path);
            const auto canonical = canonicalPath.generic_string();
            auto artifactKind = std::string{"Executable"};
            auto libraryKind = std::string{"None"};
            if (project.artifactKind == ProductArtifactKind::Library)
            {
                artifactKind = "Library";
                switch (project.libraryKind)
                {
                case LibraryKind::Static: libraryKind = "Static"; break;
                case LibraryKind::Shared: libraryKind = "Shared"; break;
                case LibraryKind::Interface: libraryKind = "Interface"; break;
                case LibraryKind::Plugin: libraryKind = "Plugin"; break;
                case LibraryKind::None: break;
                }
            }
            CanonicalValue::Array capabilities{};
            if (resolvedCapabilities != nullptr)
                for (const auto &capability : *resolvedCapabilities) capabilities.emplace_back(capability);
            else
            {
                for (const auto &capability : std::vector<std::string>{"Inspect", "Build", "SourceOwnership",
                                                                       "OpenDeclaration", "CompositionGraph",
                                                                       "AuthoringPlan"})
                    capabilities.emplace_back(capability);
                if (!project.tests.empty()) capabilities.emplace_back("Test");
                if (!project.benchmarks.empty()) capabilities.emplace_back("Benchmark");
                if (project.artifactKind == ProductArtifactKind::Executable && !project.runs.empty())
                    capabilities.emplace_back("Run");
            }
            CanonicalValue::Object value{
                {"artifactKind", artifactKind},
                {"boundary", canonicalPath.parent_path().generic_string()},
                {"capabilities", std::move(capabilities)},
                {"id", id.empty() ? Sha256Fingerprint("Ngin|" + canonical) : id},
                {"libraryKind", libraryKind},
                {"manifest", canonical},
                {"name", project.name},
                {"projectSystem", "Ngin"},
                {"root", canonicalPath.parent_path().generic_string()}};
            return CanonicalValue{std::move(value)};
        };

        CanonicalValue::Array workspaces{};
        CanonicalValue::Array standalone{};
        if (const auto workspacePath = FindWorkspace(root, arguments))
        {
            const auto authored = ParseAuthoredManifest(*workspacePath);
            if (!authored.Succeeded() || !std::holds_alternative<AuthoredWorkspaceManifest>(*authored.value))
            {
                PrintDiagnostics(authored.diagnostics, *workspacePath);
                return 1;
            }
            auto semantic = ParseSemanticWorkspace(std::get<AuthoredWorkspaceManifest>(*authored.value));
            if (!semantic.Succeeded())
            {
                PrintDiagnostics(semantic.diagnostics, *workspacePath);
                return 1;
            }
            CanonicalValue::Array projects{};
            for (const auto &entry : semantic.value->projects)
            {
                if (entry.system == ProjectSystem::Ngin && entry.project.has_value())
                    projects.emplace_back(nativeProjectValue(entry.path, *entry.project, entry.id, &entry.capabilities));
                else
                {
                    CanonicalValue::Array capabilities{};
                    for (const auto &capability : entry.capabilities) capabilities.emplace_back(capability);
                    projects.emplace_back(CanonicalValue::Object{{"capabilities", std::move(capabilities)},
                                                                 {"id", entry.id},
                                                                 {"name", entry.name},
                                                                 {"projectSystem", "CMake"},
                                                                 {"root", entry.root.generic_string()}});
                }
            }
            CanonicalValue::Array packages{};
            for (const auto &[coordinate, package] : semantic.value->localPackages)
            {
                const auto &[name, version] = coordinate;
                std::string developmentProjectId{};
                CanonicalValue::Array consumingProjectIds{};
                CanonicalValue::Array exportedTargets{};
                if (package.developmentProject.has_value())
                {
                    const auto packageDirectory = semantic.value->root / package.manifest.value;
                    std::error_code error{};
                    const auto development = fs::weakly_canonical(
                        packageDirectory.parent_path() / package.developmentProject->value, error);
                    if (!error)
                        for (const auto &project : semantic.value->projects)
                            if (project.root == development) developmentProjectId = project.id;
                }
                for (const auto &project : semantic.value->projects)
                {
                    if (!project.project.has_value()) continue;
                    const auto consumes = std::ranges::any_of(
                        project.project->dependencies, [&](const ProjectDependency &dependency) {
                            const auto request = std::get_if<PackageDependencyRequest>(&dependency);
                            return request != nullptr && request->name == name;
                        });
                    if (consumes) consumingProjectIds.emplace_back(project.id);
                }
                const auto packagePath = semantic.value->root / package.manifest.value;
                const auto authoredPackage = ParseAuthoredManifest(packagePath);
                if (authoredPackage.Succeeded() &&
                    std::holds_alternative<AuthoredPackageManifest>(*authoredPackage.value))
                {
                    const auto resolvedPackage =
                        ParseSemanticPackage(std::get<AuthoredPackageManifest>(*authoredPackage.value));
                    if (resolvedPackage.value.has_value())
                        for (const auto &[exportName, _] : resolvedPackage.value->exports)
                            exportedTargets.emplace_back(exportName);
                }
                CanonicalValue::Object packageValue{{"consumingProjectIds", std::move(consumingProjectIds)},
                                                    {"exportedTargets", std::move(exportedTargets)},
                                                    {"manifest", (semantic.value->root /
                                                                  package.manifest.value).generic_string()},
                                                    {"name", name}, {"version", version}};
                if (!developmentProjectId.empty())
                    packageValue.emplace("developmentProjectId", developmentProjectId);
                packages.emplace_back(std::move(packageValue));
            }
            const auto canonical = fs::weakly_canonical(*workspacePath).generic_string();
            workspaces.emplace_back(CanonicalValue::Object{
                {"boundary", semantic.value->root.generic_string()},
                {"id", Sha256Fingerprint(canonical)},
                {"manifest", canonical},
                {"name", semantic.value->name},
                {"packages", std::move(packages)},
                {"projects", std::move(projects)}});
        }
        else
        {
            const auto projectPath = FindProject(root, arguments);
            const auto authored = LoadProject(projectPath);
            auto semantic = ParseSemanticProject(authored);
            if (!semantic.Succeeded())
            {
                PrintDiagnostics(semantic.diagnostics, projectPath);
                return 1;
            }
            standalone.emplace_back(nativeProjectValue(projectPath, *semantic.value));
        }
        std::cout << SerializeCanonical(CanonicalValue::Object{
                         {"diagnostics", CanonicalValue::Array{}},
                         {"kind", "NGIN.EditorWorkspaceSnapshot"},
                         {"standaloneProjects", std::move(standalone)},
                         {"state", "ready"},
                         {"version", std::int64_t{2}},
                         {"workspaces", std::move(workspaces)}})
                  << '\n';
        return 0;
    }

    auto PrintEditorProductSnapshot(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto projectPath = FindProject(root, arguments);
        if (IsCMakeProject(projectPath))
        {
            const auto snapshot = InspectCMakeProject(CMakeOperationRequest{
                .projectRoot = projectPath,
                .workspaceManifest = arguments.workspacePath,
                .configurePreset = arguments.configurePreset,
                .configuration = arguments.configuration});
            std::cout << SerializeCMakeProjectSnapshot(snapshot) << '\n';
            return 0;
        }
        auto resolved = Resolve(projectPath, arguments, "editor snapshot");
        if (PrintDiagnostics(resolved.diagnostics, projectPath) != 0 || !resolved.graph) return 1;
        const auto &selection = resolved.graph->Data().selection;
        std::cout << SerializeEditorProductSnapshot(
                         projectPath, *resolved.graph, selection.configuration,
                         resolved.selection.target.name, resolved.selection.toolchain.name, ReadText(projectPath))
                  << '\n';
        return 0;
    }

    auto PlanEditorAuthoring(const fs::path &root, const CliArguments &arguments) -> int
    {
        if (!arguments.editorIntent.has_value()) throw std::runtime_error("editor plan requires --intent");
        const auto projectPath = FindProject(root, arguments);
        const auto authored = LoadProject(projectPath);
        auto semantic = ParseSemanticProject(authored);
        if (!semantic.Succeeded())
        {
            PrintDiagnostics(semantic.diagnostics, projectPath);
            return 1;
        }
        auto resolved = Resolve(projectPath, arguments, "editor plan");
        if (PrintDiagnostics(resolved.diagnostics, projectPath) != 0 || !resolved.graph) return 1;

        const auto &selection = resolved.selection;
        auto effective = ApplyProjectRefinements(*semantic.value, selection);
        if (!effective.Succeeded())
        {
            PrintDiagnostics(effective.diagnostics, projectPath);
            return 1;
        }

        const auto parseKind = [](const std::string_view value) {
            if (value == "Source") return BuildItemKind::Source;
            if (value == "Header") return BuildItemKind::Header;
            if (value == "CxxModule") return BuildItemKind::CxxModule;
            if (value == "Resource") return BuildItemKind::Resource;
            throw std::runtime_error("unknown editor item kind '" + std::string{value} + "'");
        };
        const auto parseVisibility = [](const std::string_view value) -> std::optional<BuildVisibility> {
            if (value.empty()) return std::nullopt;
            if (value == "Private") return BuildVisibility::Private;
            if (value == "Public") return BuildVisibility::Public;
            if (value == "Interface") return BuildVisibility::Interface;
            throw std::runtime_error("unknown editor item visibility '" + std::string{value} + "'");
        };
        EditorPlanRequest request{.intent = *arguments.editorIntent,
                                  .from = arguments.fromPath,
                                  .to = arguments.toPath,
                                  .precondition = arguments.precondition,
                                  .packageName = arguments.packageName,
                                  .version = arguments.exactVersion.has_value() ? arguments.exactVersion
                                                                                : arguments.version,
                                  .exactVersion = arguments.exactVersion.has_value(),
                                  .exports = arguments.exportSelections};
        for (const auto &encoded : arguments.editorItems)
        {
            const auto first = encoded.find('|');
            const auto second = first == std::string::npos ? std::string::npos : encoded.find('|', first + 1);
            if (first == std::string::npos || second == std::string::npos)
                throw std::runtime_error("--item expects Kind|Visibility|relative-path");
            request.items.push_back(EditorItemRequest{.path = encoded.substr(second + 1),
                                                       .kind = parseKind(encoded.substr(0, first)),
                                                       .visibility = parseVisibility(encoded.substr(first + 1,
                                                                                                  second - first - 1))});
        }
        std::cout << SerializeCanonical(CreateEditorAuthoringPlan(
                         projectPath, authored, *effective.value, *resolved.graph, request, ReadText(projectPath)))
                  << '\n';
        return 0;
    }

    auto InspectComposition(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto project = FindProject(root, arguments);
        if (IsCMakeProject(project))
        {
            const auto snapshot = InspectCMakeProject(CMakeOperationRequest{
                .projectRoot = project,
                .workspaceManifest = arguments.workspacePath,
                .configurePreset = arguments.configurePreset,
                .configuration = arguments.configuration});
            std::cout << SerializeCMakeProjectSnapshot(snapshot) << '\n';
            return 0;
        }
        if (arguments.effective)
        {
            const auto authored = ParseAuthoredManifest(project);
            if (!authored.Succeeded() || !std::holds_alternative<AuthoredProjectManifest>(*authored.value))
            {
                PrintDiagnostics(authored.diagnostics, project);
                return 1;
            }
            auto semantic = ParseSemanticProject(std::get<AuthoredProjectManifest>(*authored.value));
            if (!semantic.Succeeded())
            {
                PrintDiagnostics(semantic.diagnostics, project);
                return 1;
            }
            const auto context = Resolve(project, arguments, "context");
            if (PrintDiagnostics(context.diagnostics, project) != 0) return 1;
            const auto &selection = context.selection;
            const auto effective = ApplyProjectRefinements(*semantic.value, selection);
            if (!effective.Succeeded())
            {
                PrintDiagnostics(effective.diagnostics, project);
                return 1;
            }
            const auto provenance = [](const ManifestSourceRange &source, const std::string &reason) {
                return CanonicalValue::Object{{"column", static_cast<std::int64_t>(source.begin.column)},
                                              {"document", source.path.generic_string()},
                                              {"line", static_cast<std::int64_t>(source.begin.line)},
                                              {"reason", reason}};
            };
            CanonicalValue::Array build{};
            for (const auto &item : effective.value->build.declarations)
                build.emplace_back(CanonicalValue::Object{{"path", item.pattern},
                                                          {"provenance", provenance(item.source, "authored Build")},
                                                          {"value", item.value.value_or("")}});
            CanonicalValue::Array uses{};
            for (const auto &dependency : effective.value->dependencies)
                std::visit([&](const auto &value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, PackageDependencyRequest>)
                        uses.emplace_back(CanonicalValue::Object{{"kind", "Package"}, {"name", value.name},
                                                                 {"provenance", provenance(value.source, "authored Uses")}});
                    else if constexpr (std::is_same_v<T, ProjectDependencyRequest>)
                        uses.emplace_back(CanonicalValue::Object{{"kind", "Project"}, {"name", value.name},
                                                                 {"provenance", provenance(value.source, "authored Uses")}});
                    else
                        uses.emplace_back(CanonicalValue::Object{{"kind", "Capability"}, {"name", value.name},
                                                                 {"provider", value.provider.value_or("")},
                                                                 {"provenance", provenance(value.source, "authored Uses")}});
                }, dependency);
            CanonicalValue::Array runs{};
            for (const auto &run : effective.value->runs)
                runs.emplace_back(CanonicalValue::Object{{"default", run.defaultRun}, {"name", run.name},
                                                         {"provenance", provenance(run.source,
                                                             run.implicit ? "built-in implicit Run" : "authored Run")}});
            CanonicalValue::Array tests{};
            for (const auto &test : effective.value->tests)
                tests.emplace_back(CanonicalValue::Object{{"name", test.name},
                                                          {"provenance", provenance(test.source, "authored Test")}});
            CanonicalValue::Array benchmarks{};
            for (const auto &benchmark : effective.value->benchmarks)
                benchmarks.emplace_back(CanonicalValue::Object{{"name", benchmark.name},
                                                               {"provenance", provenance(benchmark.source,
                                                                                           "authored Benchmark")}});
            CanonicalValue::Array appliedWhen{};
            for (const auto &condition : semantic.value->refinements)
            {
                if (!RefinementMatches(condition.semantic.selector, selection)) continue;
                CanonicalValue::Object selector{};
                const auto &value = condition.semantic.selector;
                if (value.configuration.has_value()) selector.emplace("configuration", *value.configuration);
                if (value.targetName.has_value()) selector.emplace("target", *value.targetName);
                if (value.targetOperatingSystem.has_value()) selector.emplace("os", *value.targetOperatingSystem);
                if (value.targetArchitecture.has_value()) selector.emplace("architecture", *value.targetArchitecture);
                if (value.toolchainName.has_value()) selector.emplace("toolchain", *value.toolchainName);
                if (value.compiler.has_value()) selector.emplace("compiler", *value.compiler);
                CanonicalValue::Object options{};
                for (const auto &[option, selected] : value.options)
                    options.emplace(option, CanonicalOptionValue(selected));
                if (!options.empty()) selector.emplace("options", std::move(options));
                appliedWhen.emplace_back(CanonicalValue::Object{
                    {"provenance", provenance(condition.semantic.source, "matching authored When")},
                    {"selector", std::move(selector)}});
            }
            const auto selectionSource = [&](const bool explicitValue, const bool workspaceDefault,
                                             const std::string_view builtIn) {
                return CanonicalValue::Object{
                    {"kind", explicitValue ? "selection" : workspaceDefault ? "workspace" : "built-in"},
                    {"reason", explicitValue ? "explicit or Profile-expanded selection"
                                               : workspaceDefault ? "workspace default Profile"
                                                                  : std::string{builtIn}}};
            };
            std::cout << SerializeCanonical(CanonicalValue::Object{
                             {"appliedWhen", appliedWhen},
                             {"benchmarks", benchmarks},
                             {"build", build},
                             {"kind", "NGIN.ManifestIR"},
                             {"product", CanonicalValue::Object{{"artifactKind", std::string{ProductArtifactKindName(effective.value->artifactKind)}},
                                                                 {"libraryKind", std::string{LibraryKindName(effective.value->libraryKind)}},
                                                                 {"name", effective.value->name}}},
                             {"runs", runs},
                             {"selection", CanonicalValue::Object{{"configuration", selection.configuration.name},
                                                                   {"target", selection.target.name},
                                                                   {"toolchain", selection.toolchain.name}}},
                             {"selectionProvenance",
                              CanonicalValue::Object{
                                  {"configuration", selectionSource(context.selectedInputs.configuration.has_value(),
                                                                       context.workspaceDefaults.configuration.has_value(),
                                                                       "built-in Debug configuration")},
                                  {"target", selectionSource(context.selectedInputs.target.has_value(),
                                                              context.workspaceDefaults.target.has_value(),
                                                              "built-in host target")},
                                  {"toolchain", selectionSource(context.selectedInputs.toolchain.has_value(),
                                                                 context.workspaceDefaults.toolchain.has_value(),
                                                                 "built-in auto toolchain")}}},
                             {"tests", tests},
                             {"uses", uses},
                         }) << '\n';
            return 0;
        }
        auto resolved = Resolve(project, arguments);
        if (PrintDiagnostics(resolved.diagnostics, project) != 0 || !resolved.graph) return 1;
        auto view = std::get<CanonicalValue::Object>(CompositionGraphValue(resolved.graph->Data()).value);
        CanonicalValue::Object products{};
        for (const auto &[id, node] : *resolved.application)
        {
            auto product = std::get<CanonicalValue::Object>(CompositionGraphValue(node->graph->Data()).value);
            CanonicalValue::Array references{};
            for (const auto &ref : node->projectReferences) references.emplace_back(ref.composition->graph->CompositionIdentity());
            product.emplace("references", std::move(references));
            products.emplace(id, std::move(product));
        }
        view.emplace("root", resolved.graph->CompositionIdentity());
        view.emplace("products", std::move(products));
        std::cout << SerializeCanonical(std::move(view)) << '\n';
        return 0;
    }

    auto DiffComposition(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto beforePath = FindProject(root, arguments);
        fs::path afterPath{};
        if (arguments.againstPath.has_value())
            afterPath = fs::weakly_canonical(*arguments.againstPath);
        else if (!arguments.positional.empty())
            afterPath = fs::weakly_canonical(arguments.positional.front());
        else
            throw std::runtime_error("diff requires --against <project.nginproj>");

        auto before = Resolve(beforePath, arguments, "diff");
        auto afterArguments = arguments;
        afterArguments.projectPath = afterPath.string();
        afterArguments.againstPath.reset();
        afterArguments.positional.clear();
        auto after = Resolve(afterPath, afterArguments, "diff");
        if (PrintDiagnostics(before.diagnostics, beforePath) != 0 || !before.graph) return 1;
        if (PrintDiagnostics(after.diagnostics, afterPath) != 0 || !after.graph) return 1;

        const auto differences = DiffCompositionGraphs(*before.graph, *after.graph);
        if (arguments.format.value_or("text") == "json")
        {
            std::cout << "[";
            for (std::size_t index = 0; index < differences.size(); ++index)
            {
                const auto &item = differences[index];
                if (index != 0) std::cout << ',';
                std::cout << "{\"category\":\"" << EscapeJson(item.category) << "\",\"identity\":\""
                          << EscapeJson(item.identity) << "\",\"change\":\"" << EscapeJson(item.change) << '"';
                if (item.before.has_value()) std::cout << ",\"before\":\"" << EscapeJson(*item.before) << '"';
                if (item.after.has_value()) std::cout << ",\"after\":\"" << EscapeJson(*item.after) << '"';
                std::cout << '}';
            }
            std::cout << "]\n";
        }
        else
        {
            for (const auto &item : differences)
                std::cout << item.change << ' ' << item.category << ' ' << item.identity << '\n';
            if (differences.empty()) std::cout << "No composition differences\n";
        }
        return differences.empty() ? 0 : 2;
    }

    auto ResolveApplicationNavigation(const fs::path &root, const CliArguments &arguments) -> ApplicationNavigation
    {
        const auto path = FindProject(root, arguments);
        const auto resolved = Resolve(path, arguments);
        if (PrintDiagnostics(resolved.diagnostics, path) || !resolved.graph) throw std::runtime_error("cannot resolve symbol index");
        ApplicationNavigation result{};
        for (const auto &[id, product] : *resolved.application)
        {
            result.manifests.insert(product->manifest);
            for (const auto &[source, coordinate] : product->navigation)
                result.releases.emplace(source, coordinate.name + "@" + coordinate.exactVersion);
        }
        return result;
    }

    auto ExplainComposition(const fs::path &root, const CliArguments &arguments) -> int
    {
        if (arguments.positional.empty()) throw std::runtime_error("explain requires a project-relative file or graph identity");
        const auto project = FindProject(root, arguments);
        auto resolved = Resolve(project, arguments, "explain");
        if (PrintDiagnostics(resolved.diagnostics, project) != 0 || !resolved.graph) return 1;
        auto explanation = ExplainCompositionIdentity(*resolved.graph, arguments.positional.front());
        const auto &name = arguments.positional.front();
        const auto collectPaths = [&](const auto &self, const LoadedComposition &node, const std::string &path) -> void {
            const auto &graph = node.graph->Data();
            std::set<std::string> ancestors{};
            const auto follow = [&](const auto &visit, const std::string &from, const std::string &chain) -> void {
                if (!ancestors.insert(from).second) return;
                for (const auto &edge : graph.edges)
                {
                    if (edge.from != from) continue;
                    const auto pkg = std::ranges::find(graph.packages, edge.to, &GraphPackageInstance::identity);
                    if (pkg == graph.packages.end()) continue;
                    const auto next = chain + " -> " + pkg->coordinate.name;
                    if (pkg->coordinate.name == name)
                    {
                        if (!explanation) explanation = GraphExplanation{.identity = name, .category = "Package", .value = "Selected releases"};
                        auto source = edge.provenance;
                        source.reason = next + " " + edge.requirement + " selected " + pkg->coordinate.exactVersion +
                                        " (" + pkg->identity + ")";
                        explanation->provenance.push_back(std::move(source));
                    }
                    visit(visit, pkg->identity, next);
                }
                ancestors.erase(from);
            };
            if (std::ranges::any_of(graph.packages, [&](const auto &pkg) { return pkg.coordinate.name == name; }))
                follow(follow, graph.product.name, path);
            for (const auto &ref : node.projectReferences) self(self, *ref.composition, path + " -> " + ref.name);
        };
        collectPaths(collectPaths, resolved, resolved.graph->Data().product.name);
        if (!explanation)
        {
            const auto path = fs::path{arguments.positional.front()}.lexically_normal();
            const auto &graph = resolved.graph->Data();
            const auto item = std::ranges::find_if(graph.buildItems, [&](const auto &candidate) {
                return candidate.path == path.generic_string() &&
                    (candidate.kind == "Source" || candidate.kind == "Header" || candidate.kind == "Resource" || candidate.kind == "CxxModule");
            });
            if (path.is_relative() && !path.empty() && *path.begin() != ".." &&
                (fs::is_regular_file(project.parent_path() / path) || item != graph.buildItems.end()))
            {
                const bool included = item != graph.buildItems.end();
                explanation = GraphExplanation{.identity = path.generic_string(), .category = "BuildMembership",
                    .value = std::string(included ? "Included" : "Not included") + " in " + graph.selection.configuration,
                    .provenance = std::move(resolved.fileRules)};
                if (included && (explanation->provenance.empty() || item->provenance.reason != "authored build item"))
                    explanation->provenance.push_back(item->provenance);
                else if (explanation->provenance.empty()) explanation->value += ": no matching Build rule selected this file";
            }
        }
        if (!explanation.has_value())
            throw std::runtime_error("unknown graph identity '" + arguments.positional.front() + "'");

        if (arguments.format.value_or("text") == "json")
        {
            std::cout << "{\"identity\":\"" << EscapeJson(explanation->identity) << "\",\"category\":\""
                      << EscapeJson(explanation->category) << "\",\"value\":\"" << EscapeJson(explanation->value)
                      << "\",\"provenance\":[";
            for (std::size_t index = 0; index < explanation->provenance.size(); ++index)
            {
                const auto &source = explanation->provenance[index];
                if (index != 0) std::cout << ',';
                std::cout << "{\"kind\":\"" << EscapeJson(source.kind) << "\",\"owner\":\"" << EscapeJson(source.owner)
                          << "\",\"document\":\"" << EscapeJson(source.document) << "\",\"line\":" << source.line
                          << ",\"column\":" << source.column << ",\"reason\":\"" << EscapeJson(source.reason) << "\"}";
            }
            std::cout << "],\"edges\":[";
            for (std::size_t index = 0; index < explanation->edges.size(); ++index)
            {
                const auto &edge = explanation->edges[index];
                if (index != 0) std::cout << ',';
                std::cout << "{\"identity\":\"" << EscapeJson(edge.identity) << "\",\"from\":\""
                          << EscapeJson(edge.from) << "\",\"to\":\"" << EscapeJson(edge.to) << "\",\"kind\":\""
                          << EscapeJson(edge.kind) << "\"}";
            }
            std::cout << "]}\n";
        }
        else
        {
            std::cout << explanation->category << ' ' << explanation->identity << "\n  " << explanation->value << '\n';
            for (const auto &source : explanation->provenance)
                std::cout << "  from " << source.document << ':' << source.line << ':' << source.column << " ("
                          << source.reason << ")\n";
            for (const auto &edge : explanation->edges)
                std::cout << "  " << edge.kind << ": " << edge.from << " -> " << edge.to << '\n';
        }
        return 0;
    }

    auto ConfigureProject(const fs::path &root, const CliArguments &arguments) -> int
    {
        if (arguments.projectPath.has_value() && IsCMakeProject(*arguments.projectPath))
            return ConfigureCMakeProject(CMakeOperationRequest{
                .projectRoot = *arguments.projectPath,
                .workspaceManifest = arguments.workspacePath,
                .configurePreset = arguments.configurePreset,
                .configuration = arguments.configuration});
        auto prepared = PrepareBuild(root, arguments, "configure");
        Configure(prepared, false, true);
        std::cout << "Configured " << prepared.build.targetName << " in " << prepared.binary << '\n';
        return 0;
    }

    auto BuildProject(const fs::path &root, const CliArguments &arguments) -> int
    {
        if (arguments.projectPath.has_value() && IsCMakeProject(*arguments.projectPath))
            return BuildCMakeProject(CMakeOperationRequest{.projectRoot = *arguments.projectPath,
                                                           .workspaceManifest = arguments.workspacePath,
                                                           .configurePreset = arguments.configurePreset,
                                                           .operationPreset = arguments.buildPreset,
                                                           .configuration = arguments.configuration,
                                                           .target = arguments.target});
        auto prepared = PrepareBuild(root, arguments, "build");
        Build(prepared);
        std::cout << "Built " << prepared.build.targetName << '\n';
        return 0;
    }

    auto StageProject(const fs::path &root, const CliArguments &arguments) -> int
    {
        auto staged = Stage(PrepareBuild(root, arguments, "stage"));
        std::cout << "Staged " << staged.build.build.targetName << " in " << staged.bindings.stageRoot << '\n';
        return 0;
    }

    auto RunProject(const fs::path &root, const CliArguments &arguments) -> int
    {
        auto staged = Stage(PrepareBuild(root, arguments, "run"), arguments.noStage, arguments.launchPlan);
        auto run = DeriveRunPlan(*staged.build.composition.graph, staged.plan, staged.bindings,
                                 staged.build.composition.selectedRun);
        if (PrintDiagnostics(run.diagnostics, staged.build.composition.projectDirectory) != 0 || !run.Succeeded())
            throw std::runtime_error("RunPlan derivation failed");
        if (!run.plan->secretReferences.empty())
            throw std::runtime_error("RunPlan requires an external secret provider, "
                                     "but none is configured");
        auto processArguments = run.plan->arguments;
        processArguments.insert(processArguments.end(), arguments.trailing.begin(), arguments.trailing.end());
        if (arguments.launchPlan) return PrintLaunchPlan(*run.plan, run.plan->workingDirectory, processArguments);
        EmitEditorEvent("run-start", staged.build.build.targetName,
                        fs::path{run.plan->executable}.filename().string());
        ExecuteProcess(run.plan->executable, processArguments, fs::path{run.plan->workingDirectory},
                       run.plan->environment);
        EmitEditorEvent("run-end", staged.build.build.targetName);
        return 0;
    }

    auto TestProject(const fs::path &root, const CliArguments &arguments) -> int
    {
        if (arguments.launchPlan && arguments.projectPath && IsCMakeProject(*arguments.projectPath))
            throw std::runtime_error("CMake tests do not expose a native launch plan");
        if (arguments.projectPath.has_value() && IsCMakeProject(*arguments.projectPath))
            return TestCMakeProject(CMakeOperationRequest{.projectRoot = *arguments.projectPath,
                                                          .workspaceManifest = arguments.workspacePath,
                                                          .configurePreset = arguments.configurePreset,
                                                          .operationPreset = arguments.testPreset,
                                                          .configuration = arguments.configuration,
                                                          .tests = arguments.tests.empty() ? arguments.positional
                                                                                           : arguments.tests});
        auto staged = Stage(PrepareBuild(root, arguments, "test"), arguments.noStage, arguments.launchPlan);
        std::vector<std::string> registrations{};
        if (!arguments.positional.empty())
            registrations.push_back(arguments.positional.front());
        else
            for (const auto &registration : staged.build.composition.graph->Data().tests)
                registrations.push_back(registration.name);
        if (registrations.empty()) throw std::runtime_error("project has no Test registration");
        if (arguments.launchPlan && registrations.size() != 1)
            throw std::runtime_error("select one test registration for --launch-plan");
        for (const auto &name : registrations)
        {
            auto test = DeriveTestPlan(*staged.build.composition.graph, staged.plan, name);
            if (PrintDiagnostics(test.diagnostics, staged.build.composition.projectDirectory) != 0 ||
                !test.Succeeded())
                throw std::runtime_error("TestPlan derivation failed");
            auto processArguments = test.plan->arguments;
            processArguments.insert(processArguments.end(), arguments.trailing.begin(), arguments.trailing.end());
            if (arguments.launchPlan) return PrintLaunchPlan(*test.plan, staged.bindings.stageRoot, processArguments);
            EmitEditorEvent("test-start", name, fs::path{test.plan->executable}.filename().string());
            ExecuteProcess(test.plan->executable, processArguments, staged.bindings.stageRoot,
                           test.plan->environment, test.plan->timeoutSeconds);
            EmitEditorEvent("test-end", name);
        }
        return 0;
    }

    auto BenchmarkProject(const fs::path &root, const CliArguments &arguments) -> int
    {
        auto staged = Stage(PrepareBuild(root, arguments, "benchmark"));
        std::vector<std::string> registrations{};
        if (!arguments.positional.empty())
            registrations.push_back(arguments.positional.front());
        else
            for (const auto &registration : staged.build.composition.graph->Data().benchmarks)
                registrations.push_back(registration.name);
        if (registrations.empty()) throw std::runtime_error("project has no Benchmark registration");
        for (const auto &name : registrations)
        {
            auto benchmark = DeriveBenchmarkPlan(*staged.build.composition.graph, staged.plan, name);
            if (PrintDiagnostics(benchmark.diagnostics, staged.build.composition.projectDirectory) != 0 ||
                !benchmark.Succeeded())
                throw std::runtime_error("BenchmarkPlan derivation failed");
            auto processArguments = benchmark.plan->arguments;
            processArguments.insert(processArguments.end(), arguments.trailing.begin(), arguments.trailing.end());
            EmitEditorEvent("benchmark-start", name,
                            fs::path{benchmark.plan->executable}.filename().string());
            const auto invoke = [&] {
                ExecuteProcess(benchmark.plan->executable, processArguments, staged.bindings.stageRoot,
                               benchmark.plan->environment, benchmark.plan->timeoutSeconds);
            };
            const auto started = std::chrono::steady_clock::now();
            while (std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::steady_clock::now() - started).count() < benchmark.plan->warmupSeconds.value_or(0))
                invoke();
            for (std::int64_t index = 0; index < benchmark.plan->repetitions.value_or(1); ++index)
                invoke();
            EmitEditorEvent("benchmark-end", name);
        }
        return 0;
    }

    auto PublishProject(const fs::path &root, const CliArguments &arguments) -> int
    {
        auto staged = Stage(PrepareBuild(root, arguments, "publish"), false, false, true);
        const auto &publishes = staged.build.composition.graph->Data().publishes;
        const auto name = arguments.positional.empty()
                              ? (publishes.size() == 1 ? publishes.front().name : std::string{})
                              : arguments.positional.front();
        if (name.empty()) throw std::runtime_error("select a Publish name");
        auto publish = DerivePublishPlan(*staged.build.composition.graph, staged.plan, name);
        if (PrintDiagnostics(publish.diagnostics, staged.build.composition.projectDirectory) != 0 ||
            !publish.Succeeded())
            throw std::runtime_error("PublishPlan derivation failed");
        const auto packaging = staged.build.output / "publish" / name;
        std::map<std::string, std::string> projectVersions{};
        for (const auto &[_, node] : *staged.build.composition.application)
        {
            const auto &product = node->graph->Data().product;
            projectVersions.emplace(product.name, product.version.value_or("0.0.0"));
        }
        for (const auto &[id, node] : *staged.build.composition.application)
        {
            const auto &product = node->graph->Data().product;
            const auto metadata = [&](const std::string &suffix, const std::string &contents) {
                const auto destination = "share/cps/" + product.name + suffix;
                const auto path = packaging / "metadata" / destination;
                auto existing = std::ranges::find(publish.plan->inputs, destination, &PublishPlanInput::destination);
                if (existing == publish.plan->inputs.end())
                    publish.plan->inputs.push_back({.stageItem = product.identity + ":" + suffix, .owner = product.identity,
                                                    .category = "Metadata", .source = path.generic_string(),
                                                    .destination = destination, .reason = "installed product interface"});
                else if (existing->stageItem != product.identity + ":PublishedCPS")
                    throw std::runtime_error("publish metadata destination collision: " + destination);
                else existing->source = path.generic_string();
                WriteText(path, contents);
            };
            metadata(".cps", GenerateCpsDescription(*node->graph, staged.plan, projectVersions));
            if (product.artifactKind == ProductArtifactKind::Library)
                metadata(".nginpkg", "<Package Name=\"" + EscapeXml(product.name) + "\" Version=\"" +
                         EscapeXml(product.version.value_or("0.0.0")) + "\"><Import Cps=\"" +
                         EscapeXml(product.name) + ".cps\" /></Package>\n");
        }
        publish.plan->plan.identity = FingerprintPublishPlan(*publish.plan);
        const auto binary = packaging / "build";
        const auto destination = fs::absolute(root / publish.plan->output);
        WriteText(packaging / "CMakeLists.txt",
                  GeneratePublishProject(*publish.plan, staged.build.composition.graph->Data().product));
        EmitEditorEvent("publish-start", name);
        ExecuteProcess("cmake", {"-S", packaging.string(), "-B", binary.string(), "-G", "Ninja"}, root, {});
        if (publish.plan->outputKind == "Folder")
            ExecuteProcess("cmake", {"--install", binary.string(), "--prefix", destination.string()}, root, {});
        else
            ExecuteProcess("cpack", {"--config", (binary / "CPackConfig.cmake").string(), "-B",
                                     destination.parent_path().string()}, root, {});
        EmitEditorEvent("publish-end", name);
        return 0;
    }

    auto ExecuteProjectActions(const fs::path &root, const CliArguments &arguments, const std::string_view command)
        -> int
    {
        if (command != "analyze" && command != "format" && command != "cook")
            throw std::runtime_error("unsupported Action command '" + std::string(command) + "'");
        if (arguments.format.has_value() && *arguments.format != "json")
            throw std::runtime_error("Action commands support only --format json");
        auto prepared = PrepareBuild(root, arguments, command);
        if (!arguments.files.empty() && !SelectActionInputs(prepared, arguments.files))
            throw std::runtime_error("none of the selected Actions accepts the requested --file inputs");
        const auto actionCount = [](const auto &self, const PreparedBuild &build) -> std::size_t {
            auto count = build.actions.steps.size();
            for (const auto &child : build.projectDependencies) count += self(self, *child);
            return count;
        };
        if (actionCount(actionCount, prepared) == 0)
            throw std::runtime_error("project selects no " + std::string(command) + " Actions");
        const auto json = arguments.format == "json";
        std::vector<ActionDiagnostic> diagnostics{};
        Configure(prepared, json);
        std::set<std::string> executed{};
        const auto execute = [&](const auto &self, PreparedBuild &build) -> bool {
            if (!executed.insert(build.build.targetName).second) return true;
            bool succeeded = true;
            for (auto &child : build.projectDependencies) succeeded = self(self, *child) && succeeded;
            for (const auto &step : build.actions.steps)
            {
                const auto target = CMakeActionTarget(build.build.targetName, step.graphIdentity);
                const auto commandLine = "cmake --build " + QuoteProcessArgument(build.binary) + " --target " +
                                         QuoteProcessArgument(target);
                if (!json)
                {
                    Execute(commandLine);
                    continue;
                }
                const auto log = build.output / "diagnostics" / (SafePathComponent(step.graphIdentity) + ".log");
                const auto result = ExecuteCaptured(commandLine, log);
                auto parsed = ParseActionDiagnostics(result.output, step.graphIdentity);
                diagnostics.insert(diagnostics.end(), std::make_move_iterator(parsed.begin()),
                                   std::make_move_iterator(parsed.end()));
                if (result.exitCode != 0)
                {
                    std::cerr << result.output;
                    succeeded = false;
                }
            }
            return succeeded;
        };
        const auto succeeded = execute(execute, prepared);
        if (json) std::cout << SerializeActionDiagnostics(diagnostics) << '\n';
        return succeeded ? 0 : 1;
    }

    auto RestorePackages(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto project = FindProject(root, arguments);
        auto resolved = Resolve(project, arguments);
        if (PrintDiagnostics(resolved.diagnostics, project) != 0 || !resolved.graph) return 1;
        const auto lock = CreateCompositionDependencyLock(resolved);
        std::cout << "Resolved " << lock.Data().packages.size() << " exact PackageInstances\n";
        for (const auto &package : lock.Data().packages)
            std::cout << "  " << package.coordinate.name << '@' << package.coordinate.exactVersion << " ["
                      << package.providerKind << "]\n";
        return 0;
    }

    static auto LockProfiles(const fs::path &project, const CliArguments &arguments) -> std::vector<std::string>
    {
        ProjectInput input{};
        auto base = arguments;
        base.profile.reset();
        LoadProjectInput(input, project, base, "context", false);
        if (PrintDiagnostics(input.product->diagnostics, project)) throw std::runtime_error("cannot load project lock profiles");
        if (input.product->profiles.empty()) return {"Debug", "Release"};
        std::vector<std::string> names{};
        for (const auto &profile : input.product->profiles) names.push_back(profile.name);
        return names;
    }

    static auto SaveDependencyLock(const fs::path &root, const CliArguments &arguments, bool update) -> int
    {
        const auto project = FindProject(root, arguments);
        const auto path = arguments.outputPath ? fs::path{*arguments.outputPath} : project.parent_path() / "ngin.lock";
        const auto names = LockProfiles(project, arguments);
        if (arguments.profile && !std::ranges::contains(names, *arguments.profile))
            throw std::runtime_error("undeclared lock profile " + *arguments.profile);
        const auto lockState = fs::absolute(path).parent_path() / ".ngin" / "locks";
        fs::create_directories(lockState);
        ExclusiveFileLock writer(lockState / (path.filename().string() + ".writer"));
        ProfileLocks sections{};
        const bool existing = fs::is_regular_file(path);
        if (update && arguments.profile && !existing) throw std::runtime_error("create the complete profile lock with ngin package lock first");
        if (existing && (!update || arguments.profile)) sections = ReadProfileLocks(ReadText(path));
        for (const auto &name : names)
        {
            if (update && arguments.profile && name != *arguments.profile) continue;
            auto selected = arguments;
            selected.profile = name;
            const bool reuse = !update && sections.contains(name);
            if (reuse) selected.lockPath = path.string();
            auto resolved = Resolve(project, selected, reuse ? "verify-lock" : "update-lock");
            if (PrintDiagnostics(resolved.diagnostics, project) != 0 || !resolved.graph) return 1;
            sections.insert_or_assign(name, ProfileLock{LockSelection(resolved), CreateCompositionDependencyLock(resolved)});
        }
        if (!arguments.profile) std::erase_if(sections, [&](const auto &entry) { return !std::ranges::contains(names, entry.first); });
        NGIN::IO::LocalFileSystem filesystem{};
        fs::create_directories(fs::absolute(path).parent_path());
        const auto encoded = fs::absolute(path).generic_u8string();
        if (!NGIN::IO::WriteAllTextAtomic(filesystem, NGIN::IO::Path(std::string(encoded.begin(), encoded.end())),
                                          SerializeProfileLocks(sections) + '\n').has_value())
            throw std::runtime_error("cannot write dependency lock: " + path.string());
        if (!arguments.quiet) std::cout << "Wrote dependency lock " << path << '\n';
        return 0;
    }

    auto WriteDependencyLock(const fs::path &root, const CliArguments &arguments) -> int
    {
        return SaveDependencyLock(root, arguments, false);
    }

    auto UpdateDependencyLock(const fs::path &root, const CliArguments &arguments) -> int
    {
        return SaveDependencyLock(root, arguments, true);
    }

    auto VerifyDependencyLockFile(const fs::path &root, const CliArguments &arguments) -> int
    {
        const auto project = FindProject(root, arguments);
        const auto path = arguments.lockPath ? fs::path{*arguments.lockPath} : project.parent_path() / "ngin.lock";
        auto selected = arguments;
        selected.lockPath = path.string();
        const auto names = LockProfiles(project, arguments);
        const auto sections = ReadProfileLocks(ReadText(path));
        if (arguments.profile && !std::ranges::contains(names, *arguments.profile))
            throw std::runtime_error("undeclared lock profile " + *arguments.profile);
        if (!arguments.profile)
            for (const auto &[name, _] : sections)
                if (!std::ranges::contains(names, name)) throw std::runtime_error("obsolete lock profile " + name);
        for (const auto &name : names)
        {
            if (arguments.profile && name != *arguments.profile) continue;
            selected.profile = name;
            auto resolved = Resolve(project, selected, "verify-lock");
            if (PrintDiagnostics(resolved.diagnostics, project) != 0 || !resolved.graph) return 1;
        }
        std::cout << "Dependency lock verified\n";
        return 0;
    }
} // namespace NGIN::CLI
