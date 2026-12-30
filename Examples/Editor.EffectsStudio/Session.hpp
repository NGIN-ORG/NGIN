#pragma once

#include <NGIN/Effects/Compiler.hpp>
#include <NGIN/Effects/Runtime.hpp>
#include <NGIN/Editor/Extension.hpp>
#include <array>
#include <charconv>
#include <cstdlib>
#include <format>
#include <memory>
#include <set>
#include <utility>

namespace Flux
{
    namespace SDK = NGIN::Editor::SDK;
    namespace Fx = NGIN::Effects;
    using SDK::U32;

    struct Action
    {
        const char* id{};
        std::string arguments;
        bool Commit(const SDK::Frame& f) const
        {
            if (!id || !f.Invoke(id, arguments.c_str())) return false;
            if (f.Invoke("document.commit")) return true;
            f.Invoke("document.cancel");
            return false;
        }
    };

    // Occupancy in the actual preview and demand across a second run with
    // headroom are distinct. Never claim an exact fit if that run overflowed.
    struct Track
    {
        std::vector<U32> alive{0};
        std::vector<bool> lost{false};
        U32 demand{};
        std::uint64_t requested{}, rejected{};
        bool exact{true};
    };

    struct Clip
    {
        std::vector<Track> tracks;
        std::unique_ptr<Fx::Instance> player;
        std::string key;
        bool dirty{true};
        const Fx::Program* live{};

        void Prepare(const Fx::Program& program)
        {
            // No device or editor services enter the CPU simulation.
            if (player && &program == live && !dirty) return;
            std::uint64_t slots{};
            for (const auto& e : program.emitters) slots += e.capacity;
            if (slots * program.duration > 4'194'304)
                throw std::runtime_error("Preview limit reached. Reduce capacity or duration.");
            const auto code = Fx::Cook(program);
            live = &program;
            dirty = false;
            if (code == key) return;
            auto next = std::make_unique<Fx::Instance>(Fx::LoadProgram(code));
            std::vector<Track> result(program.emitters.size());
            bool pressure = false;
            for (U32 t = 1; t <= program.duration; ++t)
            {
                next->Step();
                for (std::size_t i = 0; i < result.size(); ++i)
                {
                    const auto& state = next->State().emitters[i];
                    auto& row = result[i];
                    row.alive.push_back(U32(state.particles.size()));
                    row.lost.push_back(row.rejected != state.rejected);
                    row.demand = std::max(row.demand, row.alive.back());
                    row.requested = state.requested;
                    row.rejected = state.rejected;
                    pressure |= state.rejected != 0;
                    if (next->State().rejectedEvents) row.exact = false;
                }
            }
            if (pressure)
            {
                auto p = program;
                U32 room = std::min<U32>(Fx::MaxCapacity, 4'194'304 / p.duration) - U32(slots);
                for (std::size_t i = 0; i < result.size(); ++i)
                    if (result[i].rejected)
                    {
                        const U32 extra = U32(std::min<std::uint64_t>(room, result[i].rejected));
                        p.emitters[i].capacity += extra;
                        room -= extra;
                    }
                Fx::Instance counter(p);
                for (auto& row : result) row.demand = 0;
                for (U32 t = 1; t <= program.duration; ++t)
                {
                    counter.Step();
                    for (std::size_t i = 0; i < result.size(); ++i)
                    {
                        const auto& state = counter.State().emitters[i];
                        result[i].demand = std::max(result[i].demand, U32(state.particles.size()));
                        if (state.rejected || counter.State().rejectedEvents) result[i].exact = false;
                    }
                }
            }
            tracks = std::move(result);
            player = std::move(next);
            key = code;
        }

        auto At(U32 tick) -> const Fx::Frame&
        {
            auto now = player->State().tick;
            if (tick < now)
                player->Seek(tick);
            else
                for (; now < tick; ++now) player->Step();
            return player->State();
        }
    };

    enum class Mode
    {
        Stack,
        Graph,
        Budget
    };
    // Optional presentation preference for reviewing or capturing a specific tab.
    inline Mode StartupTab()
    {
#ifdef _WIN32
        char* value{};
        std::size_t count{};
        if (_dupenv_s(&value, &count, "NGIN_FLUX_TAB")) return Mode::Stack;
        std::unique_ptr<char, decltype(&std::free)> owned(value, &std::free);
#else
        auto* value = std::getenv("NGIN_FLUX_TAB");
#endif
        const std::string_view tab = value ? value : "";
        return tab == "graph" ? Mode::Graph : tab == "budget" ? Mode::Budget : Mode::Stack;
    }

