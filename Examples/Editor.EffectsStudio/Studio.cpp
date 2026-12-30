#include "Timeline.hpp"
#include "Inspector.hpp"
#include <map>

namespace
{
    using namespace Flux;
    constexpr char Type[] = "fx.system";

    // Matching timeline and property tabs share one presentation state per
    // open generation. The host owns the source, drafts and edit history.
    std::map<std::string, Session, std::less<>> sessions;

    bool Keys(const SDK::Frame& f, Session& s)
    {
        if (f.key == 27)
        {
            s.Cancel();
            s.compare = false;
            return true;
        }
        if (f.key == ' ')
        {
            s.Toggle();
            return true;
        }
        if ((f.modifiers & 2) != 0) return false;
        if (f.key == 256 || f.key == 257)
        {
            const int d = (f.modifiers & 1 ? 10 : 1) * (f.key == 256 ? -1 : 1);
            s.Seek(int(s.tick) + d);
            return true;
        }
        if (s.compare) return false;
        if (f.key == 9 && !s.controls.empty())
        {
            auto i = std::ranges::find_if(s.controls, [&](const Slider& item) {
                return item.field == s.focus.field && item.height == s.focus.height;
            });
            if (i == s.controls.end() || ++i == s.controls.end()) i = s.controls.begin();
            s.Cancel();
            s.focus = *i;
            return true;
        }
        if (s.focus.field == Field::None) return false;
        if (f.key == 258 || f.key == 259)
        {
            const float d = (f.modifiers & 1 ? 10 : 1) * (f.key == 258 ? 1 : -1);
            s.Set(f, s.focus, s.Value(s.focus.field) + s.focus.step * d);
            return true;
        }
        if (f.key == 8)
        {
            if (!s.entry.empty()) s.entry.pop_back();
            return true;
        }
        if (f.key == 13 && !s.entry.empty())
        {
            float v;
            const auto begin = s.entry.data(), last = begin + s.entry.size();
            const auto [end, ec] = std::from_chars(begin, last, v);
            if (end != last || ec != std::errc{} || !(v >= s.focus.min && v <= s.focus.max) ||
                (s.focus.step == 1 && std::floor(v) != v))
            {
                s.notice = std::format("Enter {} to {}", s.focus.min, s.focus.max);
                s.entry.clear();
                return true;
            }
            s.Set(f, s.focus, v);
            return true;
        }
        if ((f.key >= '0' && f.key <= '9') || f.key == '-' || f.key == '.')
        {
            if (s.entry.size() < 9) s.entry += char(f.key);
            return true;
        }
        return false;
    }

    template <bool Properties> bool Send(const SDK::Frame& f) noexcept
    try
    {
        if (!f.target || !*f.target) return false;
        const std::string view = std::string(Properties ? "s:" : "t:") + (f.instance ? f.instance : "");
        if (f.event == SDK::Event::Close)
        {
            if (auto i = sessions.find(f.target); i != sessions.end())
            {
                i->second.Cancel();
                i->second.mounted.erase(view);
                if (i->second.mounted.empty()) sessions.erase(i);
            }
            return true;
        }
        auto& s = sessions[f.target];
        s.mounted.insert(view);
        if (f.event == SDK::Event::Cancel)
        {
            s.Cancel();
            return true;
        }
        s.Sync(f);
        s.Index();
        if (f.event == SDK::Event::Key) return Keys(f, s);
        if (f.event == SDK::Event::Paint)
        {
            try
            {
                s.clip.Prepare(s.Display());
            }
            catch (const std::exception& e)
            {
                s.clip = {};
                s.notice = e.what();
            }
        }
        else if (s.drag.field != Field::None && (f.event == SDK::Event::Move || f.event == SDK::Event::Up))
        {
            s.Move(f);
            if (f.event == SDK::Event::Up) s.Commit(f);
            return true;
        }
        if (f.event == SDK::Event::Down)
        {
            s.entry.clear();
            s.notice.clear();
        }
        if constexpr (Properties)
            return Inspector(f, s);
        else
            return Timeline(f, s);
    }
    catch (const std::exception& ex)
    {
        Canvas{f}.Text(12, 12, ex.what(), Error);
        return false;
    }
    catch (...)
    {
        return false;
    }

