#include <NGIN/Engine/Runtime.hpp>
#include <cmath>

namespace NGIN::Engine
{
    Runtime::~Runtime()
    {
        m_busy = true;
        while (m_count)
        {
            auto& entry = m_entries[--m_count];
            if (entry.enabled) entry.plugin->Stop();
            entry.plugin->m_owner = nullptr;
        }
    }

    auto Runtime::Find(std::string_view name) const noexcept -> UIntSize
    {
        for (UIntSize i = 0; i < m_count; ++i)
            if (m_entries[i].plugin->Name() == name) return i;
        return m_count;
    }

    auto Runtime::Register(Plugin& plugin) noexcept -> bool
    {
        if (m_busy || plugin.m_owner || m_count == Capacity || plugin.Name().empty() ||
            Find(plugin.Name()) != m_count) return false;
        for (auto dependency : plugin.Dependencies())
            if (Find(dependency) == m_count) return false;

        plugin.m_owner = this;
        m_entries[m_count++] = {&plugin, false};
        return true;
    }

    auto Runtime::Enabled(std::string_view name) const noexcept -> bool
    {
        const auto i = Find(name);
        return i < m_count && m_entries[i].enabled;
    }

    auto Runtime::SetEnabled(std::string_view name, bool enabled) noexcept -> bool
    {
        if (m_busy) return false;
        const auto i = Find(name);
        if (i == m_count) return false;
        auto& entry = m_entries[i];
        if (entry.enabled == enabled) return true;
        if (enabled)
        {
            for (auto dependency : entry.plugin->Dependencies())
                if (!Enabled(dependency)) return false;
            m_busy = true;
            entry.enabled = entry.plugin->Start();
        }
        else
        {
            for (UIntSize j = i + 1; j < m_count; ++j)
                if (m_entries[j].enabled)
                    for (auto dependency : m_entries[j].plugin->Dependencies())
                        if (dependency == name) return false;
            m_busy = true;
            entry.plugin->Stop();
            entry.enabled = false;
        }
        m_busy = false;
        return entry.enabled == enabled;
    }

    auto Runtime::Advance(F64 seconds) noexcept -> UInt32
    {
        if (m_busy || !std::isfinite(seconds) || seconds <= 0) return 0;
        m_busy = true;
        const F64 elapsed = m_pending + seconds;
        // Split before clamping. Adding a remainder back to MaxSteps in
        // seconds can round up to one more complete step.
        F64 whole;
        m_pending = std::modf(elapsed / FixedSeconds, &whole) * FixedSeconds;
        const auto steps = whole > MaxSteps ? MaxSteps : static_cast<UInt32>(whole);
        if (whole > MaxSteps) m_dropped += elapsed - m_pending - steps * FixedSeconds;
        for (UInt32 step = 0; step < steps; ++step)
        {
            for (UIntSize i = 0; i < m_count; ++i)
                if (m_entries[i].enabled) m_entries[i].plugin->Tick(static_cast<F32>(FixedSeconds));
            ++m_ticks;
        }
        m_busy = false;
        return steps;
    }

    void Runtime::Reset() noexcept
    {
        if (m_busy) return;
        m_busy = true;
        m_ticks = 0;
        m_dropped = m_pending = 0;
        for (UIntSize i = 0; i < m_count; ++i)
            if (m_entries[i].enabled) m_entries[i].plugin->Reset();
        m_busy = false;
    }
}
