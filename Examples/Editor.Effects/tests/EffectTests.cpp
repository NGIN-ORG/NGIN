#include "../Recipe.hpp"
#include "../Studio.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <span>

namespace SDK = NGIN::Editor::SDK;
extern "C" const SDK::Extension* NGIN_QueryEditorExtension(SDK::U32, SDK::U32) noexcept;
namespace
{
    using namespace Embers;
    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    template<class Operation>
    void Reject(Operation operation)
    {
        try { operation(); }
        catch (const std::runtime_error&) { return; }
        throw std::runtime_error("Expected rejection");
    }

    auto Run(const SDK::Extension& domain, const char* name, const std::string& source,
             std::map<std::string, std::string, std::less<>> args) -> std::string
    {
        for (const auto& cmd : std::span(domain.commands, domain.commandCount))
        {
            if (std::string_view(cmd.id) != name) continue;
            SDK::Call call{.command = name, .document = source.c_str(), .context = &args,
                .argument = [](void* p, const char* key) -> const char* {
                    const auto& input = *static_cast<decltype(args)*>(p);
                    const auto i = input.find(key);
                    return i == input.end() ? nullptr : i->second.c_str();
                }};
            std::string out;
            SDK::Writer writer{&out, [](void* p, const char* s) { *static_cast<std::string*>(p) = s; }};
            if (!cmd.run(call, writer)) throw std::runtime_error(out);
            return out;
        }
        throw std::runtime_error("Missing command");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 2, "Expected effect fixture");
    std::ifstream input(argv[1]);
    const std::string source(std::istreambuf_iterator<char>{input}, {});
    const auto* domain = NGIN_QueryEditorExtension(SDK::Version, SDK::Build);
    Check(domain && !NGIN_QueryEditorExtension(SDK::Version + 1, SDK::Build), "Version negotiation");
    std::string baked;
    SDK::Writer writer{&baked, [](void* p, const char* s) { *static_cast<std::string*>(p) = s; }};
    const auto& codec = domain->codecs[0];
    Check(codec.validate(source.c_str(), writer) && codec.cook(source.c_str(), writer), "Codec rejected fixture");
    const auto p = Load(baked);
    Check(p == Parse(source) && Cook(p) == baked, "Offline and plugin cooks disagree");
    Check(Run(*domain, "studio.effect.program", source, {}) == baked, "Preview program differs");
    for (const auto& [tick, digest] : {std::pair{0, "f7bc597e8674eb72"}, {60, "63816b3f91765625"}, {240, "8a7831d57262d707"}})
    {
        const auto snapshot = Run(*domain, "studio.effect.snapshot", source, {{"tick", std::to_string(tick)}});
        Check(snapshot == Replay(p, tick).Snapshot() && snapshot.contains(digest), "Changed particle replay");
    }
    const auto draft = Run(*domain, "studio.effect.rate.preview", source, {{"emitter", "9"}, {"particlesPerSecond", "48"}});
    Check(Parse(draft).rate == 48 && Parse(source).rate == 30, "Rate did not create an isolated draft");
    Check(Replay(Parse(draft), 60).count == 48, "Rate change did not invalidate replay");
    for (auto invalid : {"-1", "121", "48.1"})
        Reject([&] { (void)Run(*domain, "studio.effect.rate.preview", source, {{"emitter","9"}, {"particlesPerSecond",invalid}}); });
    Reject([&] { (void)Run(*domain, "studio.effect.snapshot", source, {{"tick", "241"}}); });
    Reject([&] { (void)Load(source); });
    Reject([&] { (void)Parse(baked); });
    Reject([&] { (void)Parse(source + "false"); });
    Reject([&] { (void)Parse(std::string(R"({"seed":1,)") + source.substr(1)); });
    Reject([&] { (void)Parse(std::string(R"({"unknown":1,)") + source.substr(1)); });
    auto bad = source;
    bad.replace(bad.find("spawn"), 5, "burst");
    Check(!codec.validate(bad.c_str(), writer), "Unknown spawn operator was ignored");
    auto dense = p;
    dense.rate = 120;
    dense.life = 240;
    dense.wind = dense.lift = 0;
    dense.y = 0;
    const auto crowded = Replay(dense, 180);
    Check(crowded.count == Capacity && crowded.dropped == 360 - Capacity, "Overflow policy");
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << e.what() << '\n';
    return 1;
}