    bool Local(const SDK::Call& call, SDK::Writer out) noexcept
    try
    {
        const auto it = sessions.find(call.target ? call.target : "");
        if (it == sessions.end())
        {
            out.Set("Open the effects view for this document");
            return false;
        }
        auto& s = it->second;
        const std::string_view command = call.command;
        if (command == "flux.play")
            s.Toggle();
        else if (command == "flux.start")
            s.Seek(0);
        else if (command == "flux.seek")
        {
            if (!call.Arg("tick"))
            {
                out.Set("Missing tick");
                return false;
            }
            const std::string_view t = call.Arg("tick");
            U32 v{};
            const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), v);
            if (ec != std::errc{} || end != t.data() + t.size() || v > s.source.duration)
            {
                out.Set("Tick outside preview clip");
                return false;
            }
            s.Seek(int(v));
        }
        else
        {
            s.Cancel();
            s.focus = {};
            if (command == "flux.graph")
                s.mode = Mode::Graph;
            else if (command == "flux.budget")
                s.mode = Mode::Budget;
            else if (command == "flux.stack")
                s.mode = Mode::Stack;
            else
                return false;
        }
        out.Set(std::format(R"({{"tick":{},"playing":{}}})", s.tick, s.play).c_str());
        return true;
    }
    catch (...)
    {
        out.Set("Invalid view action");
        return false;
    }

    constexpr const char* Dependencies[]{"fx"};
    constexpr SDK::Parameter Tick[]{{"tick", SDK::Value::Integer, "Completed simulation ticks"}};
    constexpr SDK::Command Commands[]{
        {"flux.play", "Play or pause effect", Local, SDK::Mode::Local, nullptr, 0, Type},
        {"flux.start", "Rewind effect", Local, SDK::Mode::Local, nullptr, 0, Type},
        {"flux.seek", "Seek to tick", Local, SDK::Mode::Local, Tick, 1, Type},
        {"flux.graph", "Inspect opacity graph", Local, SDK::Mode::Local, nullptr, 0, Type},
        {"flux.budget", "Inspect particle budget", Local, SDK::Mode::Local, nullptr, 0, Type},
        {"flux.stack", "Inspect emitter stack", Local, SDK::Mode::Local, nullptr, 0, Type}};
    constexpr SDK::View Views[]{{"flux.timeline", "FX", Send<false>, SDK::Open | SDK::Continuous, Type},
                                {"flux.properties", "Edit", Send<true>, SDK::Open | SDK::Inspector, Type}};
    constexpr SDK::Placement Places[]{{"window/Effects", "flux.timeline.open", "Effect timeline"},
                                      {"window/Effects", "flux.properties.open", "Effect properties"},
                                      {"edit/Effects", "flux.play", "Play / Pause"},
                                      {"edit/Effects", "flux.start", "Rewind"},
                                      {"edit/Effects", "flux.graph", "Opacity graph"},
                                      {"edit/Effects", "flux.stack", "Emitter stack"},
                                      {"edit/Effects", "flux.budget", "Budget"}};
    constexpr SDK::Extension Plugin{.id = "flux",
                                    .version = "1.0.0",
                                    .dependencies = Dependencies,
                                    .dependencyCount = 1,
                                    .commands = Commands,
                                    .commandCount = std::size(Commands),
                                    .views = Views,
                                    .viewCount = std::size(Views),
                                    .placements = Places,
                                    .placementCount = std::size(Places),
                                    .stop = []() noexcept {
                                        sessions.clear();
                                        s_preview = {};
                                    }};
} // namespace
NGIN_EDITOR_EXTENSION(Plugin)
