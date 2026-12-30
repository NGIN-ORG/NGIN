#include "DeploymentPlans.hpp"

#include "Canonical.hpp"
#include "SemanticAuthoring.hpp"
#include "ManifestPaths.hpp"
#include "Placeholders.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>

#include "ExclusiveFileLock.hpp"


namespace NGIN::CLI
{
    namespace
    {
        auto AddError(std::vector<ManifestDiagnostic> &diagnostics, std::string code, std::string message,
                      const GraphProvenance &provenance = {}) -> void
        {
            diagnostics.push_back(ManifestDiagnostic{
                .severity = ManifestDiagnosticSeverity::Error,
                .code = std::move(code),
                .message = std::move(message),
                .source = ManifestSourceRange{
                    .path = provenance.document,
                    .begin = ManifestSourcePosition{.line = provenance.line, .column = provenance.column}}});
        }

        [[nodiscard]] auto ProvenanceValue(const GraphProvenance &value) -> CanonicalValue
        {
            return CanonicalValue::Object{{"column", static_cast<std::int64_t>(value.column)},
                                          {"document", value.document},
                                          {"kind", value.kind},
                                          {"line", static_cast<std::int64_t>(value.line)},
                                          {"owner", value.owner},
                                          {"reason", value.reason}};
        }

        [[nodiscard]] auto IdentityValue(const PlanIdentity &value) -> CanonicalValue
        {
            return CanonicalValue::Object{{"adapter", value.adapter},
                                          {"adapterVersion", value.adapterVersion},
                                          {"compositionIdentity", value.compositionIdentity},
                                          {"identity", value.identity},
                                          {"kind", value.kind}};
        }

        [[nodiscard]] auto StringArray(const std::vector<std::string> &values) -> CanonicalValue
        {
            CanonicalValue::Array result{};
            for (const auto &value : values) result.emplace_back(value);
            return result;
        }

        [[nodiscard]] auto StringMap(const std::map<std::string, std::string, std::less<>> &values) -> CanonicalValue
        {
            CanonicalValue::Object result{};
            for (const auto &[name, value] : values) result.emplace(name, value);
            return result;
        }

        [[nodiscard]] auto ItemKindName(const StagePlanItemKind kind) -> std::string
        {
            switch (kind)
            {
            case StagePlanItemKind::ProductArtifact: return "ProductArtifact";
            case StagePlanItemKind::PluginArtifact: return "PluginArtifact";
            case StagePlanItemKind::RuntimeFile: return "RuntimeFile";
            case StagePlanItemKind::Asset: return "Asset";
            case StagePlanItemKind::Notice: return "Notice";
            case StagePlanItemKind::Symbol: return "Symbol";
            case StagePlanItemKind::ProjectFile: return "ProjectFile";
            }
            return "RuntimeFile";
        }

        [[nodiscard]] auto ContributionKind(const GraphContribution &value) -> StagePlanItemKind
        {
            if (value.kind == "Notice") return StagePlanItemKind::Notice;
            if (value.kind.starts_with("Asset")) return StagePlanItemKind::Asset;
            if (value.kind.starts_with("Project")) return StagePlanItemKind::ProjectFile;
            return StagePlanItemKind::RuntimeFile;
        }

        [[nodiscard]] auto HasGlob(const std::string_view value) -> bool
        {
            return value.find_first_of("*?[") != std::string_view::npos;
        }

        [[nodiscard]] auto Fold(std::string value, const bool enabled) -> std::string
        {
            if (enabled)
                std::ranges::transform(value, value.begin(), [](const unsigned char character) {
                    return static_cast<char>(std::tolower(character));
                });
            return value;
        }

        [[nodiscard]] auto PackageOwner(const std::string_view owner) -> std::string
        {
            const auto separator = owner.find("::");
            return std::string(owner.substr(0, separator));
        }

        [[nodiscard]] auto RelativeTail(const std::string &source, const std::string &pattern) -> std::string
        {
            const auto wildcard = pattern.find_first_of("*?[");
            auto prefix = wildcard == std::string::npos
                              ? std::filesystem::path(pattern).parent_path()
                              : std::filesystem::path(pattern.substr(0, wildcard)).parent_path();
            auto tail = std::filesystem::path(source).lexically_relative(prefix);
            if (tail.empty() || tail == ".") tail = std::filesystem::path(source).filename();
            return tail.generic_string();
        }

        auto AddStageItem(StagePlan &plan, std::map<std::string, std::size_t, std::less<>> &destinations,
                          std::vector<ManifestDiagnostic> &diagnostics, StagePlanItem item,
                          const StagePlanBindings &bindings) -> void
        {
            const auto destination = NormalizeStageDestination(item.destination);
            if (!destination.Succeeded())
            {
                diagnostics.insert(diagnostics.end(), destination.diagnostics.begin(), destination.diagnostics.end());
                return;
            }
            item.destination = destination.value->value;
            const auto key = Fold(item.destination, bindings.targetCaseInsensitive);
            if (const auto existing = destinations.find(key); existing != destinations.end())
            {
                const auto &previous = plan.items[existing->second];
                const auto replacement = bindings.allowedReplacements.find(item.destination);
                if (replacement != bindings.allowedReplacements.end() && replacement->second == item.owner)
                {
                    item.reason += "; explicitly replaces stage item owned by " + previous.owner;
                    plan.items[existing->second] = std::move(item);
                    return;
                }
                AddError(diagnostics, "NGIN7202",
                         "stage destination collision at '" + item.destination + "' between owners '" + previous.owner +
                             "' and '" + item.owner + "'",
                         item.provenance);
                return;
            }
            destinations.emplace(key, plan.items.size());
            plan.items.push_back(std::move(item));
        }

