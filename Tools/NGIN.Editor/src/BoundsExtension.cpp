#include "Controller.hpp"
#include <algorithm>
#include <format>

namespace NGIN::Editor
{
    // An example of a statically composed extension. It needs no menu, input
    // routing, MCP adapter code or additional dependencies in the player.
    void RegisterBoundsExtension(CommandRegistry& registry)
    {
        if (!registry.Add({.id="example.bounds", .label="Measure scene bounds",
            .description="World-space bounds of rendered object origins in metres",
            .run=[](Controller& app,const Arguments&) {
                const auto& objects = app.Snapshot().objects;
                if (!objects.Size()) return std::string(R"({"count":0,"min":null,"max":null})");
                double low[3]{}, high[3]{};
                for (UIntSize i = 0; i < objects.Size(); ++i)
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        const auto v = objects[i].current(axis,3);
                        low[axis] = i ? std::min(low[axis],v) : v;
                        high[axis] = i ? std::max(high[axis],v) : v;
                    }
                return std::format(R"({{"count":{},"min":[{},{},{}],"max":[{},{},{}]}})",
                    objects.Size(),low[0],low[1],low[2],high[0],high[1],high[2]);
            }})) throw std::logic_error("Cannot register bounds extension");
    }
}
