#pragma once

#include "../src/Controller.hpp"

#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
    namespace fs = std::filesystem;
    using namespace NGIN;
    using namespace NGIN::Editor;
    namespace JSON = Serialization::JSON;

    void Check(bool success, std::string_view message)
    {
        if (!success) throw std::runtime_error(std::string(message));
    }

    auto Result(const JSON::Document& reply) -> Arguments
    {
        return reply.Root().TryObject()->Find("result").value().TryObject().value();
    }

    struct Client
    {
        Controller& app;
        unsigned request{};

        auto Send(std::string_view bytes, bool ok, Access grants = Access::All) -> JSON::Document
        {
            const auto response = app.commands.Dispatch(app, bytes, grants, "scene-tests");
            auto parsed = JSON::Parse(response);
            Check(parsed && parsed->Root().IsObject(), response);
            const auto root = *parsed->Root().TryObject();
            if (root.Find("ok").value().TryBool() != ok || !root.Find(ok ? "result" : "error"))
                throw std::runtime_error(std::format("Unexpected response to {}: {}", bytes, response));
            return std::move(*parsed);
        }

        auto Read(std::string_view command, std::string_view args = "{}", bool ok = true) -> JSON::Document
        {
            return Send(std::format(R"({{"command":{},"arguments":{}}})", Quote(command), args), ok, Access::Read);
        }

        auto Write(std::string_view command, std::string_view args = "{}", bool ok = true,
                   Access grants = Access::All) -> JSON::Document
        {
            const auto state = Read("editor.state");
            const auto root = *state.Root().TryObject();
            const auto document = root.Find("document").value().TryString().value();
            const auto revision = root.Find("revision").value().TryString().value();
            return Send(std::format(R"({{"command":{},"arguments":{},"document":{},"revision":{},"requestId":"s{}"}})",
                        Quote(command), args, Quote(document), Quote(revision), ++request), ok, grants);
        }
    };
}
