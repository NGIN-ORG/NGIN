#pragma once

#include <NGIN/Primitives.hpp>
#include <span>
#include <string_view>

namespace NGIN::Engine
{
    class Runtime;

    // Static plugins are owned by the application. Names and dependencies
    // must remain valid and unchanged throughout registration.
    class Plugin
    {
    public:
        virtual ~Plugin() = default;
        virtual auto Name() const noexcept -> std::string_view = 0;
        virtual auto Dependencies() const noexcept -> std::span<const std::string_view> { return {}; }

    protected:
        friend class Runtime;
        Plugin() = default;
        Plugin(const Plugin&) = delete;
        auto operator=(const Plugin&) -> Plugin& = delete;

        // A rejected start must leave the plugin stopped.
        virtual auto Start() noexcept -> bool { return true; }
        virtual void Stop() noexcept {}
        virtual void Reset() noexcept {}
        virtual void Tick(F32 seconds) noexcept = 0;

    private:
        Runtime* m_owner = nullptr;
    };

    // Single-threaded. Register dependencies first. All registered plugin
    // instances must outlive this runtime. Callback re-entry is rejected.
    class Runtime final
    {
    public:
        static constexpr UIntSize Capacity = 32;
        static constexpr F64 FixedSeconds = 1.0 / 120.0;
        static constexpr UInt32 MaxSteps = 16;

        Runtime() = default;
        Runtime(const Runtime&) = delete;
        auto operator=(const Runtime&) -> Runtime& = delete;
        ~Runtime();

        auto Register(Plugin& plugin) noexcept -> bool;
        auto SetEnabled(std::string_view name, bool enabled) noexcept -> bool;
        [[nodiscard]] auto Enabled(std::string_view name) const noexcept -> bool;
        // Discard excess whole steps after MaxSteps, preserving fractional time.
        auto Advance(F64 seconds) noexcept -> UInt32;
        void Reset() noexcept;
        [[nodiscard]] auto TickCount() const noexcept -> UInt64 { return m_ticks; }
        [[nodiscard]] auto DroppedSeconds() const noexcept -> F64 { return m_dropped; }

    private:
        struct Entry
        {
            Plugin* plugin;
            bool enabled;
        };
        [[nodiscard]] auto Find(std::string_view name) const noexcept -> UIntSize;

        Entry m_entries[Capacity]{};
        UIntSize m_count = 0;
        UInt64 m_ticks = 0;
        F64 m_pending = 0, m_dropped = 0;
        bool m_busy = false;
    };
}
