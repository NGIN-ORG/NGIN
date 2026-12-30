#include "Controller.hpp"
#include "ExtensionDocument.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <map>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#endif

namespace NGIN::Editor
{
    namespace
    {
        using Error = std::runtime_error;
        using Clock = std::chrono::steady_clock;
        namespace Json = Serialization::JSON;

        struct Library
        {
#ifdef _WIN32
            HANDLE lock{INVALID_HANDLE_VALUE};
            HMODULE handle{};
            ~Library()
            {
                if (handle) FreeLibrary(handle);
                if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
            }

            auto Load(const ExtensionSource& source) -> const SDK::Extension*
            {
                namespace fs = std::filesystem;
                if (!source.file.is_absolute() || source.file.extension() != ".dll" ||
                    !fs::is_regular_file(source.file) || fs::is_symlink(source.file) ||
                    fs::canonical(source.file) != source.file.lexically_normal())
                    throw Error("Use a canonical absolute path to a trusted extension DLL");
                // Pin the approved file against writes and replacements through unload.
                lock = CreateFileW(source.file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                   OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
                if (lock == INVALID_HANDLE_VALUE) throw Error("Cannot lock extension binary");
                LARGE_INTEGER size{};
                if (!GetFileSizeEx(lock, &size) || size.QuadPart <= 0 || size.QuadPart > 128 * 1024 * 1024)
                    throw Error("Invalid extension binary size");
                std::vector<unsigned char> bytes(size.QuadPart);
                DWORD read{};
                unsigned char digest[32]{};
                if (!ReadFile(lock, bytes.data(), DWORD(bytes.size()), &read, nullptr) || read != bytes.size() ||
                    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, bytes.data(), read, digest, sizeof(digest)) < 0)
                    throw Error("Cannot verify extension");
                std::string hex;
                for (auto byte : digest) hex += std::format("{:02x}", byte);
                auto expected = source.digest;
                std::ranges::transform(expected, expected.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
                if (hex != expected) throw Error("Extension SHA256 mismatch. Review the build before enabling");
                handle = LoadLibraryExW(source.file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
                if (!handle) throw Error("Extension load failed. Check architecture and dependencies");
                auto query = reinterpret_cast<SDK::Query>(GetProcAddress(handle, "NGIN_QueryEditorExtension"));
                if (!query) throw Error("Missing editor SDK entry point");
                return query(SDK::Version, SDK::Build);
            }
#else
            auto Load(const ExtensionSource&) -> const SDK::Extension*
            {
                throw Error("Trusted editor DLLs require Windows");
            }
#endif
        };

        bool Valid(const char* id)
        {
            if (!id || !*id) return false;
            const std::string_view name(id);
            return name.size() <= 96 && name.front() != '.' && name.back() != '.' && !name.contains("..") &&
                name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == name.npos;
        }

        template<typename T>
        auto Entries(const T* data, unsigned count, unsigned limit = 512) -> std::span<const T>
        {
            if (count > limit || (count && !data)) throw Error("Invalid extension table");
            return {data, count};
        }

        auto Writer(std::string& output) -> SDK::Writer
        {
            return {&output, [](void* p, const char* text) {
                if (text) static_cast<std::string*>(p)->assign(text, std::min<std::size_t>(std::char_traits<char>::length(text), 131073));
            }};
        }

        struct Input
        {
            Controller& app;
            const SDK::Extension& owner;
            std::map<std::string, std::string, std::less<>> args;
        };

        auto Run(Controller& app, const SDK::Extension& owner, SDK::Command command, Arguments args) -> std::string
        {
            Input input{app, owner};
            for (const auto& member : args)
            {
                auto value = member.Value();
                auto& s = input.args[std::string(member.Key())];
                if (auto t = value.TryString()) s = *t;
                else if (auto b = value.TryBool()) s = *b ? "true" : "false";
                else if (auto u = value.TryUInt64()) s = std::to_string(*u);
                else if (auto i = value.TryInt64()) s = std::to_string(*i);
                else if (auto v = value.TryDouble()) s = std::format("{}", *v);
            }
            SDK::Call call{command.id, app.extensions.Content(), app.ExtensionMesh(), app.Document().Selected(), &input,
                [](void* p, const char* name) -> const char* {
                    const auto& values = static_cast<Input*>(p)->args;
                    auto it = values.find(name);
                    return it == values.end() ? nullptr : it->second.c_str();
                }, unsigned(app.Snapshot().objects.Size()),
                [](void* p, unsigned index, double* xyz) {
                    const auto& items = static_cast<Input*>(p)->app.Snapshot().objects;
                    if (!xyz || index >= items.Size()) return false;
                    for (int i = 0; i < 3; ++i) xyz[i] = items[index].current(i,3);
                    return true;
                },
                [](void* p, const char* name, unsigned version, unsigned size) {
                    auto& ctx = *static_cast<Input*>(p);
                    return ctx.app.extensions.Service(ctx.owner.id, name, version, size);
                }};
            std::string output;
            if (!command.run(call, Writer(output))) throw Error(output.empty() ? "Extension command failed" : output);
            if (output.size() > 131072) throw Error("Extension response exceeds 128 KiB");
            if (command.mode == SDK::Mode::Preview) return app.extensions.Preview(std::move(output));
            const auto result = Json::Parse(output);
            if (!result || !result->Root().TryObject()) throw Error("Expected an object from the extension");
            return output;
        }

        auto Sorted(std::span<const SDK::Extension* const> candidates) -> std::vector<const SDK::Extension*>
        {
            std::map<std::string, const SDK::Extension*> pending;
            for (auto* e : candidates)
            {
                if (!e || e->size != sizeof(SDK::Extension) || e->abi != SDK::Version || e->build != SDK::Build)
                    throw Error("Incompatible editor extension SDK or build");
                if (!Valid(e->id) || !e->version || !*e->version || !pending.emplace(e->id,e).second)
                    throw Error("Invalid or duplicate extension identity");
            }
            std::vector<const SDK::Extension*> sorted;
            while (!pending.empty())
            {
                auto found = std::ranges::find_if(pending, [&](const auto& item) {
                    const auto& e = *item.second;
                    for (auto* id : Entries(e.dependencies, e.dependencyCount, 64))
                    {
                        if (!Valid(id)) throw Error("Invalid extension dependency");
                        if (pending.contains(id)) return false;
                        if (!std::ranges::any_of(sorted, [&](auto* other) { return std::string_view(id) == other->id; }))
                            throw Error(item.first + " requires missing extension " + id);
                    }
                    return true;
                });
                if (found == pending.end()) throw Error("Extension dependency cycle involving " + pending.begin()->first);
                sorted.push_back(found->second);
                pending.erase(found);
            }
            return sorted;
        }
    }