        [[nodiscard]] auto ArtifactSource(const std::map<std::string, std::filesystem::path, std::less<>> &bindings,
                                          const std::string &identity, const std::string &fallback)
            -> std::pair<std::string, bool>
        {
            const auto found = bindings.find(identity);
            return found == bindings.end() ? std::pair{fallback, true}
                                           : std::pair{found->second.lexically_normal().generic_string(), false};
        }

        [[nodiscard]] auto ProductDestination(const GraphProduct &product, const std::string &source) -> std::string
        {
            auto filename = std::filesystem::path(source).filename().generic_string();
            if (filename.empty() || source.starts_with("artifact:")) filename = product.name;
            return (product.artifactKind == ProductArtifactKind::Executable ? "bin/"
                    : product.libraryKind == LibraryKind::Plugin             ? "plugins/"
                                                                             : "lib/") +
                   filename;
        }

        [[nodiscard]] auto StageItemValue(const StagePlanItem &item) -> CanonicalValue
        {
            CanonicalValue::Object value{{"destination", item.destination},
                                          {"identity", item.identity},
                                          {"kind", ItemKindName(item.kind)},
                                          {"owner", item.owner},
                                          {"provenance", ProvenanceValue(item.provenance)},
                                          {"reason", item.reason},
                                          {"source", item.source},
                                          {"symbolicArtifact", item.symbolicArtifact}};
            if (!item.pluginProduct.empty()) value.emplace("pluginProduct", item.pluginProduct);
            return value;
        }

        template <typename Plan, typename Serialize>
        [[nodiscard]] auto Fingerprint(Plan plan, const std::string_view kind, Serialize serialize) -> std::string
        {
            plan.plan.identity.clear();
            return CanonicalFingerprint(kind, {{"plan", serialize(plan)}});
        }

        [[nodiscard]] auto ProductArtifact(const StagePlan &stage, const std::string_view owner)
            -> const StagePlanItem *
        {
            const auto found = std::ranges::find_if(stage.items, [&](const StagePlanItem &item) {
                return (item.kind == StagePlanItemKind::ProductArtifact && item.owner == owner) ||
                       (item.kind == StagePlanItemKind::PluginArtifact && item.pluginProduct == owner);
            });
            return found == stage.items.end() ? nullptr : &*found;
        }

        [[nodiscard]] auto RuntimeVariable(const std::string_view operatingSystem) -> std::string
        {
            if (operatingSystem == "windows") return "PATH";
            if (operatingSystem == "macos" || operatingSystem == "ios") return "DYLD_LIBRARY_PATH";
            return "LD_LIBRARY_PATH";
        }

        [[nodiscard]] auto RuntimeSeparator(const std::string_view operatingSystem) -> std::string
        {
            return operatingSystem == "windows" ? ";" : ":";
        }

        [[nodiscard]] auto PublishCategory(const StagePlanItemKind kind) -> std::string
        {
            if (kind == StagePlanItemKind::Notice) return "Notice";
            if (kind == StagePlanItemKind::PluginArtifact) return "Plugin";
            if (kind == StagePlanItemKind::RuntimeFile) return "Runtime";
            if (kind == StagePlanItemKind::ProductArtifact) return "Product";
            if (kind == StagePlanItemKind::Asset) return "Asset";
            if (kind == StagePlanItemKind::Symbol) return "Symbol";
            return "Project";
        }
    } // namespace

