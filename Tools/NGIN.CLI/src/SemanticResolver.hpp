#pragma once

#include "CMakeIntegration.hpp"
#include "CompositionGraph.hpp"
#include "PackageModel.hpp"

#include <map>
#include <optional>
#include <set>
#include <vector>

namespace NGIN::CLI
{
    struct SemanticResolutionRequest
    {
        SemanticProject project{};
        fs::path projectDirectory{};
        fs::path workspaceRoot{};
        SelectionFacts targetSelection{};
        SelectionFacts hostSelection{};
        std::vector<const PackageProvider *> packageProviders{};
        std::map<std::string, std::vector<SourcedVersionConstraint>, std::less<>> centralVersions{};
        std::map<std::string, std::string, std::less<>> packageSourceBindings{};
        std::map<std::string, std::vector<PackageOptionAssignment>, std::less<>> packageOptions{};
        std::map<std::string, std::string, std::less<>> capabilityPreferences{};
        std::set<DependencyContext> dependencyContexts{};
        std::set<ActionKind> actionKinds{ActionKind::Generate};
        bool targetCaseInsensitive{false};
        using Pins = std::map<std::pair<std::string, PackageInstanceContext>, PackageCoordinate>;
        std::optional<Pins> lockedPackages{};
        bool allowSymlinks{false};
        bool providerIntegrityRequired{false};
        bool allowNonHermeticProviders{true};
        bool platformAllowsSideBySidePackages{false};
    };

    struct SemanticResolutionResult
    {
        std::optional<ResolvedCompositionGraph> graph{};
        ResolvedCMakeIntegrationBindings cmakeIntegrations{};
        // Physical CPS locations are deployment bindings, never portable graph identities.
        std::map<std::string, fs::path, std::less<>> pluginArtifacts{};
        std::map<std::pair<fs::path, std::size_t>, PackageCoordinate> navigation{};
        std::vector<ManifestDiagnostic> diagnostics{};

        [[nodiscard]] auto Succeeded() const -> bool;
    };

    struct LinkedCompositionResult
    {
        std::vector<SemanticResolutionResult> products{};
        std::vector<ManifestDiagnostic> diagnostics{};
    };

    [[nodiscard]] auto ResolveLinkedCompositions(std::vector<SemanticResolutionRequest> requests)
        -> LinkedCompositionResult;
    [[nodiscard]] auto ResolveComposition(const SemanticResolutionRequest &request) -> SemanticResolutionResult;
} // namespace NGIN::CLI
