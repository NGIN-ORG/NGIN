#include "Controller.hpp"
#include <NGIN/Text/Unicode/Utf8.hpp>
#include <algorithm>
#include <cmath>

namespace NGIN::Editor
{
    namespace
    {
        constexpr float Header = 49, RowHeight = 34, Help = 60;
        constexpr UIntSize QueryLimit = 120;

        auto Capacity(const Controller& app) -> UIntSize
        {
            return UIntSize(std::clamp((app.height - Header - Help - 36) / RowHeight, 1.f, 9.f));
        }

        auto Fold(std::string text) -> std::string
        {
            for (auto& c : text)
            {
                if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
                if (c == '+') c = ' ';
            }
            return text;
        }

        auto Rank(const Command& command, std::string_view query) -> int
        {
            // A shortcut or exact ID should resolve the same command even
            // when its label is localized or its current context is disabled.
            if (query.empty())
            {
                if (command.access == Access::Destructive || command.access == Access::Jobs ||
                    command.access == Access::Save || command.action == Action::Delete || command.action == Action::Close)
                    return 3;
                if (command.shortcut.empty()) return 2;
                return command.access == Access::Local ? 1 : 0;
            }
            const auto label = Fold(command.label), id = Fold(command.id), shortcut = Fold(command.shortcut);
            if (id == query || label == query || shortcut == query) return 0;
            const auto description = Fold(command.description);
            int rank = 1;
            while (!query.empty())
            {
                const auto term = query.substr(0, query.find(' '));
                if (!label.starts_with(term) && !id.starts_with(term))
                {
                    if (label.contains(term)) rank += 1;
                    else if (id.contains(term) || shortcut.contains(term)) rank += 2;
                    else if (description.contains(term)) rank += 8;
                    else return -1;
                }
                query.remove_prefix(std::min(term.size() + 1, query.size()));
            }
            return rank;
        }

        auto Shortcut(const Platform::InputFrame& input) -> bool
        {
            using Platform::Key;
            return input.Pressed(Key::F1) ||
                   (input.Down(Key::Control) && input.Down(Key::Shift) && input.Pressed(Key::P));
        }
    }

    auto Palette::Sheet::Close() const -> Rect { return {box.x + box.w - 40, box.y + 8, 32, 32}; }
    auto Palette::Sheet::Clear() const -> Rect { return {box.x + box.w - 98, box.y + 8, 54, 32}; }
    auto Palette::Sheet::Row(UIntSize index) const -> Rect
    {
        return {box.x + 5, box.y + Header + (index - first) * RowHeight, box.w - 10, RowHeight};
    }

    auto Palette::Bounds(const Controller& app) const -> Sheet
    {
        const auto capacity = Capacity(app);
        const auto count = std::min(capacity, m_matches.size());
        const auto width = std::min(594.f, app.width - 26);
        const auto top = std::min(app.height * .13f, app.height - Header - Help - capacity * RowHeight - 16);
        return {{std::round((app.width - width) / 2), std::round(top), width,
                 Header + std::max<UIntSize>(1, count) * RowHeight + Help},
                std::min(m_first, m_matches.size() - count), count};
    }

    void Palette::Reveal(const Controller& app)
    {
        const auto capacity = Capacity(app);
        m_first = std::min(m_first, m_selected);
        if (m_selected >= m_first + capacity) m_first = m_selected + 1 - capacity;
        m_first = std::min(m_first, m_matches.size() - std::min(capacity, m_matches.size()));
    }

    void Palette::Search(const Controller& app, bool reset)
    {
        const auto selected = !reset && m_selected < m_matches.size() ? m_matches[m_selected].id : std::string{};
        m_matches.clear();
        const auto folded = Fold(m_query);
        std::string_view query = folded;
        while (query.starts_with(' ')) query.remove_prefix(1);
        while (query.ends_with(' ')) query.remove_suffix(1);
        for (const auto& command : app.commands.List())
        {
            if (command.action == Action::Palette) continue;
            // Typed API variants need a target supplied by the caller. Keep
            // them out of ordinary searches, discoverable by namespaced ID.
            if (!query.contains('.') && std::ranges::any_of(command.parameters, &Parameter::required)) continue;
            const auto rank = Rank(command, query);
            if (rank < 0) continue;
            auto reason = app.commands.Reason(app, command);
            // Browsing shows actions available here. Searching explicitly
            // also explains why an action cannot currently be used.
            if (query.empty() && !reason.empty()) continue;
            auto category = command.id.substr(0, command.id.find('.'));
            if (!category.empty() && category[0] >= 'a' && category[0] <= 'z') category[0] -= 'a' - 'A';
            m_matches.push_back({command.id, command.label, std::move(category), command.shortcut,
                                 command.description, std::move(reason), rank});
        }
        std::ranges::stable_sort(m_matches, [](const Match& a, const Match& b) {
            if (a.rank != b.rank) return a.rank < b.rank;
            if (a.reason.empty() != b.reason.empty()) return a.reason.empty();
            return a.label < b.label;
        });
        const auto it = std::ranges::find(m_matches, selected, &Match::id);
        m_selected = it == m_matches.end() ? 0 : UIntSize(it - m_matches.begin());
        Reveal(app);
    }

