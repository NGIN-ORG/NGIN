#pragma once

#include "Commands.hpp"
#include <memory>

namespace NGIN::Editor
{
    struct CommandOptions
    {
        bool stdio{};
        std::string pipe;
        Access grants{};
    };

    // Command handlers, including live clients, run only on the editor thread.
    class CommandHost
    {
    public:
        CommandHost(Controller& app, const CommandOptions& options);
        ~CommandHost();
        auto Poll() -> bool;
        void Serve();

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
