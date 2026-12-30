#include <NGIN/Editor/Extension.hpp>
#include <algorithm>
#include <format>

namespace
{
    using namespace NGIN::Editor::SDK;

    bool Measure(const Call& call, Writer output) noexcept
    {
        try
        {
            if (!call.count)
            {
                output.Set(R"({"count":0,"min":null,"max":null})");
                return true;
            }
            double lo[3]{}, hi[3]{};
            for (unsigned i = 0; i < call.count; ++i)
            {
                double position[3];
                if (!call.origin(call.context, i, position)) return false;
                for (int axis = 0; axis < 3; ++axis)
                {
                    if (!i) lo[axis] = hi[axis] = position[axis];
                    lo[axis] = std::min(lo[axis], position[axis]);
                    hi[axis] = std::max(hi[axis], position[axis]);
                }
            }
            output.Set(std::format(R"({{"count":{},"min":[{},{},{}],"max":[{},{},{}]}})",
                call.count, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]).c_str());
            return true;
        }
        catch (...) { return false; }
    }

    constexpr Command Commands[]{{"survey.bounds","Survey scene bounds",Measure,Mode::Read}};
    constexpr Placement Items[]{
        {"edit/Survey","survey.bounds","Measure origins","Ctrl+Alt+M","Measure visible object origins in metres"},
        {"context/viewport","survey.bounds","Measure origins"},
        {"toolbar","survey.bounds","Survey",nullptr,"Measure scene bounds"}};
    constexpr Extension Survey{.id="survey", .version="1.0.0", .commands=Commands,
        .commandCount=1, .placements=Items, .placementCount=3};
}
NGIN_EDITOR_EXTENSION(Survey)
