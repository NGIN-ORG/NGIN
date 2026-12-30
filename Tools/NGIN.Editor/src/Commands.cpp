#include "Controller.hpp"
#include "ExtensionDocument.hpp"
#include "PostPanel.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <random>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        namespace Json = Serialization::JSON;
        using Clock = std::chrono::steady_clock;

        struct RoutingError : std::runtime_error
        {
            RoutingError(const char* type, const char* message) : std::runtime_error(message), code(type) {}
            const char* code;
        };

        auto Allowed(Access grants, Access needed) -> bool
        {
            return (unsigned(grants) & unsigned(needed)) == unsigned(needed);
        }

        auto Name(Access access) -> const char*
        {
            switch (access)
            {
            case Access::Read: return "read";
            case Access::Edit: return "edit";
            case Access::Save: return "save";
            case Access::Destructive: return "destructive";
            case Access::Jobs: return "jobs";
            default: return "local";
            }
        }

        auto Schema(const Command& command, bool multipleDocuments) -> std::string
        {
            std::string properties, required;
            constexpr std::string_view types[]{"string", "string", "integer", "number", "boolean", "array", "object"};
            for (const auto& p : command.parameters)
            {
                if (!properties.empty()) properties += ',';
                properties += Quote(p.name) + ":{\"type\":" + Quote(types[int(p.kind)]) +
                              ",\"description\":" + Quote(p.description);
                if (p.kind == Kind::Id) properties += R"(,"pattern":"^(0|[1-9][0-9]{0,19})$")";
                if (p.kind == Kind::Array)
                {
                    if (p.minItems) properties += std::format(R"(,"minItems":{})", p.minItems);
                    if (p.maxItems) properties += std::format(R"(,"maxItems":{})", p.maxItems);
                    properties += R"(,"items":)";
                    properties += p.itemsSchema.empty() ? "{}" : p.itemsSchema;
                }
                properties += "}";
                const bool address = multipleDocuments && !command.documentType.empty() &&
                    (p.name == "target" || (p.name == "baseRevision" && command.access != Access::Read));
                if (p.required || address)
                {
                    if (!required.empty()) required += ',';
                    required += Quote(p.name);
                }
            }
            const auto minimum = command.minimumArguments ?
                std::format(R"(,"minProperties":{})", command.minimumArguments) : std::string{};
            return R"({"type":"object","additionalProperties":false,"properties":{)" + properties +
                   "},\"required\":[" + required + "]" + minimum + "}";
        }

        auto String(Arguments object, std::string_view key) -> std::string_view
        {
            if (const auto v = object.Find(key))
                if (const auto s = v->TryString(); s && !s->empty() && !s->contains('\0')) return *s;
            throw std::runtime_error("Expected string field " + std::string(key));
        }

        void Validate(const Command& command, Arguments args)
        {
            if (args.Size() < command.minimumArguments) throw std::runtime_error("Too few command arguments");
            for (const auto& parameter : command.parameters)
                if (parameter.required && !args.Find(parameter.name))
                    throw std::runtime_error("Missing argument " + parameter.name);
            for (const auto member : args)
            {
                const auto p = std::ranges::find(command.parameters, member.Key(), &Parameter::name);
                if (p == command.parameters.end()) throw std::runtime_error("Unknown command argument");
                const auto v = member.Value();
                switch (p->kind)
                {
                case Kind::Id: (void)ReadId(String(args, p->name)); continue;
                case Kind::String: if (const auto s = v.TryString(); s && !s->contains('\0')) continue; break;
                case Kind::Number: if (v.TryDouble()) continue; break;
                case Kind::Integer: if (!v.IsDouble() && (v.TryUInt64() || v.TryInt64())) continue; break;
                case Kind::Boolean: if (v.TryBool()) continue; break;
                case Kind::Array: if (v.TryArray()) continue; break;
                case Kind::Object: if (v.TryObject()) continue; break;
                }
                throw std::runtime_error("Invalid type for " + p->name);
            }
        }
    }

    auto ReadId(std::string_view text) -> UInt64
    {
        UInt64 id{};
        const auto result = std::from_chars(text.data(), text.data() + text.size(), id);
        if (result.ec != std::errc{} || result.ptr != text.data() + text.size() ||
            (text.size() > 1 && text.front() == '0')) throw std::runtime_error("Expected a decimal 64-bit ID string");
        return id;
    }

    auto Quote(std::string_view text) -> std::string
    {
        std::string result{"\""};
        for (const unsigned char c : text)
        {
            if (c < 32) result += std::format("\\u{:04x}", unsigned(c));
            else
            {
                if (c == '"' || c == '\\') result += '\\';
                result += char(c);
            }
        }
        result += '"';
        return result;
    }

    CommandRegistry::CommandRegistry()
    {
        RegisterHostCommands(*this);
        RegisterSceneCommands(*this);
        RegisterAssetCommands(*this);
        Lifecycle("scene.edit.preview", "scene.edit.commit", "scene.edit.cancel");
        Lifecycle("scene.landscape.preview", "scene.landscape.commit", "scene.landscape.cancel");
        RegisterBoundsExtension(*this);
        Add({.id="inspector.lights", .label="Lights",
             .description="Edit local lights, circuits and door switches", .access=Access::Edit,
             .run=[](Controller& app, const Arguments&) {
                 app.studio = {};
                 app.post.open = false;
                 app.lighting.open = true;
                 app.inspectorOffset = 0;
                 app.tintOwner = 0;
                 app.desktop.Show(Panel::Inspector);
                 app.Reflow();
                 return std::string("{}");
             },
             .disabled=[](const Controller& app) { return app.camera.orthographic ? "Open a 3D scene first" : ""; },
             .action=Action::LightInspector});
        Add({.id="inspector.postProcessing", .label="Post processing",
             .description="Inspect scene-wide tone mapping, exposure and effects", .access=Access::Edit,
             .run=[](Controller& app, const Arguments&) {
                 app.studio = {};
                 app.post.open = true;
                 app.lighting.open = false;
                 app.inspectorOffset = 0;
                 app.tintOwner = 0;
                 app.desktop.Show(Panel::Inspector);
                 app.Reflow();
                 return std::string("{}");
             },
             .disabled=[](const Controller& app) { return app.camera.orthographic ? "Open a 3D scene first" : ""; },
             .action=Action::PostInspector});
        Add({.id="inspector.postAdvanced", .label="Toggle metering and adaptation", .access=Access::Edit,
             .run=[](Controller& app, const Arguments&) {
                 app.post.advanced = !app.post.advanced;
                 app.Reflow();
                 return std::string("{}");
             },
             .disabled=[](const Controller& app) {
                 return app.post.open && app.PostPreview().automatic ? "" : "Open post processing and select Auto first";
             }, .action=Action::PostInspector, .actionValue=1});
        Add({.id="scene.edit.diff", .label="Inspect pending changes",
             .description="Before and after values for the active remote preview",
             .run=[this](Controller& app, const Arguments&) {
                 return Previewing() && m_cancel == "scene.edit.cancel" ? m_diff : std::string(R"({"changes":[]})");
             }});
        Add({.id="scene.landscape.diff", .label="Inspect proposed landscape changes",
             .description="Affected layers and before/after values of the pending landscape preview.",
             .run=[this](Controller& app, const Arguments&) {
                 return Previewing() && app.Document().Landscaping() ? m_diff : std::string(R"({"changes":[]})");
             }});
        // Keep extension handlers independent of the wire protocol and of the palette.
        Add({.id="editor.state", .label="Inspect editor state", .description="Active scene, selection, history and play status",
             .run=[this](Controller& app, const Arguments&) { return State(app); }});
        Add({.id="editor.commands", .label="List editor commands", .description="Discover granted commands and their argument schemas",
             .parameters={{"offset",Kind::Integer,"Catalog page start"},{"generation",Kind::Id,"Catalog generation for continuation"}},
             .run=[this](Controller& app, const Arguments& args) { return Catalog(app, Access::All, args); }});
        Add({.id="editor.history", .label="Inspect command history", .description="Recent operation outcomes without payloads or file paths",
             .run=[this](Controller&, const Arguments&) {
                 std::string entries;
                 for (const auto& entry : m_journal) { if (!entries.empty()) entries += ','; entries += entry; }
                 return "{\"entries\":[" + entries + "]}";
             }});
    }

    auto CommandRegistry::Find(std::string_view id) const -> const Command*
    {
        const auto it = std::ranges::find(m_commands, id, &Command::id);
        return it == m_commands.end() ? nullptr : &*it;
    }

    auto Command::RequiresArguments() const -> bool
    {
        return minimumArguments || std::ranges::any_of(parameters, &Parameter::required);
    }

    auto CommandRegistry::Add(Command command) -> bool
    {
        if (m_executing || command.id.empty() || command.id.size() > 96 || !command.run || command.label.empty() ||
            command.minimumArguments > command.parameters.size() ||
            command.id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != std::string::npos ||
            Find(command.id)) return false;
        for (const auto& p : command.parameters)
            if (p.name.empty() || p.name == "requestId" || p.name == "document" || p.name == "revision" ||
                std::ranges::count(command.parameters, p.name, &Parameter::name) != 1) return false;
        ++m_catalogGeneration;
        m_commands.push_back(std::move(command));
        return true;
    }

    auto CommandRegistry::Remove(std::string_view id) -> bool
    {
        const auto it = std::ranges::find(m_commands, id, &Command::id);
        if (m_executing || it == m_commands.end() || it->action != Action::None ||
            id.starts_with("editor.")) return false;
        if (!it->owner.empty()) return false;
        ++m_catalogGeneration;
        m_commands.erase(it);
        return true;
    }

    void CommandRegistry::Retire(std::string_view owner)
    {
        if (owner.empty() || m_executing) return;
        if (owner == "@document")
        {
            m_localTarget.clear();
            m_leases.clear();
        }
        // The retiring provider drops its own draft. Release only the matching
        // lease, without invoking handlers on a controller during destruction.
        if (const auto* cancel = Find(m_cancel); cancel && cancel->owner == owner)
        {
            m_owner.clear();
            m_diff.clear();
            m_cancel.clear();
            m_commit.clear();
            ++m_revision;
        }
        if (std::erase_if(m_commands,[&](const Command& c) { return c.owner == owner; }))
        {
            ++m_catalogGeneration;
            m_recent.clear();
        }
    }

    void CommandRegistry::Lifecycle(std::string_view preview, std::string_view commit, std::string_view cancel)
    {
        if (!Find(preview) || !Find(commit) || !Find(cancel)) throw std::logic_error("Incomplete preview family");
        for (auto& command : m_commands)
        {
            if (command.id == preview)
            {
                command.previewCommit = commit;
                command.previewCancel = cancel;
            }
            if (command.id == commit || command.id == cancel) command.previewEnd = true;
        }
    }

    auto CommandRegistry::Read(Controller& app, std::string_view id, std::string_view arguments, std::string_view target)
        -> std::string
    {
        const auto* command = Find(id);
        if (!command || command->access != Access::Read || m_executing || arguments.size() > 65536)
            throw std::runtime_error("Expected a query");
        if (auto reason = Blocked(app,*command); !reason.empty()) throw std::runtime_error(reason);
        const auto parsed = Json::Parse(arguments);
        if (!parsed || !parsed->Root().TryObject()) throw std::runtime_error("Expected a JSON object");
        auto args = *parsed->Root().TryObject();
        Validate(*command,args);
        return Execute(app,*command,args,{},target);
    }

    auto CommandRegistry::Execute(Controller& app, const Command& command, Arguments args,
                                  std::string_view client, std::string_view target, std::string* address)
        -> std::string
    {
        if (command.documentType.empty()) return command.run(app,args);
        const bool remote = !client.empty(), write = command.access != Access::Read;
        if (args.Find("target"))
        {
            const auto requested = String(args,"target");
            if (!target.empty() && target != requested)
                throw RoutingError("conflict","Command target differs from the invoking view");
            target = requested;
        }
        // Enter and Escape complete the captured local gesture, never the focused tab.
        if (!remote && target.empty() && command.previewEnd) target = m_localTarget;
        if (target.empty() && app.extensions.Count() > 1)
            throw RoutingError("invalid","Specify a target from document.list");
        auto* doc = app.extensions.Find(target);
        if (!doc || (command.documentType != "*" && doc->Type() != command.documentType))
            throw RoutingError("conflict","Stale or incompatible document target");
        if (remote && write && !target.empty() && !args.Find("baseRevision"))
            throw RoutingError("invalid","Targeted writes require baseRevision");
        if (args.Find("baseRevision") && ReadId(String(args,"baseRevision")) != doc->Revision())
            throw RoutingError("conflict","Document revision changed. Inspect the target again.");

        const auto& key = doc->Target();
        if (write)
        {
            const auto it = m_leases.find(key);
            if (it != m_leases.end() && it->second.owner != client)
                throw RoutingError("busy","Another client owns this document preview");
            if (doc->Previewing() && remote && it == m_leases.end())
                throw RoutingError("unavailable","Finish the local document preview first");
            if (command.previewEnd && !doc->Previewing())
                throw RoutingError("unavailable","No matching draft on this document");
            if (doc->Previewing() && !command.previewEnd && command.previewCancel.empty())
                throw RoutingError("unavailable","Resolve the document preview first");
            if (!remote && !m_localTarget.empty() && m_localTarget != key &&
                (!command.previewCancel.empty() || command.previewEnd))
                throw RoutingError("busy","Finish the captured local gesture first");
        }
        auto binding = app.extensions.Bind(doc);
        auto result = command.run(app,args);
        if (write && !command.previewCancel.empty())
        {
            if (remote)
            {
                m_leases[key] = {std::string(client), Clock::now()+std::chrono::seconds(60)};
                app.message = app.extensions.Count() == 1 ? "Remote preview    /    Enter to keep    Esc to cancel" :
                              "Remote preview    /    " + doc->Name();
            }
            else m_localTarget = key;
        }
        else if (command.previewEnd)
        {
            if (remote) m_leases.erase(key);
            else m_localTarget.clear();
        }
        if (address) *address = doc->Address() + ",";
        return result;
    }

    void CommandRegistry::Synchronize(const Controller& app)
    {
        if (m_extensionGeneration != app.extensions.Generation())
        {
            m_extensionGeneration = app.extensions.Generation();
            ++m_catalogGeneration;
            m_recent.clear();
            ++m_revision;
        }
        if (m_generation != app.m_documentSerial)
        {
            m_generation = app.m_documentSerial;
            std::random_device random;
            m_document = std::format("{:08x}{:08x}-{}", random(), random(), m_generation);
            m_recent.clear();
            ++m_revision;
        }
        if (app.Document().Revision() != m_editRevision || app.Document().Selected() != m_selected)
        {
            m_editRevision = app.Document().Revision();
            m_selected = app.Document().Selected();
            ++m_revision;
        }
    }

    auto CommandRegistry::Blocked(const Controller& app, const Command& command) const -> std::string
    {
        if (command.id == "editor.disconnect") return command.disabled(app);
        if (command.access != Access::Read)
        {
            const bool dialog = command.id.starts_with("dialog.");
            if (app.land.plan.draft && command.access != Access::Local && command.action != Action::MapOrigin &&
                command.action != Action::MapCamera && command.action != Action::TerrainMode)
                return "Apply or cancel the landscape proposal first";
            if (app.Prompt() != dialog) return dialog ? "No dialog" : "Resolve the current dialog first";
            if (command.previewEnd && command.documentType.empty() && (command.id != m_commit && command.id != m_cancel))
                return "No matching pending preview";
            if (command.previewEnd && !command.documentType.empty() && !app.extensions.Previewing())
                return "No matching pending preview";
            if (!command.previewEnd && (app.Document().Editing() ||
                (app.extensions.Previewing() && command.documentType.empty()) ||
                app.Dragging() || app.Naming() || app.Searching() != Panel::Count))
                return "Finish the current edit first";
            if (app.Playing() && !command.id.starts_with("play.") && !command.id.starts_with("view.") &&
                command.action != Action::Palette && command.action != Action::Close)
                return "Stop play mode first";
        }
        return command.disabled ? command.disabled(app) : std::string{};
    }

    auto CommandRegistry::Reason(const Controller& app, const Command& command) const -> std::string
    {
        if (auto reason = Blocked(app, command); !reason.empty()) return reason;
        if (command.RequiresArguments()) return "Requires arguments";
        return {};
    }

    auto CommandRegistry::Catalog(const Controller& app, Access grants, Arguments args) const -> std::string
    {
        const auto start = args.Find("offset");
        const auto offset = start ? start->TryUInt64().value_or(m_commands.size()+1) : 0;
        if (offset > m_commands.size() || (offset && !args.Find("generation")) ||
            (args.Find("generation") && ReadId(String(args,"generation")) != m_catalogGeneration))
            throw std::runtime_error("Stale catalog page. Restart discovery");
        std::string out, next;
        for (auto index = offset; index < m_commands.size(); ++index)
        {
            const auto& c = m_commands[index];
            if (!c.remote || !Allowed(grants,c.access)) continue;
            if (out.size() > 256 * 1024)
            {
                next = ",\"nextOffset\":" + std::to_string(index);
                break;
            }
            if (!out.empty()) out += ',';
            const auto reason = Blocked(app, c);
            out += std::format(R"({{"id":{},"version":1,"label":{},"description":{},"access":"{}","available":{},"reason":{},"inputSchema":{},"previewCancel":{}}})",
                               Quote(c.id), Quote(c.label), Quote(c.description.empty() ? c.label : c.description),
                               Name(c.access), reason.empty(), Quote(reason), Schema(c,app.extensions.Count()>1), Quote(c.previewCancel));
        }
        return "{\"commands\":[" + out + "],\"generation\":\"" + std::to_string(m_catalogGeneration) + "\"" + next + "}";
    }

    auto CommandRegistry::State(const Controller& app) const -> std::string
    {
        const auto& d = app.Document();
        std::string selection;
        for (auto id : app.selection)
        {
            if (!selection.empty()) selection += ',';
            selection += Quote(std::to_string(id));
        }
        return std::format(R"({{"name":{},"selected":"{}","selection":[{}],"dirty":{},"canUndo":{},"canRedo":{},"editing":{},"playing":{},"paused":{},"tick":"{}","grid":{},"windowed":{},"prompt":{},"recovering":{},"activeProject":{},"projectPlay":{}}})",
            Quote(app.Title()), d.Selected(), selection, d.Dirty(), d.CanUndo(), d.CanRedo(), d.Editing(),
            app.Playing(), app.paused, app.Snapshot().tick, app.grid, windowed, app.Prompt(), app.Recovering(), app.active,
            app.previewPlay != nullptr);
    }

    void CommandRegistry::Record(std::string_view command, std::string_view client, bool success)
    {
        if (m_journal.size() >= 128) m_journal.pop_front();
        m_journal.push_back(std::format(R"({{"command":{},"client":{},"revision":"{}","ok":{}}})",
                                       Quote(command), Quote(client), m_revision, success));
    }

    auto CommandRegistry::Run(Controller& app, std::string_view id) -> bool
    {
        return RunLocal(app, id, "{}", true);
    }

    auto CommandRegistry::RunNative(Controller& app, std::string_view id, std::string_view arguments, std::string_view target) -> bool
    {
        return RunLocal(app, id, arguments, false, target);
    }

    auto CommandRegistry::RunLocal(Controller& app, std::string_view id, std::string_view arguments, bool palette,
                                   std::string_view target) -> bool
    {
        const auto* command = Find(id);
        if (!command || m_executing) return false;
        app.message = palette ? Reason(app, *command) : Blocked(app, *command);
        if (!app.message.empty()) return false;
        try
        {
            const auto parsed = Json::Parse(arguments);
            if (!parsed || !parsed->Root().TryObject()) throw std::runtime_error("Expected command arguments");
            const auto args = *parsed->Root().TryObject();
            Validate(*command, args);
            m_executing = true;
            const auto result = Execute(app,*command,args,{},target);
            if (!command->previewCancel.empty())
            {
                m_cancel = command->previewCancel;
                m_commit = command->previewCommit;
            }
            else if (command->previewEnd)
            {
                m_cancel.clear();
                m_commit.clear();
                m_diff.clear();
                m_owner.clear();
            }
            if (command->access == Access::Read) app.message = result.substr(0, 160);
            m_executing = false;
            Synchronize(app);
            if (command->access != Access::Read) ++m_revision;
            Record(id, palette ? "palette" : "native", true);
            return true;
        }
        catch (const std::exception& e)
        {
            m_executing = false;
            app.message = e.what();
            Record(id, palette ? "palette" : "native", false);
            return false;
        }
    }

    auto CommandRegistry::Binding(Action action, UInt64 id) const -> const Command*
    {
        switch (action)
        {
        case Action::None: case Action::Count: return nullptr;
        case Action::LightControl: return Find(LightCommand(LightItem(id)));
        case Action::PostControl:
            return Find(PostItem(id) < PostItem::Exposure ? PostButtons[id].command : "scene.setPostProcessing");
        case Action::Field: case Action::Hue: case Action::Saturation: case Action::Opacity:
            return Find("scene.edit.preview");
        case Action::Surface: return Find("scene.landscape.paint");
        case Action::Select: if (id) return Find("scene.select"); break;
        case Action::Mode: return Find(id == 2 ? "tools.scale" : id == 1 ? "tools.rotate" : "tools.move");
        case Action::Arrange: return Find(id == 2 ? "window.rendering" : id == 1 ? "window.terrain" : "window.reset");
        default: break;
        }
        const auto exact = std::ranges::find_if(m_commands, [&](const Command& c) {
            return c.action == action && c.actionValue == id && c.parameters.empty();
        });
        if (exact != m_commands.end()) return &*exact;
        const auto it = std::ranges::find(m_commands, action, &Command::action);
        return it == m_commands.end() ? nullptr : &*it;
    }

    void CommandRegistry::Invoke(Controller& app, Action action, UInt64 id)
    {
        if (action == Action::None || ModalPreview(app)) return;
        const auto* binding = Binding(action, id);
        if (!binding) throw std::logic_error("Unregistered editor action");
        app.m_commandFailed = false;
        // The native gesture handlers own pointer capture. Parameterless menu
        // items and shortcuts can call the registered operation directly.
        if (binding->parameters.empty() && binding->actionValue == id && binding->action == action && action != Action::Step)
        {
            static const auto empty = Json::Parse("{}");
            try { binding->run(app, *empty->Root().TryObject()); }
            catch (const std::exception& e) { app.m_commandFailed = true; app.message = e.what(); }
        }
        else if (action == Action::AdjustAsset)
        {
            try { app.AssetAction(action, id); }
            catch (const std::exception& e) { app.m_commandFailed = true; app.message = e.what(); }
        }
        else app.Execute(action, id);
        if (!m_executing)
        {
            Synchronize(app);
            ++m_revision;
            Record(binding->id, "native", !app.m_commandFailed);
        }
    }

    auto CommandRegistry::ModalPreview(const Controller& app) const -> bool
    {
        return !m_owner.empty() || (app.extensions.Count() == 1 && !m_leases.empty());
    }

    void CommandRegistry::Release(Controller& app, std::string_view client, bool expired)
    {
        const auto now = Clock::now();
        std::erase_if(m_leases,[&](const auto& entry) {
            const auto& [target, lease] = entry;
            if ((!client.empty() && lease.owner != client) || (expired && now < lease.deadline)) return false;
            if (auto* doc = app.extensions.Find(target)) doc->Cancel();
            ++m_revision;
            Record("document.cancel",lease.owner,true);
            app.message = "Remote document preview cancelled";
            return true;
        });
        if (m_owner.empty() || (!client.empty() && m_owner != client) || (expired && now < m_deadline)) return;
        app.Abort();
        ++m_revision;
        Record(m_cancel, m_owner, true);
        m_cancel.clear();
        m_commit.clear();
        m_owner.clear();
        m_diff.clear();
        app.message = "Remote preview cancelled";
    }

    void CommandRegistry::Disconnect(Controller& app, std::string_view client)
    {
        Release(app,client,false);
    }

    void CommandRegistry::AcceptPreview(Controller& app)
    {
        if (!ModalPreview(app)) return;
        if (m_owner.empty())
        {
            auto* doc = app.extensions.Find(m_leases.begin()->first);
            if (!doc) return;
            try { doc->Commit(); }
            catch (const std::exception& e) { app.message = e.what(); return; }
            m_leases.clear();
            ++m_revision;
            Record("document.commit","native",true);
            app.Reflow();
            return;
        }
        if (!app.Apply(app.m_scene->session.Commit())) return;
        app.Reflow();
        Synchronize(app);
        ++m_revision;
        Record(m_commit, "native", true);
        m_cancel.clear();
        m_commit.clear();
        m_owner.clear();
        m_diff.clear();
    }

    void CommandRegistry::Expire(Controller& app)
    {
        if (Previewing()) Release(app,{},true);
    }

    auto CommandRegistry::Dispatch(Controller& app, std::string_view request, Access grants, std::string_view client)
        -> std::string
    {
        Expire(app);
        Synchronize(app);
        auto envelope = [&](bool ok) {
            return std::format(R"({{"ok":{},"document":{},"revision":"{}",)", ok, Quote(m_document), m_revision);
        };
        auto fail = [&](std::string_view code, std::string_view what) {
            return envelope(false) + "\"error\":{\"code\":" + Quote(code) + ",\"message\":" + Quote(what.substr(0, 1024)) + "}}";
        };
        if (m_executing || client.empty()) return fail("busy", "Command context unavailable");
        if (request.size() > 65536) return fail("invalid", "Request exceeds 64 KiB");
        const auto parsed = Json::Parse(request);
        if (!parsed || !parsed->Root().TryObject()) return fail("invalid", "Expected one JSON request object");
        const auto root = *parsed->Root().TryObject();
        std::string_view name, requestId;
        try
        {
            for (const auto member : root)
            {
                const auto k = member.Key();
                if (k != "command" && k != "arguments" && k != "document" && k != "revision" && k != "requestId")
                    return fail("invalid", "Unexpected request field");
            }
            name = String(root, "command");
            const auto* command = Find(name);
            if (!command) return fail("unknown", "Unknown editor command");
            if (!command->remote || !Allowed(grants, command->access)) return fail("denied", "Command requires a separate host grant");
            const auto args = root.Find("arguments");
            if (!args || !args->TryObject()) return fail("invalid", "Expected arguments object");
            const bool write = command->access != Access::Read;
            if (write)
            {
                requestId = String(root, "requestId");
                if (requestId.size() > 96) return fail("invalid", "Request ID exceeds 96 bytes");
                for (const auto& entry : m_recent)
                    if (entry.client == client && entry.requestId == requestId)
                        return entry.request == request ? entry.response : fail("conflict", "Request ID already used");
                if (String(root, "document") != m_document || String(root, "revision") != std::to_string(m_revision))
                    return fail("conflict", "State changed. Inspect the document again.");
                if ((app.Document().Editing() || (app.extensions.Previewing() && command->documentType.empty())) && !Previewing())
                    return fail("unavailable", "Finish the local preview first");
                if (!m_owner.empty() && client != m_owner) return fail("busy", "Another client owns the preview");
                if (app.palette.Active()) return fail("busy", "The command palette is open");
                if (app.PointerCaptured() || app.context.host >= 0)
                    return fail("busy", "Finish the current pointer gesture or context menu first");
            }
            if (auto reason = Blocked(app, *command); !reason.empty()) return fail("unavailable", reason);
            Validate(*command, *args->TryObject());
            m_executing = true;
            std::string address;
            const auto result = name == "editor.commands" ? Catalog(app, grants, *args->TryObject()) :
                                Execute(app,*command,*args->TryObject(),client,{},&address);
            m_executing = false;
            if (write)
            {
                if (command->documentType.empty() && !command->previewCancel.empty())
                {
                    m_cancel = command->previewCancel;
                    m_commit = command->previewCommit;
                    m_owner = client;
                    m_diff = result;
                    m_deadline = Clock::now() + std::chrono::seconds(60);
                    app.message = "Remote preview    /    Enter to keep    Esc to cancel";
                }
                else if (command->documentType.empty() && command->previewEnd) { m_owner.clear(); m_diff.clear(); m_cancel.clear(); m_commit.clear(); }
                Synchronize(app);
                ++m_revision;
                Record(name, client, true);
            }
            auto reply = envelope(true) + address + "\"result\":" + result + "}";
            // An extension may return formatted JSON. Keep one physical line per reply.
            std::ranges::replace(reply, '\n', ' ');
            std::ranges::replace(reply, '\r', ' ');
            if (reply.size() >= 1024 * 1024)
                reply = fail("limit", "Response exceeds 1 MiB. Use a smaller page.");
            if (write)
            {
                if (m_recent.size() == 64) m_recent.pop_front();
                m_recent.push_back({std::string(client), std::string(requestId), std::string(request), reply});
            }
            return reply;
        }
        catch (const RoutingError& error)
        {
            m_executing = false;
            if (!requestId.empty()) Record(name, client, false);
            return fail(error.code,error.what());
        }
        catch (const std::exception& error)
        {
            m_executing = false;
            Synchronize(app);
            if (!requestId.empty() && name.size() <= 96) Record(name, client, false);
            return fail("invalid", error.what());
        }
    }
}
