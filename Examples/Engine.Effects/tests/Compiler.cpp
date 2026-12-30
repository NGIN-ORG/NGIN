#include <NGIN/Effects/Compiler.hpp>
#include "../Read.hpp"
#include <iostream>

namespace
{
    using namespace NGIN::Effects;

    void Check(bool ok, const char* message)
    {
        if (!ok) throw std::logic_error(message);
    }

    template<class Test>
    void Reject(Test test)
    {
        try { test(); }
        catch (const std::runtime_error&) { return; }
        throw std::logic_error("Invalid effect accepted");
    }

    void RoundTrip(std::string_view text)
    {
        const auto p = ParseSource(text);
        const auto source = EncodeSource(p);
        const auto bytes = Cook(p);
        Check(Cook(ParseSource(source)) == bytes, "Changed after compacting source");
        Check(EncodeSource(LoadProgram(bytes)) == source, "Changed after loading program");
        Check(Cook(LoadProgram(bytes)) == bytes, "Cook not deterministic");
        Reject([&] { (void)LoadProgram(text); });
        Reject([&] { (void)LoadProgram(bytes.substr(0, bytes.size() - 3)); });
        Reject([&] { (void)LoadProgram(bytes + "x"); });
        auto damaged = bytes;
        damaged[damaged.size() - 4] ^= 1;
        Reject([&] { (void)LoadProgram(damaged); });
        for (auto bad : {"-.", "03", "1.e2", "NaN", "1e9999", "2 "})
        {
            auto broken = source;
            broken.replace(broken.find("\"gain\":") + 7, 1, bad);
            Reject([&] { (void)ParseSource(broken); });
        }
        Reject([&] { (void)ParseSource("{\"version\":2," + source.substr(1)); });
        Reject([&] { (void)ParseSource("{\"unused\":2," + source.substr(1)); });
        Reject([&] { (void)ParseSource(source + "false"); });
        Reject([&] { (void)ParseSource(std::string(MaxBytes + 1, ' ')); });
    }

    void Bindings(const Program& p)
    {
        const auto mutate = [&](auto edit) {
            auto changed = p;
            edit(changed);
            Reject([&] { (void)Cook(changed); });
        };
        mutate([](auto& v) { v.parameters[0].unit = Unit::Scalar; });
        mutate([](auto& v) { v.emitters[0].id = v.curves[0].id; });
        mutate([](auto& v) { v.emitters[0].capacity = MaxCapacity; });
        mutate([](auto& v) { v.emitters[0].outputs[0].curve = 9999; });
        mutate([](auto& v) { v.curves[0].keys[1].age = 1; });
        mutate([](auto& v) { v.emitters[0].update[1].parameter = 9999; });
        mutate([](auto& v) { v.emitters[0].outputs[0].power = INFINITY; });
        mutate([](auto& v) { v.emitters[0].onContact = v.emitters[0].id; v.emitters[0].burst = 1; });
        mutate([](auto& v) { v.emitters[0].onContact = v.emitters[1].id; v.emitters[1].burst = 4097; });
        mutate([](auto& v) { std::reverse(v.emitters[0].update.begin(), v.emitters[0].update.end()); });
        auto changed = p;
        std::swap(changed.emitters[0].update[0], changed.emitters[0].update[1]);
        Check(Cook(changed) != Cook(p), "Lost module order");
    }
}

int main(int argc, char** argv)
{
    try
    {
        if (argc != 6) throw std::runtime_error("Need all five fixtures, weld first");
        for (int i = 1; i < argc; ++i) RoundTrip(Read(argv[i]));
        Bindings(ParseSource(Read(argv[1])));
        return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