    enum class Field
    {
        None,
        Rate,
        Start,
        Life,
        Burst,
        Velocity,
        Spread,
        Wind,
        Gain,
        Size,
        Power,
        Capacity,
        Key
    };

    struct Slider
    {
        Field field{};
        float x{}, y{}, width{}, min{}, max{}, step{}, height{};
        std::size_t index{};
        bool Inside(const SDK::Frame& f) const
        {
            return f.x >= x - 6 && f.x < x + width + 6 && f.y >= y - 8 && f.y < y + height + 8;
        }
    };

    struct Session
    {
        Fx::Program original, source, draft;
        std::string bytes;
        SDK::Id revision{};
        Fx::Id selected{}, solo{};
        U32 tick{112};
        double last{}, carry{};
        bool committed{}, play{}, loop{true}, overlap{}, bounds{}, compare{}, seek{};
        std::set<Fx::Id> hidden;
        Mode mode{StartupTab()};
        std::size_t output{}, first{}, keyIndex{1};
        Clip clip;
        Slider drag, focus;
        std::string entry, notice;
        std::vector<Slider> controls;
        std::set<std::string> mounted;

        void Cancel()
        {
            if (drag.field != Field::None) clip.dirty = true;
            drag = {};
            entry.clear();
            seek = false;
        }

        void Sync(const SDK::Frame& f)
        {
            if (f.document && (bytes != f.document || revision != f.revision))
            {
                auto next = Fx::ParseSource(f.document);
                if (bytes.empty()) original = next;
                source = std::move(next);
                clip.dirty = true;
                if (drag.field != Field::None || !entry.empty()) notice = "New revision. Gesture cancelled.";
                Cancel();
                if (!committed) focus = {};
                committed = false;
                bytes = f.document;
                revision = f.revision;
                tick = std::min(tick, source.duration);
            }
            if (f.seconds > last && play)
            {
                const auto elapsed = (f.seconds - last) * Fx::Hz + carry;
                carry = elapsed - std::floor(elapsed);
                const auto tick64 = std::uint64_t(tick) + std::uint64_t(elapsed);
                if (tick64 > source.duration && !loop)
                {
                    tick = source.duration;
                    play = false;
                }
                else
                    tick = U32(tick64 > source.duration ? tick64 % source.duration : tick64);
            }
            last = f.seconds;
        }

        void Seek(int value)
        {
            play = false;
            carry = 0;
            tick = U32(std::clamp(value, 0, int(source.duration)));
        }
        void Toggle()
        {
            if (!play && tick == source.duration) tick = 0;
            play = !play;
        }
        void Select(Fx::Id id)
        {
            Cancel();
            selected = id;
            scroll = 0;
            output = 0;
            keyIndex = 1;
            focus = {};
            notice.clear();
        }
        auto Display() -> Fx::Program& { return compare ? original : drag.field == Field::None ? source : draft; }
        auto Index() -> std::size_t
        {
            auto& layers = Display().emitters;
            auto it = std::ranges::find(layers, selected, &Fx::Emitter::id);
            if (it == layers.end())
            {
                Select(layers.front().id);
                return 0;
            }
            return std::size_t(it - layers.begin());
        }
        auto Emitter() -> Fx::Emitter& { return Display().emitters[Index()]; }
        auto Output() -> Fx::Output&
        {
            auto& e = Emitter();
            if (output >= e.outputs.size()) output = 0;
            return e.outputs[output];
        }
        auto Curve() -> Fx::Curve&
        {
            const auto id = Output().curve;
            return *std::ranges::find(Display().curves, id, &Fx::Curve::id);
        }
        auto Visible(Fx::Id id) const -> bool { return solo ? solo == id : !hidden.contains(id); }
        auto Visibility() -> std::vector<bool>
        {
            std::vector<bool> visible;
            for (const auto& e : Display().emitters) visible.push_back(Visible(e.id));
            return visible;
        }
        auto Wind() -> Fx::Parameter*
        {
            auto& parameters = Display().parameters;
            for (auto m : Emitter().update)
                if (m.op == Fx::Op::Drag && m.parameter)
                    return &*std::ranges::find(parameters, m.parameter, &Fx::Parameter::id);
            return nullptr;
        }

        float scroll{}, maxScroll{};

        float Value(Field field)
        {
            auto& e = Emitter();
            switch (field)
            {
            case Field::Rate:
                return float(e.rate);
            case Field::Start:
                return float(e.startTick);
            case Field::Life:
                return float(e.lifeTicks);
            case Field::Burst:
                return float(e.burst);
            case Field::Velocity:
                return e.velocity.y;
            case Field::Spread:
                return e.spread.x;
            case Field::Capacity:
                return float(e.capacity);
            case Field::Gain:
                return Output().gain;
            case Field::Power:
                return Output().power;
            case Field::Size:
                return Output().size;
            case Field::Wind:
                return Wind() ? Wind()->value.x : 0;
            case Field::Key:
                return Curve().keys.at(keyIndex).age;
            default:
                return 0;
            }
        }

