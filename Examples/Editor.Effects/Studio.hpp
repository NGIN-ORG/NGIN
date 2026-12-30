#pragma once
#include <NGIN/Editor/Extension.hpp>

namespace Studio
{
    inline constexpr char Type[] = "studio.effect";
    inline constexpr char CurveId[] = "studio.effect.curve";

    // Public, versioned domain service. Third parties can lower their own
    // envelopes into the stock peak parameter. Ownership stays with the host.
    struct CurveV1
    {
        bool (*setPeak)(const char* source, int percent, NGIN::Editor::SDK::Writer) noexcept;
    };
}
