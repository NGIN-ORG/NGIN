#pragma once

#include <NGIN/Effects/Runtime.hpp>
#include <array>

namespace NGIN::Effects::Detail
{
    template<class T> constexpr auto Names()
    {
        if constexpr (std::is_same_v<T, Unit>) return std::array{"scalar", "m/s"};
        else if constexpr (std::is_same_v<T, Op>) return std::array{"gravity", "drag", "flutter", "bounce"};
        else if constexpr (std::is_same_v<T, Shape>) return std::array{"sprite", "streak", "mesh", "ribbon", "volume"};
    }

    // Closed JSON vocabulary. Human labels and tokens are bounded unescaped ASCII.
    class SourceReader
    {
    public:
        explicit SourceReader(std::string_view text) : m_rest(text)
        {
            Require(text.size() <= MaxBytes, "Effect source exceeds 128 KiB");
        }

        auto Read() -> Program
        {
            Program p;
            Fields(*this, p);
            Space();
            Require(m_rest.empty(), "Trailing source data");
            Validate(p);
            return p;
        }

        template<class... Ts> void Object(Field<Ts>... fields)
        {
            Expect('{');
            std::uint32_t seen{};
            for (;;)
            {
                const auto key = String();
                Expect(':');
                unsigned i{};
                const auto match = [&](auto field) {
                    const auto bit = 1u << i++;
                    if (field.name != key) return false;
                    Require(!(seen & bit), "Duplicate effect field");
                    seen |= bit;
                    Get(field.value, field.identifier);
                    return true;
                };
                if (!(match(fields) || ...)) throw std::runtime_error("Unknown effect field " + std::string(key));
                if (Consume('}')) break;
                Expect(',');
            }
            Require(seen == (1u << sizeof...(Ts)) - 1, "Missing effect field");
        }

    private:
        std::string_view m_rest;

        void Space()
        {
            const auto next = m_rest.find_first_not_of(" \t\r\n");
            m_rest.remove_prefix((std::min)(m_rest.size(), next));
        }

        auto Consume(char c) -> bool
        {
            Space();
            if (!m_rest.starts_with(c)) return false;
            m_rest.remove_prefix(1);
            return true;
        }

        void Expect(char c)
        {
            if (!Consume(c)) throw std::runtime_error(std::string("Expected '") + c + "' in effect");
        }

        auto String() -> std::string_view
        {
            Expect('"');
            const auto end = m_rest.find('"');
            Require(end <= 64, "Unterminated or long string");
            const auto text = m_rest.substr(0, end);
            m_rest.remove_prefix(end + 1);
            return text;
        }

        static auto Digit(char c) -> bool { return c >= '0' && c <= '9'; }

        void Get(std::uint32_t& x, bool identifier)
        {
            Space();
            const auto token = identifier ? String() : m_rest.substr(0, m_rest.find_first_not_of("0123456789"));
            Require(!token.empty() && (token.size() == 1 || token[0] != '0'), "Invalid positive integer");
            const auto end = token.data() + token.size();
            const auto [last, ec] = std::from_chars(token.data(), end, x);
            Require(last == end && ec == std::errc{}, "Invalid effect integer");
            if (!identifier) m_rest.remove_prefix(token.size());
        }

        void Get(float& x, bool = false)
        {
            Space();
            const auto token = m_rest.substr(0, m_rest.find_first_not_of("-0123456789+.eE"));
            const auto sign = token.starts_with('-') ? 1u : 0u;
            Require(token.size() > sign && Digit(token[sign]) &&
                    (token[sign] != '0' || token.size() <= sign + 1 || !Digit(token[sign + 1])),
                    "Expected a decimal number");
            const auto point = token.find('.');
            Require(point == std::string_view::npos || (point + 1 < token.size() && Digit(token[point + 1])),
                    "Fraction has no digits");
            const auto end = token.data() + token.size();
            const auto [last, ec] = std::from_chars(token.data(), end, x);
            Require(last == end && ec == std::errc{} && std::isfinite(x), "Invalid effect number");
            m_rest.remove_prefix(token.size());
        }

        void Get(Vec3& v, bool)
        {
            Expect('['); Get(v.x); Expect(','); Get(v.y); Expect(','); Get(v.z); Expect(']');
        }
        void Get(std::string& value, bool) { value = String(); }
        template<class T> requires std::is_enum_v<T>
        void Get(T& e, bool)
        {
            const auto text = String();
            const auto names = Names<T>();
            const auto found = std::ranges::find(names, text);
            if (found == names.end()) throw std::runtime_error("Unknown effect token " + std::string(text));
            e = static_cast<T>(found - names.begin());
        }
        template<class T> void Get(std::vector<T>& values, bool)
        {
            Expect('[');
            if (Consume(']')) return;
            do
            {
                Require(values.size() < 64, "Too many effect records");
                Fields(*this, values.emplace_back());
            }
            while (Consume(','));
            Expect(']');
        }
    };

    struct SourceWriter
    {
        std::string text;

        template<class... Ts> void Object(Field<Ts>... fields)
        {
            text += '{';
            const auto emit = [&](auto f) {
                if (text.back() != '{') text += ',';
                Put(f.name);
                text += ':';
                Put(f.value, f.identifier);
            };
            (emit(fields), ...);
            text += '}';
        }

        void Put(std::string_view s, bool = false)
        {
            text += '"';
            text += s;
            text += '"';
        }

        void Put(std::uint32_t x, bool quoted)
        {
            if (quoted) Put(std::to_string(x));
            else text += std::to_string(x);
        }

        void Put(float x, bool = false)
        {
            char buffer[48];
            const auto [last, ec] = std::to_chars(buffer, buffer + sizeof(buffer), x == 0 ? 0.f : x);
            Require(ec == std::errc{}, "Unrepresentable number");
            text.append(buffer, last);
        }

        void Put(Vec3 v, bool)
        {
            text += '['; Put(v.x); text += ','; Put(v.y); text += ','; Put(v.z); text += ']';
        }

        template<class T> requires std::is_enum_v<T>
        void Put(T value, bool) { Put(Names<T>()[static_cast<unsigned>(value)]); }

        template<class T> void Put(const std::vector<T>& values, bool)
        {
            text += '[';
            for (const auto& value : values)
            {
                if (text.back() != '[') text += ',';
                Fields(*this, value);
            }
            text += ']';
        }
    };
}

namespace NGIN::Effects
{
    [[nodiscard]] inline auto ParseSource(std::string_view text) -> Program
    {
        return Detail::SourceReader(text).Read();
    }

    [[nodiscard]] inline auto EncodeSource(const Program& p) -> std::string
    {
        Validate(p);
        Detail::SourceWriter output;
        Detail::Fields(output, p);
        Detail::Require(output.text.size() <= MaxBytes, "Effect source exceeds 128 KiB");
        return std::move(output.text);
    }

    [[nodiscard]] inline auto Cook(const Program& p) -> std::string
    {
        Validate(p);
        Detail::Writer writer;
        Detail::Fields(writer, p);
        const auto hash = writer.hash.value;
        writer.Put(static_cast<std::uint32_t>(hash));
        writer.Put(static_cast<std::uint32_t>(hash >> 32));
        writer.text += Detail::Suffix;
        return std::move(writer.text);
    }
}