    auto DeriveStagePlan(const ResolvedCompositionGraph &graph, const StagePlanBindings &bindings)
        -> DeploymentPlanResult<StagePlan>
    {
        DeploymentPlanResult<StagePlan> result{};
        const auto &data = graph.Data();
        StagePlan plan{.plan = PlanIdentity{.kind = "StagePlan",
                                            .compositionIdentity = graph.CompositionIdentity(),
                                            .adapter = "NGIN.Stage",
                                            .adapterVersion = "1"},
                       .stageRoot = bindings.stageRoot.lexically_normal().generic_string()};
        if (bindings.stageRoot.empty())
        {
            AddError(result.diagnostics, "NGIN7200", "StagePlan requires a non-empty stage root binding");
            return result;
        }
        std::map<std::string, std::size_t, std::less<>> destinations{};
        if (data.product.libraryKind != LibraryKind::Interface)
        {
            const auto [source, symbolic] = ArtifactSource(bindings.productArtifacts, data.product.identity,
                                                           "artifact:product:" + data.product.identity);
            AddStageItem(plan, destinations, result.diagnostics,
                         StagePlanItem{.identity = "Stage:Product:" + data.product.identity,
                                       .kind = StagePlanItemKind::ProductArtifact,
                                       .owner = data.product.identity,
                                       .reason = "primary product artifact",
                                       .source = source,
                                       .destination = ProductDestination(data.product, source),
                                       .symbolicArtifact = symbolic,
                                       .provenance = data.product.provenance},
                         bindings);
        }
        if (bindings.installInterface && data.product.artifactKind == ProductArtifactKind::Library)
        {
            if (!bindings.importLibrary.empty())
                AddStageItem(plan, destinations, result.diagnostics,
                             {.identity = "Stage:ImportLibrary:" + data.product.identity,
                              .kind = StagePlanItemKind::ProjectFile, .owner = data.product.identity,
                              .reason = "shared library link artifact", .source = bindings.importLibrary.generic_string(),
                              .destination = "lib/" + bindings.importLibrary.filename().generic_string(),
                              .provenance = data.product.provenance}, bindings);
            for (const auto &item : DeriveProductInterface(data).items)
            {
                if (item.kind != "Header") continue;
                auto relative = NormalizeStageDestination(item.path);
                if (!relative.Succeeded())
                {
                    result.diagnostics.insert(result.diagnostics.end(), relative.diagnostics.begin(), relative.diagnostics.end());
                    continue;
                }
                const auto &root = item.generated ? bindings.generatedRoot : bindings.projectRoot;
                AddStageItem(plan, destinations, result.diagnostics,
                             {.identity = "Stage:Header:" + item.identity, .kind = StagePlanItemKind::ProjectFile,
                              .owner = data.product.identity, .reason = "exported library header",
                              .source = (root / item.path).generic_string(),
                              .destination = "include/" + data.product.name + "/" + relative.value->value,
                              .provenance = item.provenance}, bindings);
            }
        }
        for (const auto &plugin : data.plugins)
        {
            const auto [source, symbolic] =
                ArtifactSource(bindings.pluginArtifacts, plugin.identity, "artifact:plugin:" + plugin.identity);
            auto filename = std::filesystem::path(source).filename().generic_string();
            if (filename.empty() || symbolic) filename = plugin.exportName;
            AddStageItem(plan, destinations, result.diagnostics,
                         StagePlanItem{.identity = "Stage:Plugin:" + plugin.identity,
                                       .kind = StagePlanItemKind::PluginArtifact,
                                       .owner = plugin.identity,
                                       .reason = "active Plugin deployment artifact; "
                                                 "loading remains application-owned",
                                       .source = source,
                                       .destination = "plugins/" + filename,
                                       .symbolicArtifact = symbolic,
                                       .pluginProduct = plugin.product,
                                       .provenance = plugin.provenance},
                         bindings);
        }
        for (const auto &[owner, symbols] : bindings.symbolArtifacts)
            for (const auto &symbol : symbols)
            {
                const auto filename = symbol.filename().generic_string();
                if (filename.empty())
                {
                    AddError(result.diagnostics, "NGIN7201",
                             "symbol artifact has no filename for owner '" + owner + "'");
                    continue;
                }
                AddStageItem(plan, destinations, result.diagnostics,
                             StagePlanItem{.identity = "Stage:Symbol:" + owner + ":" + filename,
                                           .kind = StagePlanItemKind::Symbol,
                                           .owner = owner,
                                           .reason = "debug symbol artifact binding",
                                           .source = symbol.lexically_normal().generic_string(),
                                           .destination = "symbols/" + filename},
                             bindings);
            }
        for (const auto &contribution : data.contributions)
        {
            const auto projectOwned = contribution.owner == data.product.identity;
            const auto packageOwner = PackageOwner(contribution.owner);
            const auto packageRoot = bindings.packageRoots.find(packageOwner);
            const auto root = projectOwned                                 ? bindings.projectRoot
                              : packageRoot == bindings.packageRoots.end() ? std::filesystem::path{}
                                                                           : packageRoot->second;
            if (root.empty())
            {
                AddError(result.diagnostics, "NGIN7201",
                         "no source root binding for stage owner '" + contribution.owner + "'",
                         contribution.provenance);
                continue;
            }
            const auto directoryContribution = contribution.kind.ends_with("Directory");
            std::vector<PortablePath> matches{};
            if (directoryContribution)
            {
                const auto directory = root / std::filesystem::path(contribution.include);
                std::error_code error{};
                if (!std::filesystem::is_directory(directory, error))
                {
                    AddError(result.diagnostics, "NGIN7201",
                             "stage directory source is missing: " + directory.generic_string(),
                             contribution.provenance);
                    continue;
                }
                const auto &allowed = projectOwned && !bindings.workspaceRoot.empty() ? bindings.workspaceRoot : root;
                const auto resolved = ResolvePortablePath({.value = contribution.include}, root, allowed, allowed);
                if (!resolved.Succeeded())
                {
                    result.diagnostics.insert(result.diagnostics.end(), resolved.diagnostics.begin(),
                                              resolved.diagnostics.end());
                    continue;
                }
                const auto canonical = std::filesystem::canonical(directory, error);
                auto authored = (std::filesystem::weakly_canonical(root) / contribution.include).lexically_normal();
                if (authored.filename().empty()) authored = authored.parent_path();
                if (error || (!bindings.allowSymlinks && canonical != authored))
                {
                    AddError(result.diagnostics, "NGIN7201", "cannot stage directory through a symlink: " +
                             contribution.include, contribution.provenance);
                    continue;
                }
                auto expanded = ExpandPortableGlob(canonical, "**", bindings.targetCaseInsensitive, {},
                                                   bindings.allowSymlinks);
                result.diagnostics.insert(result.diagnostics.end(), expanded.diagnostics.begin(),
                                          expanded.diagnostics.end());
                matches = std::move(expanded.matches);
            }
            else if (HasGlob(contribution.include))
            {
                auto expanded = ExpandPortableGlob(root, contribution.include, bindings.targetCaseInsensitive, {},
                                                   bindings.allowSymlinks);
                result.diagnostics.insert(result.diagnostics.end(), expanded.diagnostics.begin(),
                                          expanded.diagnostics.end());
                matches = std::move(expanded.matches);
                if (matches.empty() && expanded.diagnostics.empty())
                    AddError(result.diagnostics, "NGIN7201",
                             "stage file pattern matched no files: " + contribution.include, contribution.provenance);
            }
            else
            {
                const auto source = root / std::filesystem::path(contribution.include);
                std::error_code error{};
                if (!std::filesystem::is_regular_file(source, error))
                {
                    AddError(result.diagnostics, "NGIN7201", "stage file source is missing: " + source.generic_string(),
                             contribution.provenance);
                    continue;
                }
                matches.push_back(PortablePath{.value = contribution.include});
            }
            for (const auto &match : matches)
            {
                const auto packageStyleDestination = !projectOwned;
                auto destination = contribution.destination;
                if (directoryContribution)
                    destination += "/" + match.value;
                else if (HasGlob(contribution.include) || packageStyleDestination)
                    destination += "/" + RelativeTail(match.value, contribution.include);
                const auto sourceRoot = directoryContribution ? root / contribution.include : root;
                AddStageItem(
                    plan, destinations, result.diagnostics,
                    StagePlanItem{.identity = "Stage:Contribution:" + contribution.identity + ":" + match.value,
                                  .kind = ContributionKind(contribution),
                                  .owner = contribution.owner,
                                  .reason = contribution.provenance.reason,
                                  .source =
                                      (sourceRoot / std::filesystem::path(match.value)).lexically_normal().generic_string(),
                                  .destination = destination,
                                  .provenance = contribution.provenance},
                    bindings);
            }
        }
        if (!result.diagnostics.empty()) return result;
        std::ranges::sort(plan.items, {}, &StagePlanItem::identity);
        plan.plan.identity = FingerprintStagePlan(plan);
        result.plan = std::move(plan);
        return result;
    }

