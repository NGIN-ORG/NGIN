#include <NGIN/Editor/Extension.hpp>
#include <NGIN/Effects/Compiler.hpp>
#include <charconv>
#include <format>
#include <stdexcept>

namespace
{
    namespace SDK = NGIN::Editor::SDK;
    namespace Fx = NGIN::Effects;
    using Error = std::runtime_error;
    using SDK::Call;
    using SDK::Mode;
    using SDK::Parameter;
    using SDK::Value;
    using SDK::Writer;

    constexpr char Type[] = "fx.system";

    template <class Operation> bool Run(Writer out, Operation operation) noexcept
    {
        try
        {
            out.Set(operation().c_str());
            return true;
        }
        catch (const std::exception& e)
        {
            out.Set(e.what());
        }
        catch (...)
        {
            out.Set("Effects provider failure");
        }
        return false;
    }

    bool Check(const char* source, Writer out) noexcept
    {
        return Run(out, [&] {
            (void)Fx::ParseSource(source);
            return std::string("{}");
        });
    }

    bool Bake(const char* source, Writer out) noexcept
    {
        return Run(out, [&] { return Fx::Cook(Fx::ParseSource(source)); });
    }

    auto Arg(const Call& call, const char* key) -> std::string_view
    {
        if (const auto* raw = call.Arg(key)) return raw;
        throw Error(std::format("Missing {}", key));
    }

    template <class T = Fx::Id> auto Number(const Call& call, const char* key) -> T
    {
        const auto text = Arg(call, key);
        T result{};
        const auto last = text.data() + text.size();
        const auto [end, ec] = std::from_chars(text.data(), last, result);
        if (end != last || ec != std::errc{} || !std::isfinite(double(result)))
            throw Error(std::format("Invalid {} value", key));
        return result;
    }

    template <class T> auto Find(std::vector<T>& list, Fx::Id id) -> T&
    {
        const auto i = std::ranges::find(list, id, &T::id);
        if (i == list.end()) throw Error(std::format("No matching ID {}", id));
        return *i;
    }

    auto Snapshot(const Fx::Program& program, Fx::Id tick) -> std::string
    {
        if (tick > program.duration) throw Error("Tick exceeds duration");
        Fx::Instance instance(program);
        instance.Seek(tick);
        std::string result = std::format(R"({{"tick":{},"emitters":[)", tick);
        const auto& state = instance.State();
        for (std::size_t i = 0; i < state.emitters.size(); ++i)
        {
            if (i) result += ',';
            const auto& e = state.emitters[i];
            result += std::format(R"({{"id":"{}","alive":{},"requested":{},"rejected":{},"retired":{}}})",
                                  program.emitters[i].id, e.particles.size(), e.requested, e.rejected, e.retired);
        }
        return result + "]}";
    }

    // A copy owns its module and output identities. Reusable parameters and
    // curves retain their shared links. Reject exhaustions before wrapping.
    void Duplicate(Fx::Program& p, Fx::Emitter e, Fx::Id tick)
    {
        Fx::Id last{};
        const auto reserve = [&](auto& v) { last = std::max(last, v.id); };
        for (const auto& a : p.parameters) reserve(a);
        for (const auto& c : p.curves) reserve(c);
        for (const auto& old : p.emitters)
        {
            reserve(old);
            for (const auto& m : old.update) reserve(m);
            for (const auto& o : old.outputs) reserve(o);
        }
        if (std::uint64_t(last) + 1 + e.update.size() + e.outputs.size() > UINT32_MAX) throw Error("No available IDs");
        e.id = ++last;
        e.name = std::format("Copy {}", e.id);
        for (auto& m : e.update) m.id = ++last;
        for (auto& o : e.outputs) o.id = ++last;
        e.startTick = tick;
        e.endTick = p.duration;
        p.emitters.push_back(std::move(e));
    }

