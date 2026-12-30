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
    class ExtensionDocument;
    struct CookTicket
    {
        std::string target;
        SDK::Id revision{};
    };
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
        auto Open(std::string_view type, const std::filesystem::path& file) -> std::string;
        void Close(std::string_view target);
        auto Find(std::string_view target) const -> ExtensionDocument*;
        auto ForView(std::string_view type, std::string_view resource) const -> const ExtensionDocument*;
        auto Documents(std::string_view type = {}) const -> std::vector<const ExtensionDocument*>;
        auto Count() const -> std::size_t;
        auto Generation() const -> SDK::Id;
        auto CompleteCook(const CookTicket&, std::string result) const -> std::string;
        // A scope lives only through the synchronous command callback.
        struct Binding
        {
            ExtensionDocument*& slot;
            ExtensionDocument* previous;
            ~Binding() { slot = previous; }
        };
        auto Bind(ExtensionDocument* document) -> Binding;
        auto Current() const -> ExtensionDocument&;
        bool DocumentOpen() const;
        bool Supports(std::string_view type) const;
        bool Dirty() const;
        void Save();
        void Discard();
        bool Previewing() const;
    private:
        struct Data;
        std::unique_ptr<Data> m_data;
        std::vector<SDK::View> m_views;
        std::vector<SDK::Placement> m_placements;
    };
}
