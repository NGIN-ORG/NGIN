#pragma once

#include <NGIN/Editor/Extension.hpp>
#include <filesystem>
#include <vector>
#include <string>
#include <optional>

namespace NGIN::Editor
{
    // One independently saved document shared by all its views. A history entry
    // stores bytes, never a callback or pointer into an extension.
    class ExtensionDocument
    {
    public:
        void Open(const SDK::Codec& codec, const std::filesystem::path& file, std::string target);
        auto Target() const -> const std::string& { return m_target; }
        auto Resource() const -> const std::string& { return m_resource; }
        auto File() const -> const std::filesystem::path& { return m_file; }
        auto Revision() const -> SDK::Id { return m_revision; }
        auto Name() const -> std::string;
        auto Address() const -> std::string;
        auto Preview(std::string text) -> std::string;
        void Commit();
        void Cancel() { if (m_draft) { m_draft.reset(); ++m_revision; } }
        void Step(bool redo);
        void Save();
        void Discard();
        void Recover();
        auto Cook() const -> std::string;
        auto State() const -> std::string;
        bool CanStep(bool redo) const { return !m_draft && !(redo ? m_future : m_past).empty(); }
        auto Dirty() const -> bool { return m_content != m_saved; }
        auto Previewing() const -> bool { return bool(m_draft); }
        auto Content() const -> const char* { return m_draft ? m_draft->c_str() : m_content.c_str(); }
        auto Type() const -> std::string_view { return m_codec ? m_codec->type : ""; }
    private:
        void Validate(const std::string&) const;
        void Checkpoint(const std::string&);
        const SDK::Codec* m_codec{};
        std::string m_target, m_resource;
        SDK::Id m_revision{1};
        std::filesystem::path m_file, m_recovery;
        std::vector<std::string> m_past, m_future;
        std::string m_content, m_saved;
        std::optional<std::string> m_draft, m_checkpoint;
        bool m_recoverable{};
    };
}