        void Begin(Slider control)
        {
            clip.dirty = true;
            draft = source;
            entry.clear();
            notice.clear();
            drag = focus = control;
        }
        void Change(float v)
        {
            clip.dirty = true;
            auto& e = Emitter();
            switch (drag.field)
            {
            case Field::Rate:
                e.rate = U32(v);
                break;
            case Field::Start:
                e.startTick = U32(v);
                break;
            case Field::Life:
                e.lifeTicks = U32(v);
                break;
            case Field::Burst:
                e.burst = U32(v);
                break;
            case Field::Capacity:
                e.capacity = U32(v);
                break;
            case Field::Velocity:
                e.velocity.y = v;
                break;
            case Field::Spread:
                e.spread.x = v;
                break;
            case Field::Wind:
                if (auto* p = Wind()) p->value.x = v;
                break;
            case Field::Gain:
                Output().gain = v;
                break;
            case Field::Power:
                Output().power = v;
                break;
            case Field::Size:
                Output().size = v;
                break;
            case Field::Key: {
                auto& keys = Curve().keys;
                if (keyIndex > 0 && keyIndex + 1 < keys.size())
                {
                    const auto lo = std::nextafter(keys[keyIndex - 1].age, 1.f);
                    const auto hi = std::nextafter(keys[keyIndex + 1].age, 0.f);
                    keys[keyIndex].age = std::clamp(v, lo, hi);
                }
                break;
            }
            default:
                break;
            }
        }

        void Move(const SDK::Frame& f)
        {
            if (drag.field == Field::None) return;
            const auto norm = std::clamp((f.x - drag.x) / drag.width, 0.f, 1.f);
            Change(std::clamp(std::round(std::lerp(drag.min, drag.max, norm) / drag.step) * drag.step, drag.min,
                              drag.max));
            if (drag.field == Field::Key && drag.height > 0)
                Curve().keys.at(keyIndex).value = std::clamp(1 - (f.y - drag.y) / drag.height, 0.f, 1.f);
        }

        Action Edit()
        {
            const auto field = drag.field;
            const auto value = Value(field);
            if (field == Field::Key)
            {
                auto& curve = Curve();
                const auto point = curve.keys.at(keyIndex);
                return {"fx.curve.key.preview", std::format(R"({{"curve":"{}","index":{},"age":{},"value":{}}})",
                                                            curve.id, keyIndex, point.age, point.value)};
            }
            if (field == Field::Wind)
                return {"fx.parameter.preview", std::format(R"({{"parameter":"{}","x":{}}})", Wind()->id, value)};
            if (field == Field::Rate)
                return {"fx.emitter.rate.preview",
                        std::format(R"({{"emitter":"{}","perSecond":{}}})", selected, U32(value))};
            if (field == Field::Gain || field == Field::Size || field == Field::Power)
                return {"fx.output.preview", std::format(R"({{"emitter":"{}","output":"{}","field":"{}","value":{}}})",
                                                         selected, Output().id,
                                                         field == Field::Gain   ? "gain"
                                                         : field == Field::Size ? "size"
                                                                                : "power",
                                                         value)};
            const auto name = field == Field::Life       ? "lifeTicks"
                              : field == Field::Start    ? "startTick"
                              : field == Field::Velocity ? "velocityY"
                              : field == Field::Spread   ? "spreadX"
                              : field == Field::Burst    ? "burst"
                                                         : "capacity";
            return {"fx.emitter.preview",
                    std::format(R"({{"emitter":"{}","field":"{}","value":{}}})", selected, name, value)};
        }

        void Apply(const SDK::Frame& f, Action action)
        {
            if (compare) return;
            Cancel();
            committed = action.Commit(f);
            notice = committed ? "" : "Edit rejected. Check diagnostics.";
        }

        void Commit(const SDK::Frame& f)
        {
            if (compare || drag.field == Field::None) return;
            try
            {
                if (Fx::EncodeSource(source) == Fx::EncodeSource(draft))
                {
                    Cancel();
                    return;
                }
                Apply(f, Edit());
            }
            catch (const std::exception& e)
            {
                Cancel();
                notice = e.what();
            }
        }

        void Set(const SDK::Frame& f, Slider control, float value)
        {
            if (compare || !std::isfinite(value)) return;
            Begin(control);
            Change(std::clamp(value, control.min, control.max));
            Commit(f);
        }
    };
} // namespace Flux