    auto DeriveRunPlan(const ResolvedCompositionGraph &graph, const StagePlan &stage,
                       const StagePlanBindings &bindings, std::optional<std::string> runName)
        -> DeploymentPlanResult<RunPlan>
    {
        DeploymentPlanResult<RunPlan> result{};
        const auto &runs = graph.Data().runs;
        if (runs.empty())
        {
            AddError(result.diagnostics, "NGIN7210", "project has no Run intent");
            return result;
        }
        const GraphRun *selected = nullptr;
        if (runName.has_value())
        {
            const auto found = std::ranges::find(runs, *runName, &GraphRun::name);
            if (found != runs.end()) selected = &*found;
        }
        else
        {
            const auto found = std::ranges::find(runs, true, &GraphRun::defaultRun);
            selected = found != runs.end() ? &*found : runs.size() == 1 ? &runs.front() : nullptr;
        }
        if (selected == nullptr)
        {
            AddError(result.diagnostics, "NGIN7210",
                     runName.has_value() ? "unknown Run '" + *runName + "'"
                                            : "multiple Run definitions require a name or Default");
            return result;
        }
        RunPlan plan{.plan = PlanIdentity{.kind = "RunPlan",
                                             .compositionIdentity = graph.CompositionIdentity(),
                                             .adapter = "NGIN.Process",
                                             .adapterVersion = "1"},
                        .name = selected->name,
                        .workingDirectory =
                            (std::filesystem::path(stage.stageRoot) / std::filesystem::path(selected->workingDirectory))
                                .lexically_normal()
                                .generic_string(),
                        .arguments = selected->arguments,
                        .environment = selected->environment,
                        .secretReferences = selected->secrets};
        if (selected->workingDirectory != "." && !NormalizeStageDestination(selected->workingDirectory).Succeeded())
        {
            AddError(result.diagnostics, "NGIN7210", "Run WorkingDirectory escapes the stage root",
                     selected->provenance);
            return result;
        }
        if (selected->executableKind == "Product")
        {
            if (selected->executable != graph.Data().product.name)
            {
                AddError(result.diagnostics, "NGIN7210",
                         "Run selects unknown Product '" + selected->executable + "'", selected->provenance);
                return result;
            }
            const auto *artifact = ProductArtifact(stage, graph.Data().product.identity);
            if (artifact == nullptr)
                AddError(result.diagnostics, "NGIN7210", "Run product has no staged artifact", selected->provenance);
            else
            {
                plan.executable = artifact->symbolicArtifact
                                      ? artifact->source
                                      : (std::filesystem::path(stage.stageRoot) / artifact->destination)
                                            .lexically_normal()
                                            .generic_string();
                plan.symbolicExecutable = artifact->symbolicArtifact;
                plan.prerequisites.push_back(artifact->identity);
            }
        }
        else
        {
            const auto separator = selected->executable.rfind("::");
            const auto active =
                separator == std::string::npos
                    ? graph.Data().exports.end()
                    : std::ranges::find_if(graph.Data().exports, [&](const GraphExport &candidate) {
                          const auto package = std::ranges::find(graph.Data().packages, candidate.packageInstance,
                                                                 &GraphPackageInstance::identity);
                          return package != graph.Data().packages.end() && candidate.kind == ExportUseKind::Tool &&
                                 package->coordinate.name == selected->executable.substr(0, separator) &&
                                 candidate.name == selected->executable.substr(separator + 2);
                      });
            if (active == graph.Data().exports.end())
            {
                AddError(result.diagnostics, "NGIN7210",
                         "Run Tool is not an active Tool Export: '" + selected->executable + "'",
                         selected->provenance);
                return result;
            }
            const auto found = bindings.toolArtifacts.find(selected->executable);
            plan.executable = found == bindings.toolArtifacts.end() ? "artifact:tool:" + selected->executable
                                                                    : found->second.lexically_normal().generic_string();
            plan.symbolicExecutable = found == bindings.toolArtifacts.end();
        }
        const auto variable = RuntimeVariable(graph.Data().selection.targetOperatingSystem);
        const auto libraryPath = (std::filesystem::path(stage.stageRoot) / "lib").lexically_normal().generic_string();
        if (const auto current = plan.environment.find(variable); current != plan.environment.end())
            current->second =
                libraryPath + RuntimeSeparator(graph.Data().selection.targetOperatingSystem) + current->second;
        else
            plan.environment.emplace(variable, libraryPath);
        if (!result.diagnostics.empty()) return result;
        std::ranges::sort(plan.prerequisites);
        plan.plan.identity = FingerprintRunPlan(plan);
        result.plan = std::move(plan);
        return result;
    }

