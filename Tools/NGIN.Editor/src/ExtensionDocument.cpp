#include "ExtensionDocument.hpp"
#include "Commands.hpp"
#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using Error = std::runtime_error;
        using namespace Serialization;
        constexpr auto Limit = 128 * 1024u;

        auto Path(const std::filesystem::path& file) -> IO::Path
        {
            auto path = file.generic_u8string();
            return IO::Path(std::string_view(reinterpret_cast<const char*>(path.data()), path.size()));
        }

        auto Read(const std::filesystem::path& file) -> std::optional<std::string>
        {
            IO::LocalFileSystem fs;
            const auto path = Path(file);
            const auto info = fs.GetInfo(path);
            if (!info) throw Error("Cannot inspect document");
            if (!info->exists) return {};
            if (info->type != IO::EntryType::File || info->size > 2 * Limit + 1 ||
                std::filesystem::is_symlink(file)) throw Error("Invalid document file");
            auto text = IO::ReadAllText(fs, path);
            if (!text) throw Error("Cannot read document");
            return std::string(text->View());
        }

        void Publish(const std::filesystem::path& file, const std::string& content,
                     const std::optional<std::string>& expected)
        {
            IO::LocalFileSystem fs;
            const auto path = Path(file);
            auto temp = fs.CreateTempFile(path.Parent(), "ngin");
            if (!temp) throw Error("Cannot create document temporary file");
            try
            {
                if (!IO::WriteAllText(fs, *temp, content)) throw Error("Document write failed");
                if (Read(file) != expected) throw Error("Document changed on disk");
                auto result = expected ? fs.ReplaceFile(*temp, path) : fs.RenameNoReplace(*temp, path);
                if (!result) throw Error("Cannot publish document");
            }
            catch (...)
            {
                (void)fs.RemoveFile(*temp);
                throw;
            }
        }

        auto Output(std::string& out) -> SDK::Writer
        {
            return {&out, [](void* p, const char* text) {
                auto& s = *static_cast<std::string*>(p);
                if (text) s.assign(text, std::min<std::size_t>(std::char_traits<char>::length(text), Limit + 1));
            }};
        }
    }

    void ExtensionDocument::Validate(const std::string& text) const
    {
        if (!m_codec || text.size() > Limit || text.contains('\0')) throw Error("Invalid document or size over 128 KiB");
        const auto json = JSON::Parse(text);
        if (!json || !json->Root().TryObject()) throw Error("Expected JSON document");
        const auto version = json->Root().TryObject()->Find("version");
        if (!version || version->TryUInt64() != m_codec->version) throw Error("Unsupported document version");
        std::string problem;
        if (!m_codec->validate(text.c_str(), Output(problem))) throw Error(problem);
    }

    auto ExtensionDocument::Name() const -> std::string
    {
        const auto text = m_file.filename().u8string();
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    }

    auto ExtensionDocument::Address() const -> std::string
    {
        return std::format(R"("target":{},"baseRevision":"{}")", Quote(m_target), m_revision);
    }

    void ExtensionDocument::Open(const SDK::Codec& codec, const std::filesystem::path& file, std::string target)
    {
        if (m_codec) throw Error("A custom document is already open");
        if (!file.is_absolute() || !std::filesystem::is_regular_file(file) || std::filesystem::is_symlink(file))
            throw Error("Expected an absolute local document path");
        ExtensionDocument next;
        next.m_codec = &codec;
        next.m_file = std::filesystem::canonical(file);
        next.m_target = std::move(target);
        // Layout keys survive restarts. They are never accepted as open-generation tokens.
        SDK::Id key = 14695981039346656037ull;
        for (auto byte : next.m_file.generic_u8string()) key = (key ^ byte) * 1099511628211ull;
        next.m_resource = std::format("file-{:016x}", key);
        next.m_recovery = next.m_file;
        next.m_recovery += ".ngin-recover";
        next.m_content = next.m_saved = Read(next.m_file).value_or("");
        next.Validate(next.m_content);
        next.m_checkpoint = Read(next.m_recovery);
        next.m_recoverable = next.m_checkpoint.has_value();
        next.m_past.reserve(65);
        next.m_future.reserve(65);
        *this = std::move(next);
    }

    void ExtensionDocument::Checkpoint(const std::string& next)
    {
        if (next == m_saved)
        {
            if (m_checkpoint && Read(m_recovery) == m_checkpoint)
                std::filesystem::remove(m_recovery);
            m_checkpoint.reset();
            m_recoverable = false;
            return;
        }
        auto bytes = m_saved + '\0' + next;
        Publish(m_recovery, bytes, m_checkpoint);
        m_checkpoint = std::move(bytes);
    }

    void ExtensionDocument::Recover()
    {
        if (!m_recoverable || !m_checkpoint || !m_checkpoint->starts_with(m_saved + '\0'))
            throw Error("Missing recovery or source conflict");
        auto text = m_checkpoint->substr(m_saved.size() + 1);
        Validate(text);
        m_past.push_back(m_content);
        m_content = std::move(text);
        m_recoverable = false;
        ++m_revision;
    }

    auto ExtensionDocument::Preview(std::string text) -> std::string
    {
        if (m_recoverable) throw Error("Recover or discard the previous draft first");
        Validate(text);
        auto diff = "{\"before\":" + m_content + ",\"after\":" + text + "}";
        m_draft = std::move(text);
        ++m_revision;
        return diff;
    }

    void ExtensionDocument::Commit()
    {
        if (!m_draft) throw Error("No document preview");
        if (m_content != *m_draft)
        {
            Checkpoint(*m_draft);
            m_past.push_back(std::move(m_content));
            if (m_past.size() > 64) m_past.erase(m_past.begin());
            m_content = std::move(*m_draft);
            m_future.clear();
        }
        Cancel();
    }

    void ExtensionDocument::Step(bool redo)
    {
        auto& from = redo ? m_future : m_past;
        auto& to = redo ? m_past : m_future;
        if (m_draft || from.empty()) throw Error("No history step available");
        Checkpoint(from.back());
        to.push_back(std::move(m_content));
        m_content = std::move(from.back());
        from.pop_back();
        ++m_revision;
    }

    void ExtensionDocument::Save()
    {
        if (m_draft || m_recoverable) throw Error("Resolve draft before saving");
        if (!Dirty()) return;
        Validate(m_content);
        Publish(m_file, m_content, m_saved);
        m_saved = m_content;
        Checkpoint(m_content);
        ++m_revision;
    }

    void ExtensionDocument::Discard()
    {
        Checkpoint(m_saved);
        Cancel();
        m_content = m_saved;
        m_past.clear();
        m_future.clear();
        ++m_revision;
    }

    auto ExtensionDocument::Cook() const -> std::string
    {
        if (m_draft || m_recoverable || !m_codec || !m_codec->cook) throw Error("Cook unavailable");
        Validate(m_content);
        std::string out;
        if (!m_codec->cook(m_content.c_str(), Output(out))) throw Error(out);
        auto value = JSON::Parse(out);
        if (out.size() > Limit || !value || !value->Root().TryObject()) throw Error("Invalid cooked object");
        return out;
    }

    auto ExtensionDocument::State() const -> std::string
    {
        return std::format(R"({{"type":{},"dirty":{},"preview":{},"recovery":{},"canUndo":{},"canRedo":{},"source":{}}})",
            Quote(Type()), Dirty(), Previewing(), m_recoverable, !m_past.empty(), !m_future.empty(), Content());
    }
}
