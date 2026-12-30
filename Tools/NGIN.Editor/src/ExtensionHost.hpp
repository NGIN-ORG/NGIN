#pragma once

#include <NGIN/Editor/Extension.hpp>
#include <filesystem>
#include <span>
#include <string>
#include <vector>
#include <memory>

namespace NGIN::Editor
{
    class Controller;
    struct ExtensionSource
    {
        std::filesystem::path file;
        std::string digest;
    };

    class ExtensionHost
    {
    public:
        ExtensionHost();
        ~ExtensionHost();
        ExtensionHost(const ExtensionHost&) = delete;
        ExtensionHost& operator=(const ExtensionHost&) = delete;
        void Attach(Controller&, std::span<const ExtensionSource> sources,
                    std::span<const SDK::Extension* const> linked = {}, bool remote = false);
        void Shutdown();
        auto Views() const -> std::span<const SDK::View> { return m_views; }
        auto Placements() const -> std::span<const SDK::Placement> { return m_placements; }
        bool Send(Controller&, const SDK::View&, SDK::Frame&) const;
        bool Send(const Controller&, const SDK::View&, SDK::Frame&) const;
        bool Has(std::string_view owner) const;
        auto Service(std::string_view owner, std::string_view id, unsigned version, unsigned size) const -> const void*;
        void Open(std::string_view type, const std::filesystem::path& file);
        bool DocumentOpen() const;
        auto DocumentType() const -> std::string_view;
        bool Dirty() const;
        bool CanStep(bool redo) const;
        void Save();
        void Discard();
        void Cancel();
        void Commit();
        bool Previewing() const;
        auto Content() const -> const char*;
        auto Preview(std::string text) -> std::string;
    private:
        struct Data;
        std::unique_ptr<Data> m_data;
        std::vector<SDK::View> m_views;
        std::vector<SDK::Placement> m_placements;
    };
}