    auto DeriveTestPlan(const ResolvedCompositionGraph &graph, const StagePlan &stage,
                        const std::optional<std::string> testName) -> DeploymentPlanResult<TestPlan>
    {
        DeploymentPlanResult<TestPlan> result{};
        if (graph.Data().tests.empty())
        {
            AddError(result.diagnostics, "NGIN7220", "project has no Test registration");
            return result;
        }
        const auto registration = testName.has_value()
                                      ? std::ranges::find(graph.Data().tests, *testName, &GraphTestRegistration::name)
                                      : graph.Data().tests.begin();
        if (registration == graph.Data().tests.end())
        {
            AddError(result.diagnostics, "NGIN7220", "unknown Test '" + testName.value_or("") + "'");
            return result;
        }
        const auto *artifact = ProductArtifact(stage, graph.Data().product.identity);
        if (artifact == nullptr)
        {
            AddError(result.diagnostics, "NGIN7220", "TestPlan requires a product artifact");
            return result;
        }
        TestPlan plan{.plan = PlanIdentity{.kind = "TestPlan",
                                           .compositionIdentity = graph.CompositionIdentity(),
                                           .adapter = "NGIN.Test",
                                           .adapterVersion = "1"},
                      .name = registration->name,
                      .executable = artifact->symbolicArtifact
                                        ? artifact->source
                                        : (std::filesystem::path(stage.stageRoot) / artifact->destination)
                                              .lexically_normal()
                                              .generic_string(),
                      .symbolicExecutable = artifact->symbolicArtifact,
                      .arguments = registration->arguments,
                      .environment = registration->environment,
                      .timeoutSeconds = registration->timeoutSeconds};
        for (const auto &edge : graph.Data().edges)
            if (edge.kind == "ProjectDependency" && edge.context == "Test") plan.dependencyInstances.push_back(edge.to);
        std::ranges::sort(plan.dependencyInstances);
        plan.dependencyInstances.erase(std::unique(plan.dependencyInstances.begin(), plan.dependencyInstances.end()),
                                       plan.dependencyInstances.end());
        plan.plan.identity = FingerprintTestPlan(plan);
        result.plan = std::move(plan);
        return result;
    }

    auto DeriveBenchmarkPlan(const ResolvedCompositionGraph &graph, const StagePlan &stage,
                             const std::optional<std::string> benchmarkName)
        -> DeploymentPlanResult<BenchmarkPlan>
    {
        DeploymentPlanResult<BenchmarkPlan> result{};
        if (graph.Data().benchmarks.empty())
        {
            AddError(result.diagnostics, "NGIN7221", "project has no Benchmark registration");
            return result;
        }
        const auto registration = benchmarkName.has_value()
                                      ? std::ranges::find(graph.Data().benchmarks, *benchmarkName,
                                                          &GraphBenchmarkRegistration::name)
                                      : graph.Data().benchmarks.begin();
        if (registration == graph.Data().benchmarks.end())
        {
            AddError(result.diagnostics, "NGIN7221", "unknown Benchmark '" + benchmarkName.value_or("") + "'");
            return result;
        }
        const auto *artifact = ProductArtifact(stage, graph.Data().product.identity);
        if (artifact == nullptr)
        {
            AddError(result.diagnostics, "NGIN7221", "BenchmarkPlan requires a product artifact");
            return result;
        }
        BenchmarkPlan plan{};
        plan.plan = PlanIdentity{.kind = "BenchmarkPlan",
                                 .compositionIdentity = graph.CompositionIdentity(),
                                 .adapter = "NGIN.Benchmark",
                                 .adapterVersion = "1"};
        plan.name = registration->name;
        plan.executable = artifact->symbolicArtifact
                              ? artifact->source
                              : (std::filesystem::path(stage.stageRoot) / artifact->destination)
                                    .lexically_normal()
                                    .generic_string();
        plan.symbolicExecutable = artifact->symbolicArtifact;
        plan.arguments = registration->arguments;
        plan.environment = registration->environment;
        plan.timeoutSeconds = registration->timeoutSeconds;
        plan.repetitions = registration->repetitions;
        plan.warmupSeconds = registration->warmupSeconds;
        for (const auto &edge : graph.Data().edges)
            if (edge.kind == "ProjectDependency" && edge.context == "Benchmark")
                plan.dependencyInstances.push_back(edge.to);
        std::ranges::sort(plan.dependencyInstances);
        plan.dependencyInstances.erase(
            std::unique(plan.dependencyInstances.begin(), plan.dependencyInstances.end()),
            plan.dependencyInstances.end());
        plan.plan.identity = FingerprintBenchmarkPlan(plan);
        result.plan = std::move(plan);
        return result;
    }

    auto DerivePublishPlan(const ResolvedCompositionGraph &graph, const StagePlan &stage,
                           const std::string_view publishName) -> DeploymentPlanResult<PublishPlan>
    {
        DeploymentPlanResult<PublishPlan> result{};
        const auto found = std::ranges::find(graph.Data().publishes, publishName, &GraphPublish::name);
        if (found == graph.Data().publishes.end())
        {
            AddError(result.diagnostics, "NGIN7230", "unknown Publish '" + std::string(publishName) + "'");
            return result;
        }
        const auto values = std::map<std::string, PlaceholderValue, std::less<>>{
            {"project.name", {PlaceholderType::Identifier, graph.Data().product.name}},
            {"project.version", {PlaceholderType::SemanticVersion, graph.Data().product.version.value_or("0.0.0")}},
            {"configuration", {PlaceholderType::Identifier, graph.Data().selection.configuration}},
            {"target.os", {PlaceholderType::Identifier, graph.Data().selection.targetOperatingSystem}},
            {"target.architecture", {PlaceholderType::Identifier, graph.Data().selection.targetArchitecture}},
            {"output.name", {PlaceholderType::Filename, graph.Data().product.name}}};
        const auto output = ExpandPlaceholders(found->output, PlaceholderPhase::Publish, values, true);
        if (!output.Succeeded())
        {
            result.diagnostics = output.diagnostics;
            return result;
        }
        const auto normalizedOutput = NormalizeStageDestination(*output.value);
        if (!normalizedOutput.Succeeded())
        {
            result.diagnostics = normalizedOutput.diagnostics;
            return result;
        }
        PublishPlan plan{.plan = PlanIdentity{.kind = "PublishPlan",
                                              .compositionIdentity = graph.CompositionIdentity(),
                                              .adapter = "NGIN.Publisher",
                                              .adapterVersion = "1"},
                         .name = found->name,
                         .outputKind = found->outputKind,
                         .format = found->format,
                         .output = normalizedOutput.value->value,
                         .license = graph.Data().product.license};
        for (const auto &item : stage.items)
            plan.inputs.push_back(PublishPlanInput{.stageItem = item.identity,
                                                   .owner = item.owner,
                                                   .category = PublishCategory(item.kind),
                                                   .source = item.source,
                                                   .destination = item.destination,
                                                   .reason = item.reason});
        const auto cpsDestination = "share/cps/" + graph.Data().product.name + ".cps";
        plan.inputs.push_back(PublishPlanInput{.stageItem = graph.Data().product.identity + ":PublishedCPS",
                                               .owner = graph.Data().product.identity,
                                               .category = "Metadata",
                                               .source = (std::filesystem::path(stage.stageRoot) / cpsDestination)
                                                             .lexically_normal()
                                                             .generic_string(),
                                               .destination = cpsDestination,
                                               .reason = "generated portable CPS component metadata"});
        for (const auto &edge : graph.Data().edges)
            if (edge.kind == "ProjectDependency" && edge.context == "Publish" && edge.scope == publishName)
                plan.dependencyInstances.push_back(edge.to);
        std::ranges::sort(plan.inputs, {}, &PublishPlanInput::stageItem);
        std::ranges::sort(plan.dependencyInstances);
        plan.dependencyInstances.erase(std::unique(plan.dependencyInstances.begin(), plan.dependencyInstances.end()),
                                       plan.dependencyInstances.end());
        plan.plan.identity = FingerprintPublishPlan(plan);
        result.plan = std::move(plan);
        return result;
    }

