#include <NGIN/Editor/Extension.hpp>
#include <cassert>
#include <string>

using namespace NGIN::Editor::SDK;
extern "C" const Extension* NGIN_QueryEditorExtension(U32, U32) noexcept;

namespace
{
    std::string command, body, result = "{}", graph = R"({"nodes":[],"outputs":{}})";
    int calls{};
}

int main()
{
    const auto* ext = NGIN_QueryEditorExtension(Version, Build);
    assert(ext && ext->viewCount == 1 && !NGIN_QueryEditorExtension(0, Build));
    const auto send = ext->views[0].send;
    Frame f{.width = 228, .height = 300, .x = 84, .y = 74, .instance = "sample", .mesh = 102};
    f.rect = [](void*, float, float, float, float, U32) {};
    f.line = f.rect;
    f.text = [](void*, float, float, const char*, U32) {};
    f.read = [](void*, const char*, const char*) { return result.c_str(); };
    f.field = [](void*, const char* key) -> const char* {
        const std::string_view path(key);
        if (path == "/parameters/roughness") return "0.72";
        if (path == "/graph") return graph.c_str();
        if (path == "/graph/outputs") return "{}";
        if (path == "/graph/nodes") return graph.contains("foreign") ? "[{}]" : "[]";
        if (path.starts_with("/parameters/")) return "0";
        if (path == "/overrides/roughness") return "0.4";
        return nullptr;
    };
    f.invoke = [](void*, const char* id, const char* text) {
        command = id;
        body = text;
        ++calls;
        return true;
    };
    auto event = [&](Event e) { f.event = e; return send(f); };
    assert(event(Event::Paint) && event(Event::Down) && event(Event::Move));
    assert(calls == 0 && event(Event::Up) && calls == 1);
    assert(command == "material.set" && body == R"({"mesh":"102","values":{"roughness":0.35}})");
    assert(event(Event::Down) && event(Event::Cancel) && !event(Event::Up) && calls == 1);
    assert(event(Event::Down));
    result = R"({"revision":2})";
    assert(event(Event::Up) && calls == 1);
    f.y = 48;
    f.x = 195;
    assert(event(Event::Down) && command == "material.reset" && body == R"({"mesh":"102","field":"roughness"})");
    f.y = 170;
    assert(event(Event::Down) && command == "material.graph" && body.contains(R"("op":"invert")"));
    graph = R"({"nodes":[{"id":"foreign"}],"outputs":{}})";
    assert(event(Event::Down) && command == "assets.graph");
}