    struct ExtensionHost::Data
    {
        std::vector<std::unique_ptr<Library>> libraries;
        std::vector<const SDK::Extension*> active;
        std::map<std::string, const SDK::Codec*, std::less<>> codecs;
        Controller* app{};
        ExtensionDocument document;
        Clock::time_point start{Clock::now()};
    };

    ExtensionHost::ExtensionHost() : m_data(std::make_unique<Data>()) {}
    ExtensionHost::~ExtensionHost() { Shutdown(); }

    void ExtensionHost::Shutdown()
    {
        auto& state = *m_data;
        m_views.clear();
        m_placements.clear();
        if (state.app) state.app->commands.Retire("@document");
        // Drop the draft and borrowed codec pointer before stopping its owner.
        // Committed, unsaved work keeps its recovery file on disk.
        state.document = {};
        state.codecs.clear();
        while (!state.active.empty())
        {
            auto* owner = state.active.back();
            state.app->commands.Retire(owner->id);
            if (owner->stop) owner->stop();
            state.active.pop_back();
        }
        state.app = nullptr;
        state.libraries.clear();
    }

    bool ExtensionHost::Has(std::string_view owner) const
    {
        return std::ranges::any_of(m_data->active, [owner](const auto* e) { return owner == e->id; });
    }

    auto ExtensionHost::Service(std::string_view owner, std::string_view id, unsigned version, unsigned size) const -> const void*
    {
        for (auto* consumer : m_data->active)
        {
            if (owner != consumer->id) continue;
            auto deps = Entries(consumer->dependencies, consumer->dependencyCount);
            for (auto* provider : m_data->active)
            {
                if (provider != consumer && std::ranges::find(deps, std::string_view(provider->id)) == deps.end()) continue;
                for (const auto& service : Entries(provider->services, provider->serviceCount))
                    if (service.id == id && service.version == version && service.size >= size) return service.table;
            }
        }
        return nullptr;
    }

