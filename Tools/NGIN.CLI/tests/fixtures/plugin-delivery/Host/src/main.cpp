#include <cstdio>
#include <filesystem>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// Only this fixture's own, explicitly selected test library is trusted.
int main(int, char **argv)
{
    const auto directory = std::filesystem::absolute(argv[0]).parent_path().parent_path() / "plugins";
    using Query = int (*)();
#if defined(_WIN32)
    const auto file = directory / "Studio.Bounds.dll";
    const auto handle = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!handle) return 1;
    const auto query = reinterpret_cast<Query>(GetProcAddress(handle, "BoundsQuery"));
#else
    const auto file = directory / "libStudio.Bounds.so";
    const auto handle = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) return 1;
    const auto query = reinterpret_cast<Query>(dlsym(handle, "BoundsQuery"));
#endif
    if (!query || query() != 42) return 2;
    std::puts("BOUNDS_LOADED");
    return 0;
}