    auto SerializeStagePlan(const StagePlan &plan) -> std::string
    {
        CanonicalValue::Array items{};
        for (const auto &item : plan.items) items.push_back(StageItemValue(item));
        return SerializeCanonical(CanonicalValue::Object{{"items", items},
                                                         {"kind", "NGIN.StagePlan"},
                                                         {"plan", IdentityValue(plan.plan)},
                                                         {"stageRoot", plan.stageRoot}});
    }

    auto SerializeRunPlan(const RunPlan &plan) -> std::string
    {
        return SerializeCanonical(CanonicalValue::Object{{"arguments", StringArray(plan.arguments)},
                                                         {"environment", StringMap(plan.environment)},
                                                         {"executable", plan.executable},
                                                         {"kind", "NGIN.RunPlan"},
                                                         {"name", plan.name},
                                                         {"plan", IdentityValue(plan.plan)},
                                                         {"prerequisites", StringArray(plan.prerequisites)},
                                                         {"secretReferences", StringMap(plan.secretReferences)},
                                                         {"symbolicExecutable", plan.symbolicExecutable},
                                                         {"workingDirectory", plan.workingDirectory}});
    }

    auto SerializeTestPlan(const TestPlan &plan) -> std::string
    {
        return SerializeCanonical(CanonicalValue::Object{{"arguments", StringArray(plan.arguments)},
                                                         {"dependencyInstances", StringArray(plan.dependencyInstances)},
                                                         {"environment", StringMap(plan.environment)},
                                                         {"executable", plan.executable},
                                                         {"kind", "NGIN.TestPlan"},
                                                         {"name", plan.name},
                                                         {"plan", IdentityValue(plan.plan)},
                                                         {"symbolicExecutable", plan.symbolicExecutable},
                                                         {"timeoutSeconds", plan.timeoutSeconds.has_value()
                                                                                ? CanonicalValue{*plan.timeoutSeconds}
                                                                                : CanonicalValue{nullptr}}});
    }

    auto SerializeBenchmarkPlan(const BenchmarkPlan &plan) -> std::string
    {
        return SerializeCanonical(CanonicalValue::Object{
            {"arguments", StringArray(plan.arguments)},
            {"dependencyInstances", StringArray(plan.dependencyInstances)},
            {"environment", StringMap(plan.environment)},
            {"executable", plan.executable},
            {"kind", "NGIN.BenchmarkPlan"},
            {"name", plan.name},
            {"plan", IdentityValue(plan.plan)},
            {"repetitions", plan.repetitions.has_value() ? CanonicalValue{*plan.repetitions} : CanonicalValue{nullptr}},
            {"symbolicExecutable", plan.symbolicExecutable},
            {"timeoutSeconds", plan.timeoutSeconds.has_value() ? CanonicalValue{*plan.timeoutSeconds}
                                                                : CanonicalValue{nullptr}},
            {"warmupSeconds", plan.warmupSeconds.has_value() ? CanonicalValue{*plan.warmupSeconds}
                                                              : CanonicalValue{nullptr}},
        });
    }

    auto SerializePublishPlan(const PublishPlan &plan) -> std::string
    {
        CanonicalValue::Array inputs{};
        for (const auto &input : plan.inputs)
            inputs.push_back(CanonicalValue::Object{{"category", input.category},
                                                    {"destination", input.destination},
                                                    {"owner", input.owner},
                                                    {"reason", input.reason},
                                                    {"source", input.source},
                                                    {"stageItem", input.stageItem}});
        CanonicalValue::Object root{{"dependencyInstances", StringArray(plan.dependencyInstances)},
                                    {"format", plan.format},
                                    {"inputs", inputs},
                                    {"kind", "NGIN.PublishPlan"},
                                    {"name", plan.name},
                                    {"output", plan.output},
                                    {"outputKind", plan.outputKind},
                                    {"plan", IdentityValue(plan.plan)}};
        if (plan.license.has_value()) root.emplace("license", *plan.license);
        return SerializeCanonical(root);
    }

