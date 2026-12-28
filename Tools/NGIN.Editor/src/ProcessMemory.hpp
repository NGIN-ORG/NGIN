#pragma once

#include <cstdint>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

namespace NGIN::Editor
{
    inline auto PrivateBytes() -> std::uint64_t
    {
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS_EX counters{};
        if (!K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                     sizeof(counters)))
            throw std::runtime_error("Private memory counters unavailable");
        return counters.PrivateUsage;
#else
        return 0;
#endif
    }
}
