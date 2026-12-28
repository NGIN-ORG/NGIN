#include "CommandHost.hpp"
#include "Controller.hpp"
#include <array>
#include <algorithm>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace NGIN::Editor
{
    namespace
    {
        constexpr UIntSize Limit = 65536;
        struct Request
        {
            std::string line;

            auto Append(char ch) -> bool
            {
                if (ch == '\n') return true;
                if (line.size() <= Limit) line += ch;
                return false;
            }
        };
    }

    struct CommandHost::Impl
    {
        Controller& app;
        Access grants;
#ifdef _WIN32
        struct Peer
        {
            HANDLE pipe{INVALID_HANDLE_VALUE};
            std::string id, output;
            Request input;
            UIntSize sent{};
            ~Peer() { if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe); }
        };
        std::array<Peer,4> peers;
        UInt64 next{};
        // A named lease has no file-system artifacts. An atomic scene save replaces
        // the file so a lock on the original file handle would not protect the new one.
        struct Lease
        {
            std::vector<HANDLE> handles;
            ~Lease() { for (auto handle : handles) CloseHandle(handle); }
        } writers;
#endif
        Impl(Controller& editor, const CommandOptions& options) : app(editor), grants(options.grants)
        {
            app.commands.windowed = !options.stdio;
#ifdef _WIN32
            if (!options.stdio || (unsigned(grants) & unsigned(Access::Save)))
            {
                std::vector<std::wstring> paths;
                for (const auto& source : app.sources)
                {
                    auto path = std::filesystem::canonical(source.files.scene).wstring();
                    CharLowerBuffW(path.data(), DWORD(path.size()));
                    if (std::ranges::find(paths,path) != paths.end()) continue;
                    paths.push_back(path);
                    const auto name = L"Local\\NGIN.Editor.writer." + std::to_wstring(std::hash<std::wstring>{}(path));
                    const auto handle = CreateMutexW(nullptr, FALSE, name.c_str());
                    const bool taken = GetLastError() == ERROR_ALREADY_EXISTS;
                    if (handle) writers.handles.push_back(handle);
                    if (!handle || taken) throw std::runtime_error("Scene already has an editor writer. Attach to it or use a copy.");
                }
            }
#endif
            if (options.pipe.empty()) return;
#ifdef _WIN32
            if (options.pipe.size() != 32 || options.pipe.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
                throw std::runtime_error("Pair using a random 32-digit hexadecimal session ID");
            const auto name = R"(\\.\pipe\ngin-editor-)" + options.pipe;
            app.commands.paired = true;
            app.commands.writable = options.grants != Access::Read;
            for (auto& peer : peers)
            {
                const auto first = &peer == peers.data() ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0;
                peer.pipe = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX | first,
                    PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
                    DWORD(peers.size()), 65536, 65536, 0, nullptr);
                if (peer.pipe == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot create local editor channel");
            }
#else
            throw std::runtime_error("Live pairing requires Windows");
#endif
        }

        auto Dispatch(Request& request, std::string_view client) -> std::string
        {
            auto out = app.commands.Dispatch(app, request.line, grants, client);
            request.line.clear();
            return out + '\n';
        }
#ifdef _WIN32
        void Close(Peer& peer)
        {
            if (!peer.id.empty()) app.commands.Disconnect(app, peer.id);
            DisconnectNamedPipe(peer.pipe);
            peer.id.clear();
            peer.output.clear();
            peer.sent = 0;
            peer.input = {};
        }

        auto Poll(Peer& peer) -> bool
        {
            if (peer.pipe == INVALID_HANDLE_VALUE) return false;
            if (!app.commands.paired)
            {
                Close(peer);
                CloseHandle(peer.pipe);
                peer.pipe = INVALID_HANDLE_VALUE;
                return true;
            }
            if (peer.id.empty())
            {
                if (!ConnectNamedPipe(peer.pipe, nullptr))
                {
                    const auto error = GetLastError();
                    if (error == ERROR_PIPE_LISTENING) return false;
                    if (error != ERROR_PIPE_CONNECTED) { Close(peer); return false; }
                }
                peer.id = "peer-" + std::to_string(++next);
            }
            // One in-flight request per client. Never block presentation on a slow client.
            if (!peer.output.empty())
            {
                DWORD written{};
                const auto remaining = peer.output.size() - peer.sent;
                if (!WriteFile(peer.pipe, peer.output.data() + peer.sent, DWORD(std::min<UIntSize>(remaining, 32768)), &written, nullptr))
                {
                    Close(peer);
                    return true;
                }
                peer.sent += written;
                if (peer.sent == peer.output.size()) { peer.output.clear(); peer.sent = 0; }
                return false;
            }
            std::array<char, 8192> bytes;
            DWORD n{};
            if (!ReadFile(peer.pipe, bytes.data(), DWORD(bytes.size()), &n, nullptr))
            {
                if (GetLastError() == ERROR_NO_DATA)
                {
                    DWORD waiting{};
                    if (PeekNamedPipe(peer.pipe, nullptr, 0, nullptr, &waiting, nullptr)) return false;
                }
                Close(peer);
                return true;
            }
            for (DWORD i = 0; i < n; ++i)
            {
                if (!peer.input.Append(bytes[i])) continue;
                if (i + 1 != n) { Close(peer); return true; }
                peer.output = Dispatch(peer.input, peer.id);
                return true;
            }
            return false;
        }
#endif
    };

    CommandHost::CommandHost(Controller& app, const CommandOptions& options) : m_impl(std::make_unique<Impl>(app,options)) {}
    CommandHost::~CommandHost() = default;

    auto CommandHost::Poll() -> bool
    {
        bool changed{};
#ifdef _WIN32
        for (auto& peer : m_impl->peers) changed |= m_impl->Poll(peer);
#endif
        return changed;
    }

    void CommandHost::Serve()
    {
        Request input;
        char c{};
        while (std::cin.get(c))
        {
            if (!input.Append(c)) continue;
            m_impl->app.jobs.Poll(m_impl->app.message);
            std::cout << m_impl->Dispatch(input, "stdio") << std::flush;
            if (!std::cout) break;
        }
        m_impl->app.commands.Disconnect(m_impl->app, "stdio");
    }
}