    auto Palette::Visible(const Controller& app) const -> bool
    {
        return m_active && app.host == m_host && !app.Prompt() && !app.Document().Editing() &&
               app.width >= 300 && app.height >= 178;
    }

    auto Palette::Cursor(const Controller& app) const -> Platform::Cursor
    {
        const auto sheet = Bounds(app);
        const auto hit = [&](Rect box) { return box.Contains(float(app.mouse.X()), float(app.mouse.Y())); };
        if (hit(sheet.Close()) || (!m_query.empty() && hit(sheet.Clear()))) return Platform::Cursor::Hand;
        if (hit(sheet.box) && app.mouse.Y() < sheet.box.y + Header) return Platform::Cursor::Text;
        for (auto i = sheet.first; i < sheet.first + sheet.count; ++i)
            if (hit(sheet.Row(i)) && m_matches[i].reason.empty()) return Platform::Cursor::Hand;
        return Platform::Cursor::Arrow;
    }

    void Palette::Open(Controller& app, std::string_view query)
    {
        if (app.Prompt() || app.Dragging() || app.Document().Editing() || app.Naming() ||
            app.Searching() != Panel::Count) return;
        if (app.width < 300 || app.height < 178)
        {
            app.message = "Open Commands in a larger window";
            return;
        }
        app.menu = Action::None;
        app.Reflow();
        m_host = app.host;
        m_active = true;
        m_replace = false;
        m_query = query.substr(0, QueryLimit);
        while (!m_query.empty() && !Text::Unicode::IsValidUtf8(m_query)) m_query.pop_back();
        Search(app, true);
    }

    auto Palette::Update(Controller& app, const Platform::InputFrame& input) -> bool
    {
        using Platform::Key;
        if (!m_active)
        {
            if (!input.focused || input.quit || !Shortcut(input) || app.Dragging() || app.Prompt() ||
                app.Document().Editing() || app.Naming() || app.Searching() != Panel::Count) return false;
            app.Invoke(Action::Palette);
            return true;
        }
        if (input.quit || !input.focused || !Visible(app))
        {
            m_active = false;
            return false;
        }
        if (input.Pressed(Key::Escape) || Shortcut(input) || input.PressesOverflowed())
        {
            m_active = false;
            return true;
        }

        const auto sheet = Bounds(app);
        const auto hit = [&](Rect box) { return box.Contains(float(app.mouse.X()), float(app.mouse.Y())); };
        const bool click = input.Pressed(Key::MouseLeft);
        if (click && (!hit(sheet.box) || hit(sheet.Close())))
        {
            m_active = false;
            return true;
        }
        const auto before = m_query;
        if (input.Down(Key::Control) && input.Pressed(Key::A)) m_replace = true;
        if (input.Pressed(Key::Delete) || (click && hit(sheet.Clear()))) m_query.clear();
        if (input.Pressed(Key::Backspace) && !m_query.empty())
        {
            auto i = m_query.size() - 1;
            while (i && (m_query[i] & 0xc0) == 0x80) --i;
            m_query.resize(m_replace ? 0 : i);
            m_replace = false;
        }
        if (!input.Down(Key::Control))
            for (auto c : input.TextInput())
            {
                if (m_replace) m_query.clear();
                m_replace = false;
                char bytes[4];
                const auto n = Text::Unicode::EncodeUtf8(c, bytes);
                if (m_query.size() + n <= QueryLimit) m_query.append(bytes, n);
            }

        // Resolve clicks against the list already on screen before refreshing
        // context. A removed extension must never activate its former neighbor.
        bool run = input.Pressed(Key::Enter);
        if (before == m_query && (click || input.deltaX || input.deltaY))
            for (auto i = sheet.first; i < sheet.first + sheet.count; ++i)
                if (hit(sheet.Row(i)))
                {
                    m_selected = i;
                    run |= click;
                }
        const auto target = run && m_selected < m_matches.size() && m_matches[m_selected].reason.empty() ?
            m_matches[m_selected].id : std::string{};
        Search(app, before != m_query);
        if (m_matches.empty()) return true;
        const auto size = m_matches.size();
        for (auto key : input.Presses())
        {
            if (key == Key::Up || (key == Key::Tab && input.Down(Key::Shift)))
                m_selected = (m_selected + size - 1) % size;
            else if (key == Key::Down || key == Key::Tab)
                m_selected = (m_selected + 1) % size;
        }
        if (input.wheel)
        {
            Reveal(app);
            const auto last = size - std::min(Capacity(app), size);
            const auto first = UIntSize(std::clamp(float(m_first) - std::round(3 * input.wheel), 0.f, float(last)));
            m_selected = (m_selected - m_first) + first;
            m_first = first;
        }
        Reveal(app);
        const auto& choice = m_matches[m_selected];
        if (run && choice.reason.empty() && (target == choice.id || before != m_query))
        {
            const auto id = choice.id;
            m_active = false;
            app.commands.Run(app, id);
        }
        return true;
    }
}