    void ExtensionHost::Attach(Controller& app, std::span<const ExtensionSource> sources,
                               std::span<const SDK::Extension* const> linked, bool remote)
    {
        auto& state = *m_data;
        if (state.app || DocumentOpen()) throw Error("Restart to change the extension set");
        if (sources.size() + linked.size() > 64) throw Error("Too many extensions");
        // Retain pins only after the whole set has started. Failed loads and
        // dependency checks unwind the temporary libraries as well.
        std::vector<std::unique_ptr<Library>> libraries;
        std::vector<const SDK::Extension*> selected(linked.begin(), linked.end());
        for (const auto& source : sources)
        {
            auto& lib = libraries.emplace_back(std::make_unique<Library>());
            selected.push_back(lib->Load(source));
        }
        auto sorted = Sorted(selected);
        std::set<std::string> ids;
        std::vector<Command> pending;
        auto& doc = state.document;
        if (sorted.empty()) return;
        state.app = &app;
        try
        {
            auto add = [&](Command c, std::string owner) {
                c.owner = std::move(owner);
                c.remote = remote;
                if (app.commands.Exposed(c.id) || !ids.insert(c.id).second)
                    throw Error("Duplicate command " + c.id);
                pending.push_back(std::move(c));
            };
            for (auto* e : sorted)
            {
                auto check = [&](const char* id) {
                    if (!Valid(id) || !std::string_view(id).starts_with(std::string(e->id) + "."))
                        throw Error(std::string("Contribution outside owner namespace ") + e->id);
                };
                for (auto& service : Entries(e->services,e->serviceCount))
                {
                    check(service.id);
                    if (!service.table || !service.version || !service.size ||
                        !ids.insert(std::string("service/") + service.id).second)
                        throw Error("Invalid or duplicate service");
                }
                for (auto& codec : Entries(e->codecs,e->codecCount))
                {
                    check(codec.type);
                    if (!codec.validate || !codec.version || !state.codecs.emplace(codec.type,&codec).second)
                        throw Error("Invalid or duplicate document type");
                }
                for (auto c : Entries(e->commands,e->commandCount))
                {
                    check(c.id);
                    if (!c.label || !*c.label || !c.run || c.mode > SDK::Mode::Preview ||
                        (c.mode == SDK::Mode::Preview && !c.type) || (c.type && !state.codecs.contains(c.type)))
                        throw Error("Invalid command or missing document type");
                    Command cmd{.id=c.id, .label=c.label, .description=c.description ? c.description : c.label,
                        .access=c.mode == SDK::Mode::Read ? Access::Read :
                                c.mode == SDK::Mode::Preview ? Access::Edit : Access::Local,
                        .run=[e,c](Controller& host, const Arguments& args) { return Run(host,*e,c,args); }};
                    if (c.type) cmd.disabled = [c](const Controller& host) -> std::string {
                        return host.extensions.DocumentType() == c.type ? "" : "Open a matching document";
                    };
                    if (c.mode == SDK::Mode::Preview)
                    {
                        cmd.previewCancel = "document.cancel";
                        cmd.previewCommit = "document.commit";
                    }
                    for (auto& p : Entries(c.parameters, c.parameterCount, 32))
                    {
                        constexpr Kind kinds[]{Kind::String, Kind::Number, Kind::Integer, Kind::Boolean, Kind::Id};
                        if (!Valid(p.name) || !p.description || unsigned(p.kind) >= std::size(kinds))
                            throw Error("Invalid extension parameter");
                        cmd.parameters.push_back({p.name,kinds[unsigned(p.kind)],p.description,p.required});
                    }
                    add(std::move(cmd),e->id);
                }
                for (auto view : Entries(e->views,e->viewCount,64))
                {
                    check(view.id);
                    if (!view.title || !*view.title || !view.type || !view.send ||
                        !ids.insert(std::string("view/") + view.id).second) throw Error("Invalid or duplicate view");
                    m_views.push_back(view);
                    if (view.flags & SDK::Overlay) continue;
                    add({.id=std::string(view.id)+".open", .label=std::string("Open ")+view.title, .access=Access::Local,
                        .parameters={{"instance",Kind::String,"Persistent tab instance"},{"resource",Kind::String,"Persistent resource key"}},
                        .run=[view](Controller& host,const Arguments& args) {
                            auto key = [&](const char* name) {
                                auto v = args.Find(name);
                                return v ? *v->TryString() : std::string_view{};
                            };
                            host.ui.Show(host,view.id,key("instance"),key("resource"));
                            return std::string("{}");
                        }, .disabled=[view](const Controller& host) -> std::string {
                            if (!host.commands.windowed) return "Requires a window";
                            if (*view.type && std::string_view(view.type) != "mesh" && std::string_view(view.type) != "object" &&
                                host.extensions.DocumentType() != view.type) return "Open a matching document";
                            return {};
                        }}, e->id);
                }
                for (auto p : Entries(e->placements,e->placementCount))
                {
                    if (!p.surface || !*p.surface || !Valid(p.command) || !p.label || !*p.label)
                        throw Error("Invalid menu placement");
                    m_placements.push_back(p);
                }
            }

            if (!state.codecs.empty())
            {
                auto operation = [&](const char* id, const char* label, Access access, auto fn) {
                    add({.id=id,.label=label,.access=access,.run=[&doc,fn](Controller&, const Arguments&) {
                        return fn(doc);
                    },.disabled=[](const Controller& host) -> std::string {
                        return host.extensions.DocumentOpen() ? "" : "Open an extension document";
                    }}, "@document");
                };
                operation("document.state","Inspect custom document",Access::Read,[](auto& d) { return d.State(); });
                operation("document.cook","Cook document in memory",Access::Read,[](auto& d) { return d.Cook(); });
                operation("document.undo","Undo document edit",Access::Edit,[](auto& d) { d.Step(false); return d.State(); });
                operation("document.redo","Redo document edit",Access::Edit,[](auto& d) { d.Step(true); return d.State(); });
                operation("document.commit","Apply document draft",Access::Edit,[](auto& d) { d.Commit(); return d.State(); });
                operation("document.cancel","Cancel document draft",Access::Edit,[](auto& d) { d.Cancel(); return d.State(); });
                operation("document.save","Save document",Access::Save,[](auto& d) { d.Save(); return d.State(); });
                operation("document.recover","Recover document",Access::Edit,[](auto& d) { d.Recover(); return d.State(); });
                operation("document.discard","Discard document changes",Access::Destructive,[](auto& d) { d.Discard(); return d.State(); });
            }

            for (const auto& placement : m_placements)
                if (!ids.contains(placement.command) && !app.commands.Exposed(placement.command))
                    throw Error(std::string("Unresolved placement ") + placement.command);
            std::ranges::stable_sort(m_placements, {}, &SDK::Placement::order);
            for (auto* e : sorted)
            {
                std::string problem;
                state.active.push_back(e);
                if (e->start && !e->start(Writer(problem))) throw Error("Extension startup failed " + problem);
            }
            for (auto& c : pending)
                if (!app.commands.Add(std::move(c))) throw Error("Invalid extension command schema");
            for (auto* e : sorted)
                for (auto& command : Entries(e->commands,e->commandCount))
                    if (command.mode == SDK::Mode::Preview)
                        app.commands.Lifecycle(command.id,"document.commit","document.cancel");
            state.libraries = std::move(libraries);
        }
        catch (...)
        {
            Shutdown();
            throw;
        }
    }

