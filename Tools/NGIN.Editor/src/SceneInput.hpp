#pragma once
#include "Commands.hpp"
#include <NGIN/Editor/Session.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <stdexcept>

namespace NGIN::Editor::SceneInput
{
    namespace JSON = Serialization::JSON;
    using Error = std::runtime_error;
    using Pose = Session::TargetPose;

    inline auto Required(const Arguments& args, std::string_view key) -> JSON::ValueView
    {
        const auto v = args.Find(key);
        if (!v) throw Error(std::format("Missing {}", key));
        return *v;
    }

    inline auto Item(JSON::ValueView value, std::initializer_list<std::string_view> keys) -> Arguments
    {
        const auto row = value.TryObject();
        if (!row) throw Error("Expected an object");
        for (const auto member : *row)
            if (std::ranges::find(keys, member.Key()) == keys.end()) throw Error("Unknown field in array item");
        return *row;
    }

    inline auto Items(const Arguments& args, std::string_view key, UIntSize limit) -> JSON::ArrayView
    {
        const auto list = Required(args, key).TryArray();
        if (!list || !list->Size() || list->Size() > limit)
            throw Error(std::format("Expected 1 to {} entries in {}", limit, key));
        return *list;
    }

    inline auto String(const Arguments& args, std::string_view key) -> std::string_view
    {
        const auto text = Required(args, key).TryString();
        if (!text) throw Error(std::format("Expected a string for {}", key));
        return *text;
    }

    inline auto Id(const Arguments& args, std::string_view key = "id") -> UInt64
    {
        return ReadId(String(args, key));
    }

    inline auto Flag(const Arguments& args, std::string_view key) -> bool
    {
        const auto value = args.Find(key);
        if (!value) return false;
        const auto flag = value->TryBool();
        if (!flag) throw Error(std::format("Expected a boolean for {}", key));
        return *flag;
    }

    inline auto Integer(const Arguments& args, std::string_view key, UInt64 max) -> UInt64
    {
        const auto value = Required(args, key).TryUInt64();
        if (!value || *value > max) throw Error(std::format("{} must be an integer in [0, {}]", key, max));
        return *value;
    }

    inline auto Number(JSON::ValueView value) -> F64
    {
        const auto n = value.TryDouble();
        if (!n || !std::isfinite(*n)) throw Error("Expected a finite number");
        return *n;
    }

    inline auto Scalar(const Arguments& args, std::string_view key, F64 low, F64 high) -> F32
    {
        const auto n = Number(Required(args, key));
        if (n < low || n > high) throw Error(std::format("{} must be in [{}, {}]", key, low, high));
        return F32(n);
    }

    inline auto Object(const Session& doc, UInt64 id) -> const Scene::Object&
    {
        const auto* object = doc.Find(id);
        if (!object) throw Error(std::format("Unknown scene object {}", id));
        return *object;
    }

    inline void Require(Session::Result result)
    {
        if (!result) throw Error(result.error().CStr());
    }

    inline void Append(std::string& list, const std::string& item)
    {
        if (!list.empty()) list += ',';
        list += item;
    }

    struct Page
    {
        explicit Page(const Arguments& args)
        {
            if (args.Find("offset")) offset = Integer(args, "offset", UINT32_MAX);
            if (args.Find("limit")) limit = Integer(args, "limit", 100);
            if (!limit) throw Error("Page size must be at least one");
        }
        auto Contains(UIntSize index) const -> bool { return index >= offset && index - offset < limit; }
        UIntSize offset{}, limit{50};
    };

    inline constexpr std::array<std::string_view,5> Biomes{"natural","meadow","spruce","birch","autumn"};
    inline constexpr std::array<std::string_view,3> Species{"spruce","birch","maple"};

    inline auto Choice(const auto& names, std::string_view value) -> UIntSize
    {
        const auto it = std::ranges::find(names, value);
        if (it == names.end()) throw Error("Unknown landscape option");
        return UIntSize(it - names.begin());
    }
}
