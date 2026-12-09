#pragma once

#include "ManifestPaths.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace NGIN::CLI
{
    enum class ActionKind
    {
        Generate,
        Analyze,
        Format,
        Validate,
        Custom,
    };

    enum class ActionFileKind { Source, Header, File, Directory };

    struct ActionFile
    {
        std::string path{};
        ActionFileKind kind{ActionFileKind::File};
        friend auto operator<=>(const ActionFile &, const ActionFile &) = default;
    };

    [[nodiscard]] constexpr auto ActionFileKindName(ActionFileKind kind) -> std::string_view
    {
        switch (kind)
        {
        case ActionFileKind::Source: return "Source";
        case ActionFileKind::Header: return "Header";
        case ActionFileKind::Directory: return "Directory";
        default: return "File";
        }
    }

    struct ActionInputDeclaration
    {
        ActionFileKind kind{ActionFileKind::File};
        std::string include{};
        std::optional<std::string> exclude{};
        ManifestSourceRange source{};
    };

    struct ActionOutputDeclaration
    {
        ActionFileKind kind{ActionFileKind::File};
        PortablePath path{};
        ManifestSourceRange source{};
    };

    struct SemanticActionContract
    {
        ActionKind kind{ActionKind::Custom};
        std::string toolExport{};
        std::vector<ActionInputDeclaration> inputs{};
        std::vector<ActionOutputDeclaration> outputs{};
        std::vector<std::string> arguments{};
        std::optional<PortablePath> workingDirectory{};
        std::map<std::string, std::string, std::less<>> environment{};
        bool deterministic{false};
        ManifestSourceRange source{};
    };

    [[nodiscard]] auto ActionKindName(ActionKind kind) -> std::string_view;
}
