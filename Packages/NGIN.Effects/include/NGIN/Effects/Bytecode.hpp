#pragma once

#include <NGIN/Effects/Validation.hpp>
#include <bit>
#include <charconv>
#include <type_traits>

// The source and runtime codecs share a closed, versioned vocabulary. No raw
// struct dumps, alignment assumptions or platform-specific string encodings.
namespace NGIN::Effects::Detail
{
    template<class T>
    struct Field
    {
        std::string_view name;
        T& value;
        bool identifier{};
    };

    template<class Archive, class T>
    void Fields(Archive& ar, T& x)
    {
        using Type = std::remove_const_t<T>;
        if constexpr (std::is_same_v<Type, Program>)
        {
            std::uint32_t version = 2, tickHz = Hz;
            ar.Object(Field{"version", version}, Field{"tickHz", tickHz}, Field{"seed", x.seed, true},
                      Field{"duration", x.duration}, Field{"parameters", x.parameters}, Field{"curves", x.curves},
                      Field{"emitters", x.emitters});
            Require(version == 2 && tickHz == Hz, "Expected effect version 2 at 60 Hz");
        }
        else if constexpr (std::is_same_v<Type, Parameter>)
            ar.Object(Field{"id", x.id, true}, Field{"name", x.name}, Field{"unit", x.unit}, Field{"value", x.value});
        else if constexpr (std::is_same_v<Type, Curve>)
            ar.Object(Field{"id", x.id, true}, Field{"keys", x.keys});
        else if constexpr (std::is_same_v<Type, Key>)
            ar.Object(Field{"age", x.age}, Field{"value", x.value});
        else if constexpr (std::is_same_v<Type, Emitter>)
            ar.Object(Field{"id", x.id, true}, Field{"name", x.name}, Field{"capacity", x.capacity},
                      Field{"rate", x.rate}, Field{"startTick", x.startTick}, Field{"endTick", x.endTick},
                      Field{"burst", x.burst}, Field{"lifeTicks", x.lifeTicks}, Field{"origin", x.origin},
                      Field{"extent", x.extent}, Field{"velocity", x.velocity}, Field{"spread", x.spread},
                      Field{"update", x.update}, Field{"outputs", x.outputs}, Field{"onContact", x.onContact, true});
        else if constexpr (std::is_same_v<Type, Module>)
            ar.Object(Field{"id", x.id, true}, Field{"op", x.op}, Field{"strength", x.strength},
                      Field{"parameter", x.parameter, true});
        else if constexpr (std::is_same_v<Type, Output>)
            ar.Object(Field{"id", x.id, true}, Field{"shape", x.shape}, Field{"color", x.color},
                      Field{"power", x.power}, Field{"size", x.size}, Field{"gain", x.gain},
                      Field{"curve", x.curve, true});
        else static_assert(!sizeof(T), "Unregistered effect record");
    }

    inline constexpr char Digits[] = "0123456789abcdef";
    inline constexpr std::string_view Prefix = R"({"format":"ngin.fx2","data":")";
    inline constexpr std::string_view Suffix = R"("})";

    struct Hash
    {
        std::uint64_t value{14695981039346656037ull};
        void Byte(std::uint8_t b) { value = (value ^ b) * 1099511628211ull; }
        void Word(std::uint32_t v)
        {
            for (unsigned i = 0; i < 32; i += 8) Byte(static_cast<std::uint8_t>(v >> i));
        }
    };

    // The existing editor cook transport carries a JSON object. Hex armor
    // encloses little-endian typed instructions and a checksum for corruption.
    struct Writer
    {
        std::string text{Prefix};
        Hash hash;

        void Byte(std::uint8_t b)
        {
            Require(text.size() + 2 + Suffix.size() <= MaxBytes, "Cook exceeds 128 KiB");
            hash.Byte(b);
            text.push_back(Digits[b >> 4]);
            text.push_back(Digits[b & 15]);
        }

        void Put(std::uint32_t v)
        {
            for (unsigned i = 0; i < 32; i += 8) Byte(static_cast<std::uint8_t>(v >> i));
        }

        void Put(float x) { Put(std::bit_cast<std::uint32_t>(x == 0 ? 0.f : x)); }
        void Put(Vec3 v) { Put(v.x); Put(v.y); Put(v.z); }
        void Put(const std::string& s)
        {
            Byte(static_cast<std::uint8_t>(s.size()));
            for (char c : s) Byte(static_cast<std::uint8_t>(c));
        }
        template<class T> void Put(const std::vector<T>& values)
        {
            Byte(static_cast<std::uint8_t>(values.size()));
            for (const auto& v : values) Fields(*this, v);
        }
        template<class T> requires std::is_enum_v<T>
        void Put(T value) { Put(static_cast<std::uint32_t>(value)); }

        template<class... Ts> void Object(Field<Ts>... fields) { (Put(fields.value), ...); }
    };

    class Reader
    {
    public:
        explicit Reader(std::string_view data) : m_data(data) {}

        auto Load() -> Program
        {
            Program result;
            Fields(*this, result);
            const auto hash = m_hash.value;
            const auto low = Word();
            const auto high = Word();
            Require(m_data.empty() && low == std::uint32_t(hash) && high == (hash >> 32),
                    "Trailing or damaged effect bytecode");
            Validate(result);
            return result;
        }

        template<class... Ts> void Object(Field<Ts>... fields) { (Get(fields.value), ...); }

    private:
        std::string_view m_data;
        Hash m_hash;

        static auto Nibble(char c) -> unsigned
        {
            if ('0' <= c && c <= '9') return unsigned(c - '0');
            if ('a' <= c && c <= 'f') return unsigned(c - 'a') + 10;
            throw std::runtime_error("Invalid effect bytecode digit");
        }

        auto Byte() -> std::uint8_t
        {
            Require(m_data.size() >= 2, "Truncated effect bytecode");
            const auto b = static_cast<std::uint8_t>((Nibble(m_data[0]) << 4) + Nibble(m_data[1]));
            m_data.remove_prefix(2);
            m_hash.Byte(b);
            return b;
        }

        auto Word() -> std::uint32_t
        {
            std::uint32_t result{};
            for (unsigned i = 0; i < 32; i += 8) result |= std::uint32_t(Byte()) << i;
            return result;
        }
        void Get(std::uint32_t& x) { x = Word(); }
        void Get(float& x) { x = std::bit_cast<float>(Word()); }
        void Get(Vec3& v) { Get(v.x); Get(v.y); Get(v.z); }
        void Get(std::string& s)
        {
            const auto count = Byte();
            Require(count <= 64, "Invalid name length");
            for (unsigned i = 0; i < count; ++i) s.push_back(static_cast<char>(Byte()));
        }
        template<class T> void Get(std::vector<T>& values)
        {
            const auto count = Byte();
            Require(count <= 64, "Invalid effect record count");
            for (unsigned i = 0; i < count; ++i) Fields(*this, values.emplace_back());
        }
        template<class T> requires std::is_enum_v<T>
        void Get(T& x) { x = static_cast<T>(Word()); }
    };
}

namespace NGIN::Effects
{
    [[nodiscard]] inline auto LoadProgram(std::string_view bytes) -> Program
    {
        using namespace Detail;
        while (!bytes.empty() && (bytes.back() == '\n' || bytes.back() == '\r')) bytes.remove_suffix(1);
        Require(bytes.size() <= MaxBytes && bytes.starts_with(Prefix) && bytes.ends_with(Suffix),
                "Expected canonical ngin.fx2 program");
        return Reader(bytes.substr(Prefix.size(), bytes.size() - Prefix.size() - Suffix.size())).Load();
    }
}