    auto GenerateCpsDescription(const ResolvedCompositionGraph &graph, const StagePlan &stage,
                                const std::map<std::string, std::string> &projectVersions) -> std::string
    {
        const auto &product = graph.Data().product;
        auto type = std::string{"executable"};
        if (product.artifactKind == ProductArtifactKind::Library)
        {
            if (product.libraryKind == LibraryKind::Static) type = "archive";
            else if (product.libraryKind == LibraryKind::Shared) type = "dylib";
            else if (product.libraryKind == LibraryKind::Interface) type = "interface";
            else if (product.libraryKind == LibraryKind::Plugin) type = "module";
        }
        CanonicalValue::Object component{{"type", type}};
        if (type != "interface")
        {
            if (const auto *artifact = ProductArtifact(stage, product.identity))
                component.emplace("location", "@prefix@/" + artifact->destination);
            const auto linker = std::ranges::find(stage.items, "Stage:ImportLibrary:" + product.identity, &StagePlanItem::identity);
            if (linker != stage.items.end()) component.emplace("link_location", "@prefix@/" + linker->destination);
        }
        const auto usage = DeriveProductInterface(graph.Data());
        CanonicalValue::Array requirements{}, linkOnly{};
        CanonicalValue::Object dependencies{};
        for (const auto &link : usage.links)
        {
            if (product.artifactKind != ProductArtifactKind::Library) continue;
            if (link.visibility == "Private" && product.libraryKind != LibraryKind::Static) continue;
            auto &items = link.visibility == "Private" ? linkOnly : requirements;
            const CanonicalValue reference{link.package + ":" + link.component};
            if (!std::ranges::contains(items, reference)) items.push_back(reference);
            const auto package = std::ranges::find_if(graph.Data().packages, [&](const auto &p) {
                return p.context == PackageInstanceContext::Target && p.coordinate.name == link.package;
            });
            const auto version = link.project ? projectVersions.at(link.package) : package->coordinate.exactVersion;
            CanonicalValue::Object bounds{{"version", version}, {"x_ngin_exact", version}};
            if (const auto wide = product.publishedCompatibility.find(link.package); wide != product.publishedCompatibility.end())
            {
                const auto range = CompatibleConstraint(wide->second, {});
                const auto built = ParseSemanticVersion(version);
                if (!range || !built || !VersionConstraintContains(*range, *built))
                    throw std::runtime_error("published compatibility excludes the build's " + link.package + "@" + version);
                const auto &min = range->lower->version;
                bounds = {{"x_ngin_compatible", wide->second}, {"version", std::to_string(min.major) + "." +
                          std::to_string(min.minor) + "." + std::to_string(min.patch)}};
            }
            if (!link.project && !package->artifactOptions.empty())
            {
                CanonicalValue::Object options{};
                for (const auto &[key, value] : package->artifactOptions) options.emplace(key, value);
                bounds.emplace("x_ngin_options", std::move(options));
            }
            dependencies.emplace(link.package, std::move(bounds));
        }
        for (const auto &[name, _] : product.publishedCompatibility)
            if (!dependencies.contains(name)) throw std::runtime_error("unknown published dependency " + name + " on " + product.name);
        if (!requirements.empty()) component.emplace("requires", std::move(requirements));
        if (!linkOnly.empty()) component.emplace("link_requires", std::move(linkOnly));
        CanonicalValue::Array includes{};
        CanonicalValue::Array definitions{};
        CanonicalValue::Array compileFlags{};
        CanonicalValue::Array linkFlags{};
        for (const auto &item : usage.items)
        {
            if (item.kind == "IncludeDirectory") includes.emplace_back("@prefix@/" + (product.artifactKind == ProductArtifactKind::Library ? "include/" + product.name + "/" : "") + item.path);
            else if (item.kind == "Define")
                definitions.emplace_back(CanonicalValue::Object{{item.path, item.value.has_value()
                                                                               ? CanonicalValue{*item.value}
                                                                               : CanonicalValue{nullptr}}});
            else if (item.kind == "CompileOption") compileFlags.emplace_back(item.path);
            else if (item.kind == "LinkOption") linkFlags.emplace_back(item.path);
        }
        if (!includes.empty()) component.emplace("includes", includes);
        if (!definitions.empty())
        {
            CanonicalValue::Object allDefinitions{};
            for (const auto &definition : definitions)
                for (const auto &[name, value] : std::get<CanonicalValue::Object>(definition.value))
                    allDefinitions.emplace(name, value);
            component.emplace("definitions", CanonicalValue::Object{{"*", std::move(allDefinitions)}});
        }
        if (!compileFlags.empty()) component.emplace("compile_flags", compileFlags);
        if (!linkFlags.empty()) component.emplace("link_flags", linkFlags);
        CanonicalValue::Object components{};
        components.emplace(product.name, std::move(component));
        CanonicalValue::Object abi{};
        if (type != "interface")
        {
            const auto &s = graph.Data().selection;
            abi = {{"os", s.targetOperatingSystem}, {"arch", s.targetArchitecture}, {"runtime", s.runtimeLibrary},
                   {"compiler", s.compiler == "default" ? "" : s.compiler}, {"compilerVersion", s.compilerVersion}};
        }
        return SerializeCanonical(CanonicalValue::Object{
            {"components", components}, {"x_ngin_abi", std::move(abi)},
            {"cps_path", "@prefix@/share/cps"}, {"requires", std::move(dependencies)},
            {"cps_version", "0.15.0"},
            {"default_components", CanonicalValue::Array{product.name}},
            {"name", product.name},
            {"version", product.version.value_or("0.0.0")}});
    }

