#pragma once

#include "Docking.hpp"
#include <NGIN/Platform/Input.hpp>
#include <string>
#include <vector>

namespace NGIN::Editor
{
    class Controller;

    constexpr float MenuWidth = 278;

    class Palette
    {
    public:
        // Keep only display data and stable IDs. Registry entries may move or
        // disappear between displaying a result and activating it.
        struct Match
        {
            std::string id, label, category, shortcut, description, reason;
            int rank{};
        };

        struct Sheet
        {
            Rect box;
            UIntSize first{}, count{};
            [[nodiscard]] auto Close() const -> Rect;
            [[nodiscard]] auto Clear() const -> Rect;
            [[nodiscard]] auto Row(UIntSize index) const -> Rect;
        };

        void Open(Controller& app, std::string_view query = {});
        [[nodiscard]] auto Active() const -> bool { return m_active; }
        [[nodiscard]] auto Visible(const Controller& app) const -> bool;
        [[nodiscard]] auto Cursor(const Controller& app) const -> Platform::Cursor;
        [[nodiscard]] auto Update(Controller& app, const Platform::InputFrame& input) -> bool;
        [[nodiscard]] auto Bounds(const Controller& app) const -> Sheet;
        [[nodiscard]] auto Query() const -> std::string_view { return m_query; }
        [[nodiscard]] auto Matches() const -> const std::vector<Match>& { return m_matches; }
        [[nodiscard]] auto Selected() const -> UIntSize { return m_selected; }
        [[nodiscard]] auto Replacing() const -> bool { return m_replace; }

    private:
        void Search(const Controller& app, bool reset);
        void Reveal(const Controller& app);
        bool m_active{}, m_replace{};
        int m_host{};
        UIntSize m_selected{}, m_first{};
        std::string m_query;
        std::vector<Match> m_matches;
    };
}
