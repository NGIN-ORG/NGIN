#include "SemanticResolver.hpp"

#include "ActionModel.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace NGIN::CLI
{
    namespace
    {
        struct PendingOrigin
        {
            std::string from{};
            std::string kind{};
            RequirementVisibility visibility{RequirementVisibility::Private};
            ManifestSourceRange source{};
            std::string reason{};
            std::string scope{};
            std::string requirement{};
            std::string requestedExport{};
        };

        struct PendingPackage
        {
            std::string name{};
            PackageInstanceContext context{PackageInstanceContext::Target};
            std::optional<std::string> sourceBinding{};
            std::vector<SourcedVersionConstraint> constraints{};
            std::vector<ExportUse> exports{};
            std::map<std::string, std::vector<std::string>, std::less<>> optionValues{};
            bool activateDefaults{false};
            std::vector<PendingOrigin> origins{};
        };

        struct ResolvedPackageState
        {
            PendingPackage request{};
            PackageProviderResult provider{};
            AuthoredPackageManifest authored{};
            SemanticPackage package{};
            ResolvedPackageOptions options{};
            PackageInstance instance{};
            ActivePackageExports activation{};
        };

        struct ParsedProviderPackage
        {
            AuthoredPackageManifest authored{};
            SemanticPackage semantic{};
        };

        auto AddError(std::vector<ManifestDiagnostic> &diagnostics, std::string code, std::string message,
                      const ManifestSourceRange &source = {}, std::vector<ManifestSourceRange> related = {}) -> void
        {
            diagnostics.push_back(ManifestDiagnostic{.severity = ManifestDiagnosticSeverity::Error,
                                                     .code = std::move(code),
                                                     .message = std::move(message),
                                                     .source = source,
                                                     .relatedSources = std::move(related)});
        }

        [[nodiscard]] auto ContextName(const PackageInstanceContext context) -> std::string
        {
            return context == PackageInstanceContext::Host ? "Host" : "Target";
        }

        [[nodiscard]] auto DependencyContextName(const DependencyContext context) -> std::string
        {
            switch (context)
            {
            case DependencyContext::Target: return "Target";
            case DependencyContext::Test: return "Test";
            case DependencyContext::Benchmark: return "Benchmark";
            case DependencyContext::Publish: return "Publish";
            }
            return "Target";
        }

        [[nodiscard]] auto ExportKindName(const ExportUseKind kind) -> std::string
        {
            switch (kind)
            {
            case ExportUseKind::Library: return "Library";
            case ExportUseKind::Tool: return "Tool";
            case ExportUseKind::Plugin: return "Plugin";
            case ExportUseKind::Action: return "Action";
            case ExportUseKind::Asset: return "Asset";
            }
            return "Library";
        }

        [[nodiscard]] auto BuildKindName(const BuildItemKind kind) -> std::string
        {
            switch (kind)
            {
            case BuildItemKind::Source: return "Source";
            case BuildItemKind::Header: return "Header";
            case BuildItemKind::CxxModule: return "CxxModule";
            case BuildItemKind::Resource: return "Resource";
            case BuildItemKind::IncludeDirectory: return "IncludeDirectory";
            case BuildItemKind::Define: return "Define";
            case BuildItemKind::CompileOption: return "CompileOption";
            case BuildItemKind::LinkOption: return "LinkOption";
            case BuildItemKind::PrecompiledHeader: return "PrecompiledHeader";
            }
            return "Source";
        }

        [[nodiscard]] auto PublishKindName(const PublishOutputKind kind) -> std::string
        {
            switch (kind)
            {
            case PublishOutputKind::Folder: return "Folder";
            case PublishOutputKind::Archive: return "Archive";
            case PublishOutputKind::Installer: return "Installer";
            }
            return "Folder";
        }

        [[nodiscard]] auto VisibilityName(const BuildVisibility visibility) -> std::string
        {
            if (visibility == BuildVisibility::Public) return "Public";
            if (visibility == BuildVisibility::Interface) return "Interface";
            return "Private";
        }

        [[nodiscard]] auto RequirementVisibilityName(const RequirementVisibility visibility) -> std::string
        {
            return visibility == RequirementVisibility::Public ? "Public" :
                   visibility == RequirementVisibility::Interface ? "Interface" : "Private";
        }

        [[nodiscard]] auto ContributionKindName(const ContributionKind kind) -> std::string
        {
            switch (kind)
            {
            case ContributionKind::Notice: return "Notice";
            case ContributionKind::RuntimeFile: return "RuntimeFile";
            case ContributionKind::RuntimeDirectory: return "RuntimeDirectory";
            case ContributionKind::AssetFile: return "AssetFile";
            case ContributionKind::AssetDirectory: return "AssetDirectory";
            }
            return "RuntimeFile";
        }

        [[nodiscard]] auto VersionText(const SemanticVersion &version) -> std::string
        {
            std::ostringstream out;
            out << version.major << '.' << version.minor << '.' << version.patch;
            if (!version.prerelease.empty())
            {
                out << '-';
                for (std::size_t index = 0; index < version.prerelease.size(); ++index)
                {
                    if (index != 0) out << '.';
                    out << version.prerelease[index];
                }
            }
            return out.str();
        }

        [[nodiscard]] auto RequestKey(const std::string_view name, const PackageInstanceContext context) -> std::string
        {
            return std::string(name) + "\n" + ContextName(context);
        }

        [[nodiscard]] auto UseContext(const ExportUseKind kind, const PackageInstanceContext fallback)
            -> PackageInstanceContext
        {
            return kind == ExportUseKind::Tool || kind == ExportUseKind::Action ? PackageInstanceContext::Host
                                                                                : fallback;
        }

        [[nodiscard]] auto SameUse(const ExportUse &left, const ExportUse &right) -> bool
        {
            return left.kind == right.kind && left.name == right.name;
        }

        [[nodiscard]] auto SameConstraint(const SourcedVersionConstraint &left, const SourcedVersionConstraint &right)
            -> bool
        {
            const auto sameBoundary = [](const std::optional<VersionBoundary> &a,
                                         const std::optional<VersionBoundary> &b) {
                return (!a.has_value() && !b.has_value()) ||
                       (a.has_value() && b.has_value() && a->version == b->version && a->inclusive == b->inclusive);
            };
            return sameBoundary(left.lower, right.lower) && sameBoundary(left.upper, right.upper) &&
                   left.description == right.description;
        }

        auto AddPending(std::map<std::string, PendingPackage, std::less<>> &pending, const std::string &name,
                        const PackageInstanceContext context, const std::optional<SourcedVersionConstraint> &constraint,
                        const std::span<const ExportUse> exports, const bool activateDefaults,
                        const std::map<std::string, std::string, std::less<>> &options,
                        const std::optional<std::string> &sourceBinding, PendingOrigin origin,
                        std::vector<ManifestDiagnostic> &diagnostics) -> void
        {
            if (exports.size() == 1) origin.requestedExport = exports.front().name;
            if (constraint)
            {
                if (constraint->lower) origin.requirement = std::string(constraint->lower->inclusive ? ">=" : ">") + VersionText(constraint->lower->version);
                if (constraint->upper) origin.requirement += std::string(origin.requirement.empty() ? "" : " ") +
                    (constraint->upper->inclusive ? "<=" : "<") + VersionText(constraint->upper->version);
            }
            const auto key = RequestKey(name, context);
            auto &[_, value] = *pending.try_emplace(key, PendingPackage{.name = name, .context = context}).first;
            if (sourceBinding.has_value())
            {
                if (value.sourceBinding.has_value() && value.sourceBinding != sourceBinding)
                    AddError(diagnostics, "NGIN6001", "conflicting PackageProvider source bindings for '" + name + "'",
                             origin.source);
                else
                    value.sourceBinding = sourceBinding;
            }
            if (constraint.has_value() && std::ranges::none_of(value.constraints, [&](const auto &existing) {
                    return SameConstraint(existing, *constraint);
                }))
                value.constraints.push_back(*constraint);
            for (const auto &use : exports)
                if (std::ranges::none_of(value.exports, [&](const auto &existing) { return SameUse(existing, use); }))
                    value.exports.push_back(use);
            for (const auto &[option, authored] : options)
                if (std::ranges::find(value.optionValues[option], authored) == value.optionValues[option].end())
                    value.optionValues[option].push_back(authored);
            value.activateDefaults = value.activateDefaults || activateDefaults;
            if (std::ranges::none_of(value.origins, [&](const PendingOrigin &existing) {
                    return existing.from == origin.from && existing.kind == origin.kind && existing.reason == origin.reason &&
                           existing.scope == origin.scope && existing.visibility == origin.visibility && existing.requirement == origin.requirement && existing.requestedExport == origin.requestedExport && existing.source == origin.source;
                }))
                value.origins.push_back(std::move(origin));
        }

        [[nodiscard]] auto ConstraintValue(const SourcedVersionConstraint &constraint) -> CanonicalValue
        {
            CanonicalValue::Object result{{"description", constraint.description}};
            if (constraint.lower.has_value())
                result["lower"] = CanonicalValue::Object{{"inclusive", constraint.lower->inclusive},
                                                         {"version", VersionText(constraint.lower->version)}};
            if (constraint.upper.has_value())
                result["upper"] = CanonicalValue::Object{{"inclusive", constraint.upper->inclusive},
                                                         {"version", VersionText(constraint.upper->version)}};
            return result;
        }

        [[nodiscard]] auto PendingSignature(const std::map<std::string, PendingPackage, std::less<>> &pending)
            -> std::string
        {
            CanonicalValue::Array values{};
            for (const auto &[key, request] : pending)
            {
                CanonicalValue::Array constraints{};
                for (const auto &constraint : request.constraints) constraints.push_back(ConstraintValue(constraint));
                std::ranges::sort(constraints, [](const auto &left, const auto &right) {
                    return SerializeCanonical(left) < SerializeCanonical(right);
                });
                CanonicalValue::Array exports{};
                for (const auto &use : request.exports) exports.push_back(ExportKindName(use.kind) + ":" + use.name);
                std::ranges::sort(exports, [](const auto &left, const auto &right) {
                    return SerializeCanonical(left) < SerializeCanonical(right);
                });
                CanonicalValue::Object options{};
                for (const auto &[name, authored] : request.optionValues)
                {
                    auto sorted = authored;
                    std::ranges::sort(sorted);
                    CanonicalValue::Array optionValues{};
                    for (const auto &value : sorted) optionValues.emplace_back(value);
                    options.emplace(name, optionValues);
                }
                values.push_back(CanonicalValue::Object{{"constraints", constraints},
                                                        {"defaults", request.activateDefaults},
                                                        {"exports", exports},
                                                        {"key", key},
                                                        {"options", options},
                                                        {"source", request.sourceBinding.value_or("")}});
            }
            return SerializeCanonical(values);
        }

        [[nodiscard]] auto EffectiveContexts(const SemanticResolutionRequest &request) -> std::set<DependencyContext>
        {
            if (!request.dependencyContexts.empty()) return request.dependencyContexts;
            return {DependencyContext::Target};
        }

        [[nodiscard]] auto LogicalDocument(const fs::path &path, const fs::path &workspaceRoot) -> std::string
        {
            if (path.empty()) return {};
            if (!path.is_absolute()) return path.generic_string();
            const auto relative = path.lexically_relative(workspaceRoot);
            if (!relative.empty() && !relative.is_absolute() && *relative.begin() != "..")
                return relative.generic_string();
            return path.filename().generic_string();
        }

        [[nodiscard]] auto Provenance(const ManifestSourceRange &source, const fs::path &workspaceRoot,
                                      std::string kind, std::string owner, std::string reason) -> GraphProvenance
        {
            return GraphProvenance{.kind = std::move(kind),
                                   .owner = std::move(owner),
                                   .document = LogicalDocument(source.path, workspaceRoot),
                                   .line = source.begin.line,
                                   .column = source.begin.column,
                                   .reason = std::move(reason)};
        }

        auto AddProjectRoots(const SemanticResolutionRequest &request,
                             std::map<std::string, PendingPackage, std::less<>> &pending,
                             std::vector<GraphEdge> &projectEdges,
                             std::vector<SemanticCapabilityRequirement> &capabilityRequirements,
                             std::vector<ManifestDiagnostic> &diagnostics) -> void
        {
            const auto contexts = EffectiveContexts(request);
            for (const auto &dependency : request.project.dependencies)
            {
                if (const auto *package = std::get_if<PackageDependencyRequest>(&dependency))
                {
                    if (!contexts.contains(package->context)) continue;
                    if (package->exports.empty())
                        AddPending(pending, package->name, PackageInstanceContext::Target, package->constraint, {},
                                   true, package->optionAssignments, package->sourceBinding,
                                   PendingOrigin{.from = request.project.name,
                                                 .kind = "ProjectDependency",
                                                 .visibility = package->visibility,
                                                 .source = package->source,
                                                 .reason = DependencyContextName(package->context),
                                                 .scope = package->owner.value_or("")},
                                   diagnostics);
                    else
                        for (const auto &use : package->exports)
                            AddPending(pending, package->name, UseContext(use.kind, PackageInstanceContext::Target),
                                       package->constraint, std::span<const ExportUse>{&use, 1}, false,
                                       package->optionAssignments, package->sourceBinding,
                                       PendingOrigin{.from = request.project.name,
                                                     .kind = "ProjectDependency",
                                                     .visibility = package->visibility,
                                                     .source = package->source,
                                                     .reason = DependencyContextName(package->context),
                                                     .scope = package->owner.value_or("")},
                                       diagnostics);
                }
                else if (const auto *project = std::get_if<ProjectDependencyRequest>(&dependency))
                {
                    if (!contexts.contains(project->context)) continue;
                    projectEdges.push_back(
                        GraphEdge{.identity = request.project.name + "->Project:" + project->name,
                                  .from = request.project.name,
                                  .to = "Project:" + project->name,
                                  .kind = "ProjectDependency",
                                  .visibility = RequirementVisibilityName(project->visibility),
                                  .context = DependencyContextName(project->context),
                                  .scope = project->owner.value_or(""),
                                  .provenance = Provenance(project->source, request.workspaceRoot, "ProjectDependency",
                                                           project->name, DependencyContextName(project->context))});
                }
                else if (const auto *capability = std::get_if<ProjectCapabilityRequest>(&dependency))
                {
                    if (!contexts.contains(capability->context)) continue;
                    const auto domain = [&] {
                        if (capability->domain == "Acquisition") return CapabilityDomain::Acquisition;
                        if (capability->domain == "Build") return CapabilityDomain::Build;
                        if (capability->domain == "Generation") return CapabilityDomain::Generation;
                        if (capability->domain == "Artifact") return CapabilityDomain::Artifact;
                        if (capability->domain == "Deployment") return CapabilityDomain::Deployment;
                        return CapabilityDomain::Link;
                    }();
                    auto provider = capability->provider;
                    if (!provider.has_value())
                        if (const auto preferred = request.capabilityPreferences.find(capability->name);
                            preferred != request.capabilityPreferences.end())
                            provider = preferred->second;
                    capabilityRequirements.push_back(SemanticCapabilityRequirement{
                        .name = capability->name,
                        .domain = domain,
                        .constraint = capability->constraint,
                        .visibility = RequirementVisibility::Private,
                        .context = PackageInstanceContext::Target,
                        .provider = provider,
                        .requester = request.project.name,
                        .source = capability->source,
                    });
                    if (provider.has_value())
                        AddPending(pending, *provider, PackageInstanceContext::Target, std::nullopt, {}, true, {},
                                   std::nullopt,
                                   PendingOrigin{.from = request.project.name,
                                                 .kind = "CapabilityPreference",
                                                 .source = capability->source,
                                                 .reason = capability->name},
                                   diagnostics);
                }
            }
            for (const auto &action : request.project.actions)
            {
                if (!request.actionKinds.contains(action.kind)) continue;
                const auto separator = action.qualifiedAction.rfind("::");
                if (separator == std::string::npos) continue;
                const auto package = action.qualifiedAction.substr(0, separator);
                const ExportUse use{.kind = ExportUseKind::Action,
                                    .name = action.qualifiedAction.substr(separator + 2),
                                    .source = action.source};
                AddPending(pending, package, PackageInstanceContext::Host, action.constraint,
                           std::span<const ExportUse>{&use, 1}, false, {}, std::nullopt,
                           PendingOrigin{.from = request.project.name,
                                         .kind = "ActionSelection",
                                         .source = action.source,
                                         .reason = std::string(ActionKindName(action.kind))},
                           diagnostics);
            }
        }

        [[nodiscard]] auto ResolveProvider(const PendingPackage &pending,
                                           const std::optional<SourcedVersionConstraint> &constraint,
                                           const std::vector<const PackageProvider *> &providers,
                                           std::vector<ManifestDiagnostic> &diagnostics)
            -> std::optional<PackageProviderResult>
        {
            std::vector<PackageProviderResult> successes{};
            std::vector<ManifestDiagnostic> failures{};
            for (const auto *provider : providers)
            {
                const auto resolved = provider->Resolve(PackageProviderRequest{.name = pending.name,
                                                                               .constraint = constraint,
                                                                               .sourceBinding = pending.sourceBinding,
                                                                               .context = pending.context,
                                                                               .source = pending.origins.front().source});
                if (resolved.Succeeded())
                    successes.push_back(*resolved.value);
                else
                    failures.insert(failures.end(), resolved.diagnostics.begin(), resolved.diagnostics.end());
            }
            if (successes.empty())
            {
                diagnostics.insert(diagnostics.end(), failures.begin(), failures.end());
                if (providers.empty()) AddError(diagnostics, "NGIN6002", "no PackageProvider is configured");
                return std::nullopt;
            }
            if (successes.size() > 1)
            {
                AddError(diagnostics, "NGIN6002", "multiple PackageProviders can resolve '" + pending.name + "'",
                         pending.origins.empty() ? ManifestSourceRange{} : pending.origins.front().source);
                return std::nullopt;
            }
            const auto &selected = successes.front();
            if (selected.providerKind.empty() || selected.nativeIdentity.empty() || selected.nativeVersion.empty() ||
                selected.artifactIdentity.empty())
            {
                AddError(diagnostics, "NGIN6002",
                         "PackageProviderResult must include provider kind, native "
                         "coordinate/version, and artifact identity",
                         pending.origins.empty() ? ManifestSourceRange{} : pending.origins.front().source);
                return std::nullopt;
            }
            if (selected.hermetic && selected.integrity.empty())
            {
                AddError(diagnostics, "NGIN6002", "hermetic PackageProviderResult must include integrity",
                         pending.origins.empty() ? ManifestSourceRange{} : pending.origins.front().source);
                return std::nullopt;
            }
            return successes.front();
        }

        [[nodiscard]] auto ParseProviderPackage(const PackageProviderResult &provider,
                                                std::vector<ManifestDiagnostic> &diagnostics)
            -> std::optional<ParsedProviderPackage>
        {
            const auto authored = ParseAuthoredManifest(provider.manifest);
            if (!authored.Succeeded())
            {
                diagnostics.insert(diagnostics.end(), authored.diagnostics.begin(), authored.diagnostics.end());
                return std::nullopt;
            }
            const auto *package = std::get_if<AuthoredPackageManifest>(&*authored.value);
            if (package == nullptr)
            {
                AddError(diagnostics, "NGIN6003", "PackageProvider manifest is not a Package document");
                return std::nullopt;
            }
            const auto semantic = ParseSemanticPackage(*package);
            if (!semantic.Succeeded())
            {
                diagnostics.insert(diagnostics.end(), semantic.diagnostics.begin(), semantic.diagnostics.end());
                return std::nullopt;
            }
            return ParsedProviderPackage{.authored = *package, .semantic = *semantic.value};
        }

        [[nodiscard]] auto ResolveState(const PendingPackage &pending, const SemanticResolutionRequest &request,
                                        const PackageProviderResult &provider, std::vector<ManifestDiagnostic> &diagnostics)
            -> std::optional<ResolvedPackageState>
        {
            if (request.providerIntegrityRequired && provider.integrity.empty())
            {
                AddError(diagnostics, "NGIN6002",
                         "PackageProviderResult for '" + pending.name + "' has no integrity identity");
                return std::nullopt;
            }
            if (!request.allowNonHermeticProviders && !provider.hermetic)
            {
                AddError(diagnostics, "NGIN6002",
                         "workspace policy rejects non-hermetic PackageProviderResult for '" + pending.name + "'");
                return std::nullopt;
            }
            const auto package = ParseProviderPackage(provider, diagnostics);
            if (!package.has_value()) return std::nullopt;
            if (package->semantic.coordinate.name != provider.coordinate.name ||
                package->semantic.coordinate.exactVersion != provider.coordinate.exactVersion)
            {
                AddError(diagnostics, "NGIN6003", "PackageProviderResult coordinate does not match its manifest");
                return std::nullopt;
            }
            std::vector<PackageOptionAssignment> assignments{};
            if (const auto configured = request.packageOptions.find(pending.name);
                configured != request.packageOptions.end())
                assignments.insert(assignments.end(), configured->second.begin(), configured->second.end());
            for (const auto &[name, values] : pending.optionValues)
                for (const auto &value : values)
                    assignments.push_back(PackageOptionAssignment{
                        .name = name, .value = value, .authority = AssignmentAuthority::Project});
            auto options = ResolvePackageOptions(package->semantic, assignments);
            if (!options.Succeeded())
            {
                diagnostics.insert(diagnostics.end(), options.diagnostics.begin(), options.diagnostics.end());
                return std::nullopt;
            }
            auto selection =
                pending.context == PackageInstanceContext::Host ? request.hostSelection : request.targetSelection;
            selection.options = options.values;
            auto compatibility = DeriveBinaryCompatibility(selection, "Default", package->semantic.options);
            auto providerForContext = provider;
            providerForContext.context = pending.context;
            auto instance = ConstructPackageInstance(providerForContext, compatibility, options.artifactValues);
            auto exports = pending.exports;
            if (pending.activateDefaults)
                for (const auto &[_, exportModel] : package->semantic.exports)
                    if (exportModel.defaultExport && std::ranges::none_of(exports, [&](const auto &existing) {
                            return existing.kind == exportModel.kind && existing.name == exportModel.name;
                        }))
                        exports.push_back(ExportUse{
                            .kind = exportModel.kind, .name = exportModel.name, .source = exportModel.source});
            const auto activation = ActivatePackageExports(
                package->semantic, instance,
                PackageActivationRequest{.exports = exports, .selection = selection, .options = options});
            if (!activation.Succeeded())
            {
                diagnostics.insert(diagnostics.end(), activation.diagnostics.begin(), activation.diagnostics.end());
                return std::nullopt;
            }
            return ResolvedPackageState{.request = pending,
                                        .provider = providerForContext,
                                        .authored = package->authored,
                                        .package = package->semantic,
                                        .options = std::move(options),
                                        .instance = std::move(instance),
                                        .activation = activation};
        }

        using PackageRequests = std::map<std::string, PendingPackage, std::less<>>;

        struct ProductResolution
        {
            PackageRequests roots{};
            PackageRequests pending{};
            std::map<std::string, ResolvedPackageState, std::less<>> states{};
            std::vector<GraphEdge> edges{};
            std::vector<SemanticCapabilityRequirement> rootCapabilities{};
            std::vector<SemanticCapabilityRequirement> requirements{};
            std::vector<CapabilityImplementation> implementations{};
            CapabilityResolution capabilities{};
        };

        auto ExpandRequirements(ProductResolution &product, std::vector<ManifestDiagnostic> &diagnostics) -> bool
        {
            auto next = product.roots;
            product.requirements = product.rootCapabilities;
            auto &capabilityRequirements = product.requirements;
            product.implementations.clear();
            auto &implementations = product.implementations;
            std::map<std::string, std::pair<std::string, ExportUseKind>, std::less<>> implementationOwners{};
            for (const auto &[key, state] : product.states)
            {
                for (const auto &exportName : state.activation.exports)
                {
                    const auto &exportModel = state.package.exports.at(exportName);
                    if (exportModel.kind != ExportUseKind::Action || !exportModel.action.has_value()) continue;
                    const auto tool = state.package.exports.find(exportModel.action->toolExport);
                    if (tool == state.package.exports.end()) continue;
                    const ExportUse use{
                        .kind = ExportUseKind::Tool, .name = tool->second.name, .source = exportModel.action->source};
                    AddPending(next, state.request.name, PackageInstanceContext::Host, std::nullopt,
                               std::span<const ExportUse>{&use, 1}, false, {}, state.request.sourceBinding,
                               PendingOrigin{.from = state.instance.identity + "::" + exportName,
                                             .kind = "ActionToolRequirement",
                                             .source = exportModel.action->source,
                                             .reason = tool->second.name},
                               diagnostics);
                }
                for (const auto &requirement : state.activation.requirements)
                {
                    if (const auto *package = std::get_if<SemanticPackageRequirement>(&requirement))
                    {
                        if (package->exports.empty())
                            AddPending(next, package->name, state.request.context, package->constraint, {}, true,
                                       package->optionAssignments, std::nullopt,
                                       PendingOrigin{.from = state.instance.identity,
                                                     .kind = "PackageRequirement",
                                                     .visibility = package->visibility,
                                                     .source = package->source,
                                                     .reason = state.package.coordinate.name},
                                       diagnostics);
                        else
                            for (const auto &use : package->exports)
                                AddPending(next, package->name, UseContext(use.kind, state.request.context),
                                           package->constraint, std::span<const ExportUse>{&use, 1}, false,
                                           package->optionAssignments, std::nullopt,
                                           PendingOrigin{.from = state.instance.identity,
                                                         .kind = "PackageRequirement",
                                                         .visibility = package->visibility,
                                                         .source = package->source,
                                                         .reason = state.package.coordinate.name},
                                           diagnostics);
                    }
                    else if (const auto *capability = std::get_if<SemanticCapabilityRequirement>(&requirement))
                    {
                        auto contextual = *capability;
                        contextual.context = state.request.context;
                        contextual.requester = state.instance.identity + "::" + capability->requester;
                        capabilityRequirements.push_back(std::move(contextual));
                    }
                }
                for (const auto &[exportName, exportModel] : state.package.exports)
                    for (auto implementation : exportModel.capabilities)
                    {
                        implementation.context = state.request.context;
                        implementation.packageInstance = state.instance.identity;
                        implementation.packageName = state.package.coordinate.name;
                        implementation.exportName = exportName;
                        implementationOwners[state.instance.identity + "::" + exportName] = {key, exportModel.kind};
                        implementations.push_back(std::move(implementation));
                    }
            }
            product.capabilities = ResolveCapabilityBindings(capabilityRequirements, implementations);
            for (const auto &binding : product.capabilities.bindings)
            {
                const auto owner = implementationOwners.find(binding.packageInstance + "::" + binding.exportName);
                if (owner == implementationOwners.end()) continue;
                const auto &state = product.states.at(owner->second.first);
                const ExportUse use{.kind = owner->second.second, .name = binding.exportName};
                AddPending(next, state.request.name, state.request.context, std::nullopt,
                           std::span<const ExportUse>{&use, 1}, false, {}, state.request.sourceBinding,
                           PendingOrigin{.from = binding.requirement,
                                         .kind = "CapabilityBinding",
                                         .source = state.package.exports.at(binding.exportName).source,
                                         .reason = binding.capability},
                           diagnostics);
            }
            const bool changed = PendingSignature(next) != PendingSignature(product.pending);
            product.pending = std::move(next);
            return changed;
        }

        struct Consumer
        {
            const PendingPackage &pending;
            const SemanticResolutionRequest &request;
            ProductResolution &product;
        };

        auto DescribeRequirement(const Consumer &consumer) -> std::string
        {
            std::string text = consumer.request.project.name;
            for (const auto &constraint : consumer.pending.constraints)
            {
                if (constraint.lower) text += std::string(constraint.lower->inclusive ? " >= " : " > ") + VersionText(constraint.lower->version);
                if (constraint.upper) text += std::string(constraint.upper->inclusive ? " <= " : " < ") + VersionText(constraint.upper->version);
            }
            return text;
        }

        // Each provider offers its highest matching release. Lowering the ceiling to the
        // smallest offer finds the highest common release even across different catalogs.
        auto ResolveSharedPackage(const std::vector<Consumer> &consumers, const std::optional<SemanticVersion> &before,
                                  std::vector<ManifestDiagnostic> &diagnostics) -> bool
        {
            const auto &name = consumers.front().pending.name;
            std::vector<SourcedVersionConstraint> constraints{};
            for (const auto &[pending, request, product] : consumers)
            {
                constraints.insert(constraints.end(), pending.constraints.begin(), pending.constraints.end());
                if (request.lockedPackages)
                {
                    const auto pin = request.lockedPackages->find({name, pending.context});
                    if (pin == request.lockedPackages->end())
                    {
                        AddError(diagnostics, "NGIN8002", "dependency lock has no entry for '" + name + "' in " + request.project.name);
                        return false;
                    }
                    const auto version = ParseSemanticVersion(pin->second.exactVersion);
                    if (!version) { AddError(diagnostics, "NGIN8001", "invalid locked version for " + name); return false; }
                    const VersionBoundary exact{*version, true};
                    constraints.push_back({.lower = exact, .upper = exact, .description = "locked version"});
                }
                if (const auto central = request.centralVersions.find(name); central != request.centralVersions.end())
                    constraints.insert(constraints.end(), central->second.begin(), central->second.end());
            }
            if (before) constraints.push_back({.upper = VersionBoundary{*before, false}});
            auto intersection = IntersectVersionConstraints(name, constraints);
            if (!intersection.Succeeded())
            {
                if (consumers.size() > 1)
                {
                    std::vector<std::string> descriptions{};
                    for (const auto &consumer : consumers) descriptions.push_back(DescribeRequirement(consumer));
                    std::ranges::sort(descriptions);
                    for (const auto &description : descriptions) intersection.diagnostics.front().message += "; " + description;
                }
                diagnostics.insert(diagnostics.end(), intersection.diagnostics.begin(), intersection.diagnostics.end());
                return false;
            }
            std::vector<PackageProviderResult> offers{};
            while (true)
            {
                offers.clear();
                std::optional<SemanticVersion> lowest{}, highest{};
                for (const auto &[pending, request, product] : consumers)
                {
                    auto bound = pending;
                    if (!bound.sourceBinding)
                        if (const auto source = request.packageSourceBindings.find(name); source != request.packageSourceBindings.end())
                            bound.sourceBinding = source->second;
                    if (request.lockedPackages)
                    {
                        const auto &source = request.lockedPackages->at({name, pending.context}).sourceBinding;
                        if (bound.sourceBinding && bound.sourceBinding != source)
                        {
                            AddError(diagnostics, "NGIN8002", "locked provider conflicts with the selected source for " + name);
                            return false;
                        }
                        bound.sourceBinding = source;
                    }
                    const auto firstError = diagnostics.size();
                    const auto offer = ResolveProvider(bound, intersection.value, request.packageProviders, diagnostics);
                    if (!offer)
                    {
                        for (auto i = firstError; i < diagnostics.size(); ++i)
                            for (const auto &constraint : constraints)
                                if (!constraint.source.path.empty() && constraint.source != diagnostics[i].source &&
                                    !std::ranges::contains(diagnostics[i].relatedSources, constraint.source))
                                    diagnostics[i].relatedSources.push_back(constraint.source);
                        return false;
                    }
                    const auto version = ParseSemanticVersion(offer->coordinate.exactVersion);
                    if (!version || !VersionConstraintContains(*intersection.value, *version))
                    {
                        AddError(diagnostics, "NGIN6002", "provider returned a release outside the requested range for '" + name + "'");
                        return true;
                    }
                    if (!lowest || *version < *lowest) lowest = version;
                    if (!highest || *version > *highest) highest = version;
                    offers.push_back(*offer);
                }
                if (lowest == highest) break;
                intersection.value->upper = VersionBoundary{.version = *lowest, .inclusive = true};
            }
            for (std::size_t i = 0; i < consumers.size(); ++i)
            {
                const auto &[pending, request, product] = consumers[i];
                auto state = ResolveState(pending, request, offers[i], diagnostics);
                if (state) product.states.emplace(RequestKey(name, pending.context), std::move(*state));
            }
            return true;
        }

    } // namespace

    static auto BuildProductGraph(const SemanticResolutionRequest &request, const ProductResolution &product)
        -> SemanticResolutionResult
    {
        SemanticResolutionResult result{};
        const auto &states = product.states;
        std::vector<CMakeIntegrationBindings> cmakeIntegrations{};
        for (const auto &[_, state] : states)
        {
            auto selection =
                state.request.context == PackageInstanceContext::Host ? request.hostSelection : request.targetSelection;
            selection.options = state.options.values;
            const auto integration =
                ResolveCMakeIntegration(state.authored, state.package, state.provider, state.instance, state.activation,
                                        selection, state.options);
            result.diagnostics.insert(result.diagnostics.end(), integration.diagnostics.begin(),
                                      integration.diagnostics.end());
            if (integration.value.has_value()) cmakeIntegrations.push_back(*integration.value);
        }
        if (!result.diagnostics.empty()) return result;
        result.cmakeIntegrations = ResolvedCMakeIntegrationBindings{std::move(cmakeIntegrations)};

        CompositionGraphData graph{};
        const auto projectSource = request.project.manifest.path.empty()
                                       ? ManifestSourceRange{}
                                       : ManifestSourceRange{.path = request.project.manifest.path};
        graph.product = GraphProduct{.identity = request.project.name,
                                     .name = request.project.name,
                                     .artifactKind = request.project.artifactKind,
                                     .libraryKind = request.project.libraryKind,
                                     .version = request.project.version.has_value()
                                                    ? std::optional<std::string>{VersionText(*request.project.version)}
                                                    : std::nullopt,
                                     .license = request.project.metadata.license,
                                     .publishedCompatibility = request.project.publishedCompatibility,
                                     .languageStandard = request.project.build.language.standard,
                                     .languageExtensions = request.project.build.language.extensions,
                                     .languageRequired = request.project.build.language.required,
                                     .provenance = Provenance(projectSource, request.workspaceRoot, "Project",
                                                              request.project.name, "primary product")};
        graph.selection = GraphSelection{
            .configuration = request.targetSelection.configuration.name,
            .targetOperatingSystem = request.targetSelection.target.operatingSystem,
            .targetArchitecture = request.targetSelection.target.architecture,
            .compiler = request.targetSelection.toolchain.compiler,
            .compilerVersion = request.targetSelection.toolchain.compilerVersion,
            .runtimeLibrary = request.targetSelection.toolchain.runtimeLibrary,
            .optimization = request.targetSelection.configuration.optimization,
            .debugSymbols = request.targetSelection.configuration.debugSymbols,
            .linkTimeOptimization = request.targetSelection.configuration.linkTimeOptimization,
            .toolchainFile = request.targetSelection.toolchain.toolchainFile.has_value()
                                 ? std::optional<std::string>{(request.workspaceRoot /
                                                               request.targetSelection.toolchain.toolchainFile->value)
                                                                  .lexically_normal()
                                                                  .generic_string()}
                                 : std::nullopt,
            .provenance = Provenance(projectSource, request.workspaceRoot, "Selection", request.project.name,
                                     "resolved target selection")};
        for (const auto &[name, definition] : request.project.options)
        {
            const auto selected = request.targetSelection.options.find(name);
            const auto value =
                selected == request.targetSelection.options.end() ? definition.defaultValue : selected->second;
            graph.options.push_back(GraphOption{
                .identity = request.project.name + ":Option:" + name,
                .owner = request.project.name,
                .name = name,
                .value = CanonicalOptionValue(value),
                .artifact = definition.artifact,
                .provenance = Provenance(
                    definition.source, request.workspaceRoot, "ProjectOption", request.project.name,
                    selected == request.targetSelection.options.end() ? "declared default" : "resolved selection")});
        }
        for (const auto &stage : request.project.stage)
        {
            const auto kind = stage.kind == StageInputKind::Directory ? "ProjectDirectory" : "ProjectFile";
            graph.contributions.push_back(
                GraphContribution{.identity = request.project.name + ":Stage:" + kind + ":" + stage.destination.value +
                                              ":" + stage.include.value,
                                  .owner = request.project.name,
                                  .kind = kind,
                                  .include = stage.include.value,
                                  .destination = stage.destination.value,
                                  .provenance = Provenance(stage.source, request.workspaceRoot, "ProjectStage",
                                                           request.project.name, "authored project stage input")});
        }
        for (const auto &run : request.project.runs)
            graph.runs.push_back(
                GraphRun{.identity = request.project.name + ":Run:" + run.name,
                         .name = run.name,
                         .defaultRun = run.defaultRun,
                         .executableKind = run.tool.has_value() ? "Tool" : "Product",
                         .executable = run.tool.value_or(run.product.value_or(request.project.name)),
                         .workingDirectory = run.workingDirectory.value,
                         .arguments = run.arguments,
                         .environment = run.environment,
                         .secrets = run.secrets,
                         .provenance = Provenance(run.source, request.workspaceRoot, "Run", run.name,
                                                  "authored process intent")});
        for (const auto &test : request.project.tests)
            graph.tests.push_back(GraphTestRegistration{
                .identity = request.project.name + ":Test:" + test.name,
                .name = test.name,
                .arguments = test.arguments,
                .environment = test.environment,
                .timeoutSeconds = test.timeoutSeconds,
                .provenance = Provenance(test.source, request.workspaceRoot, "Test", test.name,
                                         "authored test registration")});
        for (const auto &benchmark : request.project.benchmarks)
        {
            GraphBenchmarkRegistration registration{};
            registration.identity = request.project.name + ":Benchmark:" + benchmark.name;
            registration.name = benchmark.name;
            registration.arguments = benchmark.arguments;
            registration.environment = benchmark.environment;
            registration.timeoutSeconds = benchmark.timeoutSeconds;
            registration.repetitions = benchmark.repetitions;
            registration.warmupSeconds = benchmark.warmupSeconds;
            registration.provenance = Provenance(benchmark.source, request.workspaceRoot, "Benchmark",
                                                  benchmark.name, "authored benchmark registration");
            graph.benchmarks.push_back(std::move(registration));
        }
        for (const auto &publish : request.project.publishes)
            graph.publishes.push_back(
                GraphPublish{.identity = request.project.name + ":Publish:" + publish.name,
                             .name = publish.name,
                             .outputKind = PublishKindName(publish.kind),
                             .format = publish.format,
                             .output = publish.output.value,
                             .provenance = Provenance(publish.source, request.workspaceRoot, "Publish", publish.name,
                                                      "authored backend-neutral publish intent")});

        std::map<std::string, const ResolvedPackageState *, std::less<>> statesByInstance{};
        for (const auto &[key, state] : states)
        {
            statesByInstance.emplace(state.instance.identity, &state);
            const auto source =
                state.request.origins.empty() ? ManifestSourceRange{} : state.request.origins.front().source;
            graph.packages.push_back(GraphPackageInstance{
                .identity = state.instance.identity,
                .coordinate = state.provider.coordinate,
                .context = state.request.context,
                .providerKind = state.provider.providerKind,
                .providerIdentity = state.provider.nativeIdentity,
                .providerVersion = state.provider.nativeVersion,
                .revision = state.provider.revision,
                .integrity = state.provider.integrity,
                .trust = state.provider.trust,
                .signature = state.provider.signature,
                .artifactIdentity = state.provider.artifactIdentity,
                .hermetic = state.provider.hermetic,
                .compatibility = state.instance.compatibility,
                .artifactOptions = state.instance.artifactOptions,
                .provenance = Provenance(source, request.workspaceRoot, "PackageProviderResult",
                                         state.provider.coordinate.name, "resolved exact package instance")});
            for (const auto &[name, value] : state.options.values)
                graph.options.push_back(
                    GraphOption{.identity = state.instance.identity + ":Option:" + name,
                                .owner = state.instance.identity,
                                .name = name,
                                .value = CanonicalOptionValue(value),
                                .artifact = state.package.options.at(name).artifact,
                                .provenance = Provenance(state.package.options.at(name).source, request.workspaceRoot,
                                                         "PackageOption", state.package.coordinate.name,
                                                         "resolved package option")});
            for (const auto &name : state.activation.exports)
            {
                const auto &exportModel = state.package.exports.at(name);
                const auto identity = state.instance.identity + "::" + name;
                graph.exports.push_back(
                    GraphExport{.identity = identity,
                                .packageInstance = state.instance.identity,
                                .name = name,
                                .kind = exportModel.kind,
                                .defaultExport = exportModel.defaultExport,
                                .provenance = Provenance(exportModel.source, request.workspaceRoot, "ExportActivation",
                                                         state.package.coordinate.name, "activation closure")});
                graph.edges.push_back(
                    GraphEdge{.identity = state.instance.identity + "->" + identity,
                              .from = state.instance.identity,
                              .to = identity,
                              .kind = "ActivatesExport",
                              .context = ContextName(state.request.context),
                              .provenance = Provenance(exportModel.source, request.workspaceRoot, "ExportActivation",
                                                       name, "selected or required export")});
                if (exportModel.kind == ExportUseKind::Plugin)
                {
                    graph.plugins.push_back(
                        GraphPlugin{.identity = identity,
                                    .packageInstance = state.instance.identity,
                                    .exportName = name,
                                    .product = exportModel.product,
                                    .provenance = Provenance(exportModel.source, request.workspaceRoot, "Plugin", name,
                                                             "deployable plugin artifact")});
                    if (exportModel.cps && exportModel.cps->location)
                        result.pluginArtifacts.emplace(identity, *exportModel.cps->location);
                }
            }
            for (const auto &contribution : state.activation.contributions)
            {
                const auto identity = state.instance.identity +
                                      ":Contribution:" + ContributionKindName(contribution.kind) + ":" +
                                      contribution.destination.value + ":" + contribution.include.value;
                graph.contributions.push_back(GraphContribution{
                    .identity = identity,
                    .owner = state.instance.identity + "::" + contribution.owner,
                    .kind = ContributionKindName(contribution.kind),
                    .include = contribution.include.value,
                    .destination = contribution.destination.value,
                    .provenance = Provenance(contribution.source, request.workspaceRoot, "Contribution",
                                             contribution.owner, "active package/export contribution")});
            }
            for (const auto &origin : product.pending.at(key).origins)
            {
                result.navigation.emplace(std::pair{origin.source.path, origin.source.begin.offset}, state.package.coordinate);
                graph.edges.push_back(GraphEdge{
                    .identity = origin.from + "->" + state.instance.identity + ":" + origin.kind + ":" +
                                origin.reason + ":" + origin.scope + ":" + RequirementVisibilityName(origin.visibility) + ":" + origin.requestedExport,
                    .from = origin.from,
                    .to = state.instance.identity,
                    .kind = origin.kind,
                    .visibility = RequirementVisibilityName(origin.visibility),
                    .context = origin.kind == "ProjectDependency" ? origin.reason : ContextName(state.request.context),
                    .scope = origin.scope,
                    .requirement = origin.requirement,
                    .requestedExport = origin.requestedExport,
                    .provenance = Provenance(origin.source, request.workspaceRoot, origin.kind, state.request.name,
                                             origin.reason)});
            }
        }
        graph.edges.insert(graph.edges.end(), product.edges.begin(), product.edges.end());

        for (const auto &binding : product.capabilities.bindings)
        {
            const auto identity = binding.requirement + "->Capability:" + binding.capability + "->" +
                                  binding.packageInstance + "::" + binding.exportName;
            const auto requirement = std::ranges::find_if(product.requirements,
                                                          [&](const SemanticCapabilityRequirement &candidate) {
                                                              return candidate.requester == binding.requirement;
                                                          });
            const auto implementation =
                std::ranges::find_if(product.implementations, [&](const CapabilityImplementation &candidate) {
                    return candidate.packageInstance == binding.packageInstance &&
                           candidate.exportName == binding.exportName && candidate.name == binding.capability;
                });
            const auto requirementSource =
                requirement == product.requirements.end() ? ManifestSourceRange{} : requirement->source;
            const auto implementationSource = implementation == product.implementations.end()
                                                  ? ManifestSourceRange{}
                                                  : implementation->source;
            graph.capabilities.push_back(GraphCapabilityBinding{
                .identity = identity,
                .binding = binding,
                .provenance = Provenance(requirementSource, request.workspaceRoot, "CapabilityRequirement",
                                         binding.requirement, "unique compatible implementation")});
            graph.edges.push_back(GraphEdge{
                .identity = identity,
                .from = binding.requirement,
                .to = binding.packageInstance + "::" + binding.exportName,
                .kind = "CapabilityBinding",
                .context = statesByInstance.at(binding.packageInstance)->request.context == PackageInstanceContext::Host
                               ? "Host"
                               : "Target",
                .provenance = Provenance(implementationSource, request.workspaceRoot, "CapabilityImplementation",
                                         binding.packageInstance + "::" + binding.exportName,
                                         binding.capability + "@" + binding.version)});
        }

        std::vector<ResolvedAction> resolvedActions{};
        for (const auto &selection : request.project.actions)
        {
            if (!request.actionKinds.contains(selection.kind)) continue;
            const auto separator = selection.qualifiedAction.rfind("::");
            if (separator == std::string::npos) continue;
            const auto packageName = selection.qualifiedAction.substr(0, separator);
            const auto state = states.find(RequestKey(packageName, PackageInstanceContext::Host));
            if (state == states.end())
            {
                AddError(result.diagnostics, "NGIN6005", "selected Action package did not resolve", selection.source);
                continue;
            }
            const auto resolved = ResolveActionSelection(selection, state->second.package, state->second.provider,
                                                         state->second.instance.compatibility, state->second.options);
            if (!resolved.Succeeded())
            {
                result.diagnostics.insert(result.diagnostics.end(), resolved.diagnostics.begin(),
                                          resolved.diagnostics.end());
                continue;
            }
            resolvedActions.push_back(*resolved.value);
            std::vector<ActionFile> inputs{};
            const auto expandInput = [&](ActionFileKind kind, const std::string &include, const std::optional<std::string> &exclude,
                                         const ManifestSourceRange &source) {
                const auto expanded = ExpandPortableGlob(request.projectDirectory, include,
                                                         request.targetCaseInsensitive, source, request.allowSymlinks);
                result.diagnostics.insert(result.diagnostics.end(), expanded.diagnostics.begin(),
                                          expanded.diagnostics.end());
                for (const auto &match : expanded.matches)
                {
                    if (exclude.has_value() && GlobMatchesPortable(*exclude, match.value)) continue;
                    inputs.push_back({match.value, kind});
                }
            };
            if (!resolved.value->inputs.empty())
                for (const auto &input : resolved.value->inputs)
                    expandInput(input.kind, input.include, input.exclude, input.source);
            else
                for (const auto &input : resolved.value->contract.inputs)
                    expandInput(input.kind, input.include, input.exclude, input.source);
            std::ranges::sort(inputs);
            inputs.erase(std::unique(inputs.begin(), inputs.end()), inputs.end());
            std::vector<ActionFile> outputs{};
            for (const auto &output : resolved.value->contract.outputs) outputs.push_back({output.path.value, output.kind});
            graph.actions.push_back(GraphAction{
                .identity = selection.qualifiedAction,
                .kind = selection.kind,
                .packageInstance = resolved.value->hostInstance.identity,
                .actionExport = resolved.value->actionExport,
                .toolExport = resolved.value->toolExport,
                .deterministic = resolved.value->contract.deterministic,
                .inputs = std::move(inputs),
                .outputs = std::move(outputs),
                .arguments = resolved.value->arguments,
                .workingDirectory = resolved.value->contract.workingDirectory.has_value()
                                        ? resolved.value->contract.workingDirectory->value
                                        : ".",
                .environment = resolved.value->contract.environment,
                .options = resolved.value->options,
                .provenance = Provenance(selection.source, request.workspaceRoot, "ActionSelection",
                                         request.project.name, std::string(ActionKindName(selection.kind)))});
            graph.edges.push_back(
                GraphEdge{.identity = selection.qualifiedAction + "->Tool:" + resolved.value->toolExport,
                          .from = selection.qualifiedAction,
                          .to = resolved.value->hostInstance.identity + "::" + resolved.value->toolExport,
                          .kind = "UsesHostTool",
                          .context = "Host",
                          .provenance = Provenance(selection.source, request.workspaceRoot, "ActionSelection",
                                                   selection.qualifiedAction, "Action Tool export")});
        }
        const auto actionCollisions = ValidateActionOutputCollisions(resolvedActions);
        result.diagnostics.insert(result.diagnostics.end(), actionCollisions.begin(), actionCollisions.end());

        const auto build = ResolveProjectBuild(request.project, request.projectDirectory, request.targetCaseInsensitive,
                                               request.allowSymlinks);
        result.diagnostics.insert(result.diagnostics.end(), build.diagnostics.begin(), build.diagnostics.end());
        for (const auto &item : build.items)
            graph.buildItems.push_back(GraphBuildItem{
                .identity = item.identity,
                .kind = BuildKindName(item.kind),
                .path = item.path.value,
                .value = item.value,
                .visibility = VisibilityName(item.visibility),
                .generated = item.generated,
                .provenance = Provenance(
                    item.source, request.workspaceRoot,
                    item.origin == BuildItemOriginKind::Convention ? "Convention" : "BuildItem", request.project.name,
                    item.origin == BuildItemOriginKind::Convention ? "project convention" : "authored build item")});
        for (const auto &action : resolvedActions)
            for (const auto &item : action.generatedItems)
            {
                const auto kind = BuildKindName(item.kind);
                const auto existing = std::ranges::find_if(graph.buildItems, [&](const GraphBuildItem &candidate) {
                    return candidate.kind == kind && candidate.path == item.pattern;
                });
                if (existing != graph.buildItems.end())
                {
                    if (!existing->generated)
                        AddError(result.diagnostics, "NGIN6006",
                                 "Action output collides with non-generated build item '" + item.pattern + "'",
                                 item.source);
                    continue;
                }
                graph.buildItems.push_back(
                    GraphBuildItem{.identity = "ActionGenerated:" + kind + ":" + item.pattern,
                                   .kind = kind,
                                   .path = item.pattern,
                                   .visibility = "Private",
                                   .generated = true,
                                   .provenance = Provenance(item.source, request.workspaceRoot, "ActionOutput",
                                                            action.qualifiedAction, "declared generated build item")});
            }
        if (!result.diagnostics.empty()) return result;
        result.graph.emplace(std::move(graph));
        return result;
    }
    namespace
    {
        using ReleaseCeilings = std::map<std::string, SemanticVersion>;

        auto ScheduleEarlierParents(const std::vector<ProductResolution> &products,
                                    const std::set<std::string> &parentInstances, const ReleaseCeilings &ceilings,
                                    std::set<ReleaseCeilings> &scheduled, std::vector<ReleaseCeilings> &alternatives) -> void
        {
            std::map<std::string, std::vector<const ResolvedPackageState *>> states{};
            for (const auto &product : products)
                for (const auto &[key, state] : product.states)
                    if (state.request.context == PackageInstanceContext::Target)
                        states[state.instance.identity].push_back(&state);

            // An earlier ancestor can remove the conflicting export entirely, even
            // when its direct parent only has a single release.
            std::set<std::string> visited{};
            std::vector<std::string> pending(parentInstances.begin(), parentInstances.end());
            ReleaseCeilings parents{};
            while (!pending.empty())
            {
                auto identity = std::move(pending.back());
                pending.pop_back();
                if (!visited.insert(identity).second) continue;
                const auto found = states.find(identity);
                if (found == states.end()) continue;
                for (const auto *state : found->second)
                {
                    parents.emplace(state->request.name, *ParseSemanticVersion(state->package.coordinate.exactVersion));
                    for (const auto &origin : state->request.origins)
                        if (origin.kind == "PackageRequirement") pending.push_back(origin.from);
                }
            }
            for (const auto &[parent, version] : parents)
            {
                auto branch = ceilings;
                branch[parent] = version;
                if (scheduled.insert(branch).second) alternatives.push_back(std::move(branch));
            }
        }

        auto SolvePackageRanges(const std::vector<SemanticResolutionRequest> &requests, std::vector<ProductResolution> &products,
                                const ReleaseCeilings &ceilings, std::set<ReleaseCeilings> &scheduled,
                                std::vector<ReleaseCeilings> &alternatives) -> std::vector<ManifestDiagnostic>
        {
            std::set<std::vector<std::string>> visited{};
            while (true)
            {
                std::vector<std::string> signature{};
                for (const auto &product : products) signature.push_back(PendingSignature(product.pending));
                if (!visited.insert(std::move(signature)).second)
                {
                    std::set<std::string> parents{};
                    for (const auto &product : products)
                        for (const auto &[key, pending] : product.pending)
                            for (const auto &origin : pending.origins)
                                if (origin.kind == "PackageRequirement") parents.insert(origin.from);
                    ScheduleEarlierParents(products, parents, ceilings, scheduled, alternatives);
                    return {ManifestDiagnostic{.code = "NGIN6004", .message = "linked package requirements form a resolution cycle"}};
                }
                std::vector<ManifestDiagnostic> diagnostics{};
                std::map<std::string, std::vector<Consumer>> linked{};
                for (std::size_t i = 0; i < products.size(); ++i)
                {
                    auto &product = products[i];
                    product.states.clear();
                    for (const auto &[key, pending] : product.pending)
                    {
                        const Consumer consumer{pending, requests[i], product};
                        if (pending.context == PackageInstanceContext::Target)
                            linked[pending.name].push_back(consumer);
                        else
                            ResolveSharedPackage({consumer}, std::nullopt, diagnostics);
                    }
                }
                std::set<std::string> rejectedParents{};
                for (const auto &[name, consumers] : linked)
                {
                    const auto limit = ceilings.find(name);
                    const auto before = limit == ceilings.end() ? std::nullopt : std::optional{limit->second};
                    if (ResolveSharedPackage(consumers, before, diagnostics)) continue;
                    for (const auto &consumer : consumers)
                        for (const auto &origin : consumer.pending.origins)
                            if (origin.kind == "PackageRequirement") rejectedParents.insert(origin.from);
                }

                bool changed = false;
                for (auto &product : products)
                    if (ExpandRequirements(product, diagnostics)) changed = true;
                // Another product can introduce a tighter range, changing a selected
                // release and removing requirements that failed in this iteration.
                if (changed) continue;
                for (const auto &product : products)
                    diagnostics.insert(diagnostics.end(), product.capabilities.diagnostics.begin(), product.capabilities.diagnostics.end());
                if (!diagnostics.empty())
                {
                    // Reconsider the release that introduced an unsatisfied dependency.
                    // A narrower parent range is private to this search branch.
                    ScheduleEarlierParents(products, rejectedParents, ceilings, scheduled, alternatives);
                    return diagnostics;
                }
                return {};
            }
        }


    } // namespace

    auto SemanticResolutionResult::Succeeded() const -> bool { return graph.has_value() && diagnostics.empty(); }

    auto ResolveLinkedCompositions(std::vector<SemanticResolutionRequest> requests) -> LinkedCompositionResult
    {
        LinkedCompositionResult result{};
        std::vector<ProductResolution> products(requests.size());
        for (std::size_t i = 0; i < requests.size(); ++i)
        {
            auto &request = requests[i];
            auto refined = ApplyProjectRefinements(request.project, request.targetSelection);
            if (!refined.Succeeded()) return {.diagnostics = std::move(refined.diagnostics)};
            request.project = std::move(*refined.value);
            auto &product = products[i];
            AddProjectRoots(request, product.roots, product.edges, product.rootCapabilities, result.diagnostics);
        }
        if (!result.diagnostics.empty()) return result;
        std::vector<ReleaseCeilings> alternatives(1);
        std::set<ReleaseCeilings> scheduled{{}};
        std::vector<ManifestDiagnostic> firstFailure{};
        while (!alternatives.empty())
        {
            auto ceilings = std::move(alternatives.back());
            alternatives.pop_back();
            for (auto &product : products) product.pending = product.roots;
            auto errors = SolvePackageRanges(requests, products, ceilings, scheduled, alternatives);
            if (errors.empty()) break;
            if (firstFailure.empty()) firstFailure = std::move(errors);
            if (alternatives.empty()) return {.diagnostics = std::move(firstFailure)};
        }
        std::map<std::string, std::vector<PackageInstanceUse>> uses{};
        std::map<std::string, bool> sideBySide{};
        for (std::size_t i = 0; i < products.size(); ++i)
            for (const auto &[key, state] : products[i].states)
            {
                if (state.request.context != PackageInstanceContext::Target) continue;
                const auto &name = state.request.name;
                const auto allowed = requests[i].platformAllowsSideBySidePackages &&
                                     state.package.coexistence == PackageCoexistence::SideBySide;
                auto &compatible = sideBySide.try_emplace(name, true).first->second;
                compatible = compatible && allowed;
                uses[name].push_back({.instance = state.instance, .linkageClosure = requests.front().project.name,
                                      .source = state.request.origins.front().source});
            }
        for (const auto &[name, instances] : uses)
        {
            const auto errors = ValidatePackageInstanceCoexistence(instances, PackageCoexistence::SideBySide, sideBySide.at(name));
            result.diagnostics.insert(result.diagnostics.end(), errors.begin(), errors.end());
        }
        if (!result.diagnostics.empty()) return result;
        for (std::size_t i = 0; i < products.size(); ++i)
        {
            auto graph = BuildProductGraph(requests[i], products[i]);
            result.diagnostics.insert(result.diagnostics.end(), graph.diagnostics.begin(), graph.diagnostics.end());
            result.products.push_back(std::move(graph));
        }
        return result;
    }

    auto ResolveComposition(const SemanticResolutionRequest &request) -> SemanticResolutionResult
    {
        auto linked = ResolveLinkedCompositions({request});
        if (!linked.diagnostics.empty()) return {.diagnostics = std::move(linked.diagnostics)};
        return std::move(linked.products.front());
    }
} // namespace NGIN::CLI