    auto FingerprintStagePlan(const StagePlan &plan) -> std::string
    {
        return Fingerprint(plan, "StagePlanFingerprint", SerializeStagePlan);
    }
    auto FingerprintRunPlan(const RunPlan &plan) -> std::string
    {
        return Fingerprint(plan, "RunPlanFingerprint", SerializeRunPlan);
    }
    auto FingerprintTestPlan(const TestPlan &plan) -> std::string
    {
        return Fingerprint(plan, "TestPlanFingerprint", SerializeTestPlan);
    }
    auto FingerprintBenchmarkPlan(const BenchmarkPlan &plan) -> std::string
    {
        return Fingerprint(plan, "BenchmarkPlanFingerprint", SerializeBenchmarkPlan);
    }
    auto FingerprintPublishPlan(const PublishPlan &plan) -> std::string
    {
        return Fingerprint(plan, "PublishPlanFingerprint", SerializePublishPlan);
    }

    auto StageTransactionDirectory(const std::filesystem::path &stageRoot) -> std::filesystem::path
    {
        return stageRoot.parent_path() / ("." + stageRoot.filename().string() + "-transaction");
    }

    auto ExecuteStagePlan(const StagePlan &plan) -> StageExecutionResult
    {
        namespace fs = std::filesystem;
        StageExecutionResult result{};
        try
        {
            if (plan.stageRoot.empty()) throw std::runtime_error("empty stage root");
            const auto root = fs::absolute(plan.stageRoot).lexically_normal();
            if (root.filename().empty() || fs::is_symlink(root)) throw std::runtime_error("invalid stage root");
            const auto state = StageTransactionDirectory(root);
            if (fs::is_symlink(state)) throw std::runtime_error("stage transaction directory is a symlink");
            fs::create_directories(state);
            ExclusiveFileLock writer(state / "lock");
            const auto next = state / "next";
            const auto previous = state / "previous";
            if (fs::exists(previous) && !fs::exists(root)) fs::rename(previous, root);
            fs::remove_all(previous);
            fs::remove_all(next);
            fs::create_directory(next);
            for (const auto &item : plan.items)
            {
                const auto path = NormalizeStageDestination(item.destination);
                if (!path.Succeeded()) throw std::runtime_error("invalid stage destination: " + item.destination);
                if (item.symbolicArtifact) throw std::runtime_error("unresolved stage artifact: " + item.source);
                const auto destination = next / path.value->value;
                fs::create_directories(destination.parent_path());
                fs::copy_file(item.source, destination);
                result.written.push_back(root / path.value->value);
            }
            {
                std::ofstream receipt(state / "next.plan", std::ios::binary | std::ios::trunc);
                receipt.exceptions(std::ios::failbit | std::ios::badbit);
                receipt << FingerprintStagePlan(plan);
                receipt.close();
            }
            if (fs::exists(root)) fs::rename(root, previous);
            try
            {
                fs::rename(next, root);
                fs::rename(state / "next.plan", state / "installed.plan");
            }
            catch (...)
            {
                if (fs::exists(root)) fs::rename(root, next);
                if (fs::exists(previous)) fs::rename(previous, root);
                throw;
            }
            // Old files can still be open. Retry cleanup on the next publication.
            std::error_code ignored;
            fs::remove_all(previous, ignored);
        }
        catch (const std::exception &error)
        {
            result.written.clear();
            AddError(result.diagnostics, "NGIN7240", error.what());
        }
        std::ranges::sort(result.written);
        return result;
    }

    auto GeneratePublishProject(const PublishPlan &plan, const GraphProduct &product) -> std::string
    {
        const auto literal = [](std::string_view value) {
            std::string equals{};
            while (value.find("]" + equals + "]") != std::string_view::npos || value.ends_with("]" + equals))
                equals += '=';
            return "[" + equals + "[" + std::string(value) + "]" + equals + "]";
        };
        std::ostringstream out{};
        out << "# Generated from NGIN.PublishPlan " << plan.plan.identity << "\n"
            << "cmake_minimum_required(VERSION 3.25)\nproject(NginPublish LANGUAGES NONE)\n";
        for (const auto &input : plan.inputs)
        {
            const auto dest = std::filesystem::path(input.destination);
            // Preserve executable bits on tools and assets. Bind the install prefix only at install time.
            const auto code = "set(subdir " + literal(dest.parent_path().generic_string()) + ")\n" +
                              "file(INSTALL DESTINATION \"${CMAKE_INSTALL_PREFIX}/${subdir}\" TYPE FILE FILES " +
                              literal(std::filesystem::absolute(input.source).generic_string()) +
                              " USE_SOURCE_PERMISSIONS RENAME " +
                              literal(dest.filename().generic_string()) + ")";
            out << "install(CODE " << literal(code) << ")\n";
        }
        if (plan.outputKind == "Folder") return out.str();

        const auto generator = plan.format == "zip" ? "ZIP" : plan.format == "tgz" ? "TGZ" :
                               plan.format == "msi" ? "WIX" : "DEB";
        out << "set(CPACK_GENERATOR \"" << generator << "\")\n"
            << "set(CPACK_PACKAGE_NAME " << literal(product.name) << ")\n"
            << "set(CPACK_PACKAGE_VERSION " << literal(product.version.value_or("0.0.0")) << ")\n"
            << "set(CPACK_PACKAGE_FILE_NAME " << literal(std::filesystem::path(plan.output).stem().string()) << ")\n";
        if (plan.license)
            out << "set(CPACK_PACKAGE_DESCRIPTION_SUMMARY " << literal(product.name + " - " + *plan.license) << ")\n";
        if (plan.format == "tgz" || plan.format == "zip")
            out << "set(CPACK_ARCHIVE_FILE_EXTENSION " << literal(std::filesystem::path(plan.output).extension().string()) << ")\n";
        if (plan.format == "deb")
            out << "set(CPACK_DEBIAN_PACKAGE_MAINTAINER " << literal(product.name) << ")\n";
        if (plan.format == "msi")
            out << "find_program(wix_dotnet wix)\nif(wix_dotnet AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.30)\n"
                   "  set(CPACK_WIX_VERSION 4)\nendif()\n";
        out << "include(CPack)\n";
        return out.str();
    }
} // namespace NGIN::CLI
