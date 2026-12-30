#pragma once

// Standalone native extension SDK. Same toolchain, architecture and runtime only.
// Strings are borrowed NUL-terminated UTF-8. Descriptors remain immutable through
// shutdown. Frames, calls and host callbacks are borrowed for one invocation.
#include <cstdint>

#ifdef _WIN32
#define NGIN_EDITOR_EXPORT extern "C" __declspec(dllexport)
#else
#define NGIN_EDITOR_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace NGIN::Editor::SDK
{
    using Id = std::uint64_t;
    using U32 = std::uint32_t;
    inline constexpr U32 Version = 0x0001'0003;
#ifdef _MSC_VER
    inline constexpr U32 Compiler = _MSC_VER;
#else
    inline constexpr U32 Compiler = __GNUC__ * 100 + __GNUC_MINOR__;
#endif
    inline constexpr U32 Build = Compiler * 256 + sizeof(void*)
#ifdef __clang__
        + 32 + __clang_major__
#endif
#ifdef _DEBUG
        + 128
#endif
        ;

    struct Writer
    {
        void* context;
        void (*write)(void*, const char*);
        void Set(const char* text) const { write(context, text); }
    };

    // Command handlers return true and an object result, or false and a diagnostic.
    // Preview handlers return a complete proposed document for host validation.
    struct Call
    {
        const char* command;
        const char* document;
        Id mesh, object;
        void* context;
        const char* (*argument)(void*, const char* key); // decoded string or scalar token
        U32 count;
        bool (*origin)(void*, U32 index, double* xyz);
        const void* (*service)(void*, const char* name, U32 version, U32 minimumSize);
        // Opaque per-open identity and content revision of the resolved document.
        const char* target{};
        Id revision{};
        auto Arg(const char* key) const { return argument(context, key); }
    };
    enum class Mode : U32 { Local, Read, Preview };
    enum class Value : U32 { String, Number, Integer, Boolean, Identifier };
    struct Parameter
    {
        const char* name;
        Value kind;
        const char* description;
        bool required{true};
    };
    struct Command
    {
        const char *id, *label;
        bool (*run)(const Call&, Writer) noexcept;
        Mode mode{Mode::Local};
        const Parameter* parameters{};
        U32 parameterCount{};
        const char* type{}; // required document type, mandatory for preview
        const char* description{};
    };

    enum class Event : U32 { Paint, Down, Move, Up, Wheel, Cancel, DoubleClick, RightClick, Key, Close };
    struct Frame
    {
        Event event{};
        float width{}, height{}, x{}, y{}, delta{};
        U32 key{}, modifiers{};
        const char* instance{};
        void* canvas{};
        void (*rect)(void*, float, float, float, float, U32){};
        void (*line)(void*, float, float, float, float, U32){};
        void (*text)(void*, float, float, const char*, U32){};
        Id object{}, mesh{};
        double seconds{};
        const char* document{};
        void* context{};
        // Read returns JSON until the next call. Invoke is disabled while painting.
        const char* (*read)(void*, const char*, const char*){};
        bool (*invoke)(void*, const char*, const char*){};
        const char* (*field)(void*, const char* pointer){}; // latest read, raw JSON until next field
        // Both transforms take canvas as their first argument.
        bool (*pick)(void*, float, float, double* xyz){};
        bool (*project)(void*, const double* xyz, float* xy){};
        const char* resource{};
        bool (*ground)(void*, float x, float z, double* height){};
        // Paint-only, coordinates local to this view. RGBA8 rows are tightly
        // packed, top to bottom. The host copies pixels before returning.
        bool (*image)(void* canvas, float x, float y, float width, float height,
                      U32 pixelWidth, U32 pixelHeight, const unsigned char* rgba){};
        bool (*swatch)(void* canvas, float x, float y, float side, Id mesh, bool sphere){};
        // Typed views have one bound document. Read/Invoke route to this
        // target, even when a sibling tab observes another file of that type.
        const char* target{};
        Id revision{};
        auto Read(const char* id, const char* arguments = "{}") const { return read(context, id, arguments); }
        auto Invoke(const char* id, const char* arguments = "{}") const { return invoke(context, id, arguments); }
    };
    enum Flags : U32 { Open = 1, Overlay = 2, Inspector = 4, Continuous = 8 };
    struct View
    {
        const char *id, *title;
        bool (*send)(const Frame&) noexcept;
        U32 flags{};
        const char* type{""};
    };
    struct Placement
    {
        const char *surface, *command, *label, *shortcut{}, *tip{};
        int order{};
        const char* arguments{};
    };
    struct Codec
    {
        const char* type;
        U32 version;
        bool (*validate)(const char*, Writer) noexcept;
        bool (*cook)(const char*, Writer) noexcept;
    };
    struct Service
    {
        const char* id;
        U32 version, size;
        const void* table;
    };
    struct Extension
    {
        const char* id;
        const char* version;
        const char* const* dependencies{};
        U32 dependencyCount{};
        const Command* commands{};
        U32 commandCount{};
        const View* views{};
        U32 viewCount{};
        const Placement* placements{};
        U32 placementCount{};
        const Codec* codecs{};
        U32 codecCount{};
        const Service* services{};
        U32 serviceCount{};
        bool (*start)(Writer) noexcept{};
        void (*stop)() noexcept{};
        U32 abi{Version}, build{Build}, size{sizeof(Extension)};
    };
    using Query = const Extension* (*)(U32 version, U32 build) noexcept;
}

#define NGIN_EDITOR_EXTENSION(descriptor) \
    NGIN_EDITOR_EXPORT const ::NGIN::Editor::SDK::Extension* NGIN_QueryEditorExtension( \
        std::uint32_t version, std::uint32_t build) noexcept \
    { \
        return version == ::NGIN::Editor::SDK::Version && build == ::NGIN::Editor::SDK::Build ? &(descriptor) : nullptr; \
    }