    void ExtensionHost::Open(std::string_view type, const std::filesystem::path& file)
    {
        auto codec = m_data->codecs.find(type);
        if (codec == m_data->codecs.end()) throw Error("No matching document codec. Source preserved");
        m_data->document.Open(*codec->second, file);
    }
    bool ExtensionHost::DocumentOpen() const { return !DocumentType().empty(); }
    auto ExtensionHost::DocumentType() const -> std::string_view { return m_data->document.Type(); }
    bool ExtensionHost::CanStep(bool redo) const { return m_data->document.CanStep(redo); }
    bool ExtensionHost::Dirty() const { return m_data->document.Dirty(); }
    bool ExtensionHost::Previewing() const { return m_data->document.Previewing(); }
    void ExtensionHost::Cancel() { m_data->document.Cancel(); }
    void ExtensionHost::Commit() { m_data->document.Commit(); }
    void ExtensionHost::Save() { m_data->document.Save(); }
    void ExtensionHost::Discard() { m_data->document.Discard(); }
    auto ExtensionHost::Content() const -> const char* { return m_data->document.Content(); }
    auto ExtensionHost::Preview(std::string text) -> std::string { return m_data->document.Preview(std::move(text)); }

    bool ExtensionHost::Send(const Controller& app, const SDK::View& view, SDK::Frame& frame) const
    {
        return frame.event == SDK::Event::Paint && Send(const_cast<Controller&>(app),view,frame);
    }