    bool Execute(const Call& call, Writer out) noexcept
    {
        return Run(out, [&] {
            auto program = Fx::ParseSource(call.document);
            const std::string_view id = call.command;
            if (id == "fx.snapshot") return Snapshot(program, Number(call, "tick"));
            if (id == "fx.describe") return Fx::EncodeSource(program);
            if (id == "fx.parameter.preview")
            {
                auto& p = Find(program.parameters, Number(call, "parameter"));
                p.value.x = Number<float>(call, "x");
            }
            else if (id == "fx.curve.key.preview")
            {
                auto& keys = Find(program.curves, Number(call, "curve")).keys;
                auto& point = keys.at(Number(call, "index"));
                point = {Number<float>(call, "age"), Number<float>(call, "value")};
            }
            else
            {
                auto& e = Find(program.emitters, Number(call, "emitter"));
                if (id == "fx.emitter.rate.preview")
                    e.rate = Number(call, "perSecond");
                else if (id == "fx.emitter.preview")
                {
                    const auto field = Arg(call, "field");
                    if (field == "rate")
                        e.rate = Number(call, "value");
                    else if (field == "capacity")
                        e.capacity = Number(call, "value");
                    else if (field == "startTick")
                        e.startTick = Number(call, "value");
                    else if (field == "endTick")
                        e.endTick = Number(call, "value");
                    else if (field == "lifeTicks")
                        e.lifeTicks = Number(call, "value");
                    else if (field == "burst")
                        e.burst = Number(call, "value");
                    else if (field == "velocityY")
                        e.velocity.y = Number<float>(call, "value");
                    else if (field == "spreadX")
                        e.spread.x = Number<float>(call, "value");
                    else
                        throw Error("Unknown emitter field");
                }
                else if (id == "fx.output.preview")
                {
                    auto& o = Find(e.outputs, Number(call, "output"));
                    const auto field = Arg(call, "field");
                    if (field == "gain")
                        o.gain = Number<float>(call, "value");
                    else if (field == "size")
                        o.size = Number<float>(call, "value");
                    else if (field == "power")
                        o.power = Number<float>(call, "value");
                    else
                        throw Error("Unknown output field");
                }
                else if (id == "fx.output.bind.preview")
                    Find(e.outputs, Number(call, "output")).curve = Number(call, "curve");
                else if (id == "fx.module.move.preview")
                {
                    const auto index = Number(call, "index");
                    if (index >= e.update.size()) throw Error("Module index outside update stage");
                    const auto module = Find(e.update, Number(call, "module"));
                    std::erase_if(e.update, [&](const auto& m) { return m.id == module.id; });
                    e.update.insert(e.update.begin() + index, module);
                }
                else if (id == "fx.emitter.copy.preview")
                    Duplicate(program, e, Number(call, "startTick"));
                else
                    throw Error("Unsupported effect operation");
            }
            Fx::Validate(program);
            return Fx::EncodeSource(program);
        });
    }

    constexpr Parameter Emitter{"emitter", Value::Identifier, "Stable emitter ID"};
    constexpr Parameter Output{"output", Value::Identifier, "Stable output ID"};
    constexpr Parameter Curve{"curve", Value::Identifier, "Stable opacity curve ID"};
    constexpr Parameter Rate[]{Emitter, {"perSecond", Value::Integer, "Particles per second"}};
    constexpr Parameter Source[]{
        Emitter,
        {"field", Value::String,
         "rate, capacity, startTick, endTick, lifeTicks, burst, velocityY (m/s) or spreadX (m/s)"},
        {"value", Value::Number, "New value in the authored unit"}};
    constexpr Parameter Render[]{Emitter,
                                 Output,
                                 {"field", Value::String, "gain, size (m) or power"},
                                 {"value", Value::Number, "New output value"}};
    constexpr Parameter Bind[]{Emitter, Output, Curve};
    constexpr Parameter VectorX[]{{"parameter", Value::Identifier, "Stable system parameter ID"},
                                  {"x", Value::Number, "Scalar value or X velocity in m/s"}};
    constexpr Parameter Key[]{Curve,
                              {"index", Value::Integer, "Zero-based key index"},
                              {"age", Value::Number, "Normalized age"},
                              {"value", Value::Number, "Normalized opacity"}};
    constexpr Parameter Reorder[]{Emitter,
                                  {"module", Value::Identifier, "Stable update module ID"},
                                  {"index", Value::Integer, "New zero-based index in this emitter"}};
    constexpr Parameter Copy[]{Emitter, {"startTick", Value::Integer, "First active interval"}};
    constexpr Parameter Tick[]{{"tick", Value::Integer, "Completed simulation ticks"}};

    template <std::size_t N>
    constexpr auto Preview(const char* id, const char* label, const Parameter (&args)[N]) -> SDK::Command
    {
        return {id, label, Execute, Mode::Preview, args, N, Type};
    }

    constexpr SDK::Command Commands[]{
        {"fx.describe", "Inspect effect source and bindings", Execute, Mode::Read, nullptr, 0, Type},
        {"fx.snapshot", "Inspect particle counts", Execute, Mode::Read, Tick, 1, Type},
        Preview("fx.emitter.rate.preview", "Change spawn rate", Rate),
        Preview("fx.emitter.preview", "Edit emitter property", Source),
        Preview("fx.output.preview", "Edit particle output", Render),
        Preview("fx.output.bind.preview", "Bind an opacity curve", Bind),
        Preview("fx.curve.key.preview", "Move an opacity key", Key),
        Preview("fx.parameter.preview", "Set a system parameter", VectorX),
        Preview("fx.module.move.preview", "Reorder an update module", Reorder),
        Preview("fx.emitter.copy.preview", "Duplicate an emitter", Copy)};
    constexpr SDK::Codec Codecs[]{{Type, 2, Check, Bake}};
    constexpr SDK::Extension Domain{.id = "fx",
                                    .version = "1.0.0",
                                    .commands = Commands,
                                    .commandCount = std::size(Commands),
                                    .codecs = Codecs,
                                    .codecCount = 1};
} // namespace

NGIN_EDITOR_EXTENSION(Domain)
