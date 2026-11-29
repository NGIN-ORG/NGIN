#pragma once

#include "DerivedPlans.hpp"
#include "CMakeIntegration.hpp"

#include <set>

namespace NGIN::CLI
{
    struct CMakeAdapterCapabilities
    {
        bool cxxModules{true};
        bool crossCompilation{true};
        bool multiConfiguration{true};
        std::string adapterVersion{"builtin"};
    };

    struct CMakeAdapterContext
    {
        CMakeAdapterCapabilities capabilities{};
        std::string generator{};
        std::optional<std::string> toolchainFile{};
        bool multiConfiguration{false};
        bool crossCompiling{false};
        std::string projectRoot{};
        std::string buildRoot{};
        std::string actionOutputRoot{};
        std::string actionContextRoot{};
        std::set<ActionKind> actionKinds{ActionKind::Generate};
    };

    struct CMakePlanResult
    {
        std::optional<BuildPlan> build{};
        std::optional<ActionPlan> actions{};
        std::vector<ManifestDiagnostic> diagnostics{};

        [[nodiscard]] auto Succeeded() const -> bool;
    };

    [[nodiscard]] auto DeriveCMakePlans(const ResolvedCompositionGraph &graph,
                                        const ResolvedCMakeIntegrationBindings &bindings,
                                        const CMakeAdapterContext &context = {}) -> CMakePlanResult;
    struct CMakeProductPlan
    {
        const BuildPlan &build;
        const ActionPlan &actions;
    };
    [[nodiscard]] auto GenerateHostToolsProject(std::span<const CMakeProductPlan> products) -> std::string;
    [[nodiscard]] auto GenerateCMakeWorkspace(std::span<const CMakeProductPlan> products) -> std::string;
    [[nodiscard]] auto CMakeActionTarget(std::string_view product, std::string_view action) -> std::string;
    [[nodiscard]] auto GenerateCMakeProject(const BuildPlan &plan, const ActionPlan &actions) -> std::string;
}
