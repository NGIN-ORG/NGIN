#pragma once

#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <chrono>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace NGIN::Editor
{
    class Controller;
    enum class Action;
    using Arguments = Serialization::JSON::ObjectView;

    enum class Kind { Id, String, Integer, Number, Boolean, Array, Object };
    enum class Access : unsigned { Read = 0, Edit = 1, Save = 2, Destructive = 4, Jobs = 8, Local = 16, All = 15 };

    struct Parameter
    {
        std::string name;
        Kind kind;
        std::string description;
        bool required{};
        // Array item schema for discovery. The handler validates nested values.
        std::string itemsSchema;
        UIntSize minItems{}, maxItems{};
    };

    struct Command
    {
        std::string id, label, description;
        Access access{};
        std::vector<Parameter> parameters;
        // A handler returns a JSON object or throws a diagnostic. Handlers execute on the editor thread.
        std::function<std::string(Controller&, const Arguments&)> run;
        std::function<std::string(const Controller&)> disabled;
        std::string shortcut;
        Action action{};
        UInt64 actionValue{};
        UIntSize minimumArguments{}; // Patches can require input without requiring a particular field.
        std::string owner;
        bool remote{true}, previewEnd{};
        std::string previewCancel, previewCommit;
        [[nodiscard]] auto RequiresArguments() const -> bool;
    };

    auto Quote(std::string_view text) -> std::string;
    auto ReadId(std::string_view text) -> UInt64;

    class CommandRegistry
    {
    public:
        CommandRegistry();
        void Retire(std::string_view owner);
        auto Read(Controller& app, std::string_view id, std::string_view arguments) -> std::string;
        void Lifecycle(std::string_view preview, std::string_view commit, std::string_view cancel);
        auto Exposed(std::string_view id) const -> bool { return Find(id) != nullptr; }
        auto Add(Command command) -> bool;
        auto Remove(std::string_view id) -> bool;
        [[nodiscard]] auto List() const -> const std::vector<Command>& { return m_commands; }
        [[nodiscard]] auto Reason(const Controller& app, const Command& command) const -> std::string;
        auto Run(Controller& app, std::string_view id) -> bool;
        auto RunNative(Controller& app, std::string_view id, std::string_view arguments = "{}") -> bool;
        [[nodiscard]] auto Binding(Action action, UInt64 id = 0) const -> const Command*;
        void Invoke(Controller& app, Action action, UInt64 id);
        auto Dispatch(Controller& app, std::string_view request, Access grants, std::string_view client) -> std::string;
        void Disconnect(Controller& app, std::string_view client);
        void AcceptPreview(Controller& app);
        void Expire(Controller& app);
        auto Previewing() const -> bool { return !m_owner.empty(); }
        auto LocalCommit() const -> std::string_view { return m_owner.empty() ? std::string_view(m_commit) : std::string_view{}; }
        auto LocalCancel() const -> std::string_view { return m_owner.empty() ? std::string_view(m_cancel) : std::string_view{}; }
        bool windowed{true};
        bool paired{};
        bool writable{};

    private:
        struct Entry
        {
            std::string client, requestId, request, response;
        };
        auto Find(std::string_view id) const -> const Command*;
        auto RunLocal(Controller& app, std::string_view id, std::string_view arguments, bool palette) -> bool;
        void Synchronize(const Controller& app);
        auto Catalog(const Controller& app, Access grants, Arguments args) const -> std::string;
        auto State(const Controller& app) const -> std::string;
        auto Blocked(const Controller& app, const Command& command) const -> std::string;
        void Record(std::string_view command, std::string_view client, bool success);
        std::vector<Command> m_commands;
        std::deque<Entry> m_recent;
        std::deque<std::string> m_journal;
        std::string m_document, m_owner, m_diff, m_cancel, m_commit;
        UInt64 m_catalogGeneration{};
        std::chrono::steady_clock::time_point m_deadline{};
        UInt64 m_generation{}, m_editRevision{}, m_revision{}, m_selected{};
        bool m_executing{};
    };

    void RegisterSceneCommands(CommandRegistry& registry);
    void RegisterHostCommands(CommandRegistry& registry);
    void RegisterBoundsExtension(CommandRegistry& registry);
}