    bool ExtensionHost::Send(Controller& app, const SDK::View& view, SDK::Frame& frame) const
    {
        if (!std::ranges::any_of(m_views,[&](const auto& v) { return v.id == view.id && v.send == view.send; })) return false;
        if (*view.type && std::string_view(view.type) != "mesh" && std::string_view(view.type) != "object" &&
            DocumentType() != view.type) return false;
        struct Context
        {
            Controller& app;
            bool writable;
            std::string result, value;
        } context{app,frame.event != SDK::Event::Paint && frame.event != SDK::Event::Close};
        frame.context = &context;
        const std::string source = Content();
        frame.document = source.c_str();
        frame.object = app.Document().Selected();
        frame.mesh = app.ExtensionMesh();
        frame.seconds = std::chrono::duration<double>(Clock::now()-m_data->start).count();
        frame.read = [](void* p, const char* id, const char* args) -> const char* {
            auto& ctx = *static_cast<Context*>(p);
            try { ctx.result = ctx.app.commands.Read(ctx.app,id,args); }
            catch (...) { ctx.result = "{}"; }
            return ctx.result.c_str();
        };
        frame.invoke = [](void* p, const char* id, const char* args) {
            auto& ctx = *static_cast<Context*>(p);
            return ctx.writable && ctx.app.commands.RunNative(ctx.app,id,args);
        };
        frame.field = [](void* p, const char* pointer) -> const char* {
            auto& ctx = *static_cast<Context*>(p);
            auto parsed = Json::Parse(ctx.result);
            if (!parsed || !pointer) return nullptr;
            auto current = parsed->Root();
            std::string_view path(pointer);
            while (!path.empty())
            {
                if (path.front() != '/') return nullptr;
                path.remove_prefix(1);
                const auto key = path.substr(0,path.find('/'));
                path.remove_prefix(key.size());
                if (auto obj = current.TryObject())
                {
                    auto value = obj->Find(key);
                    if (!value) return nullptr;
                    current = *value;
                }
                else if (auto array = current.TryArray())
                {
                    std::size_t index{};
                    auto [end,ec] = std::from_chars(key.data(),key.data()+key.size(),index);
                    if (ec != std::errc{} || end != key.data()+key.size() || index >= array->Size()) return nullptr;
                    current = (*array)[index];
                }
                else return nullptr;
            }
            const auto span = current.Span();
            if (span.end > ctx.result.size() || span.begin > span.end) return nullptr;
            ctx.value.assign(ctx.result,span.begin,span.Length());
            return ctx.value.c_str();
        };
        return view.send(frame);
    }
}
