#pragma once
#include "Effect.hpp"

namespace Embers
{
    [[nodiscard]] inline auto Parse(std::string_view text) -> Program { return Reader(text).Read(false); }

    [[nodiscard]] inline auto Source(const Program& p) -> std::string
    {
        p.Check();
        return std::format(R"({{"version":1,"emitter":"9","seed":{},"particlesPerSecond":{},"lifeTicks":{},)"
                           R"("wind":{},"lift":{},"spread":{},"x":{},"y":{},"peak":{},"modules":["spawn","update","sprites"]}})",
                           p.seed, p.rate, p.life, p.wind, p.lift, p.spread, p.x, p.y, p.peak);
    }

    [[nodiscard]] inline auto Cook(const Program& p) -> std::string
    {
        p.Check();
        return std::format(R"({{"format":"studio.embers","version":1,"stepHz":{},"capacity":{},"overflow":"drop-new",)"
                           R"("halfExtent":[{},{}],"seed":{},"rate":{},"lifeTicks":{},"wind":{},"lift":{},)"
                           R"("spread":{},"x":{},"y":{},"peak":{}}})",
                           Hz, Capacity, ExtentX, ExtentY, p.seed, p.rate, p.life, p.wind, p.lift, p.spread, p.x, p.y, p.peak);
    }
}
