#include "Docking.hpp"

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        constexpr float Guard = .05f;
        constexpr float Tools = 58;
        struct Size { float w, h; };

        auto Minimum(const DockNode& node) -> Size
        {
            Size size{155, 103};
            for (auto tab : node.tabs)
            {
                if (tab == Panel::Inspector) size = {std::max(size.w, 250.f), std::max(size.h, 252.f)};
                if (tab == Panel::View) size = {std::max(size.w, 332.f), std::max(size.h, 208.f)};
                if (tab == Panel::Projects) size = {std::max(size.w, 216.f), std::max(size.h, 147.f)};
                if (tab == Panel::Landscape) size = {std::max(size.w, 240.f), std::max(size.h, 452.f)};
                if (tab == Panel::Details) size.w = std::max(size.w, 246.f);
                if (tab == Panel::Tree || tab == Panel::Assets) size.w = std::max(size.w, 202.f);
                // Allow one full row below the search field even in a short dock.
                if (tab == Panel::Assets) size.h = std::max(size.h, TabHeight + 46 + 43);
                if (tab == Panel::Tree) size.h = std::max(size.h, TabHeight + 46 + 28);
            }
            size.w = std::max(size.w, float(node.tabs.Size()) * 68 + Tools);
            return size;
        }

        auto Mix(Zone zone, Rect r) -> Rect
        {
            if (zone == Zone::Left || zone == Zone::Right)
            {
                r.w = (r.w - Divider) * .5f;
                if (zone == Zone::Right) r.x += r.w + Divider;
            }
            if (zone == Zone::Top || zone == Zone::Bottom)
            {
                r.h = (r.h - Divider) * .5f;
                if (zone == Zone::Bottom) r.y += r.h + Divider;
            }
            return r;
        }
    }

    auto TitleOf(Panel panel) -> std::string_view
    {
        constexpr std::string_view names[]{"Scene", "Hierarchy", "Inspector", "Projects", "Assets", "Details", "Landscape", ""};
        return names[int(panel)];
    }

    Desktop::Desktop()
    {
        windows[0].bounds = {64, 72, 1408, 832};
        windows[0].root = Allocate(Panel::View);
        Dock(Panel::Tree, {0, GroupOf(Panel::View), Zone::Left});
        nodes[windows[0].root].ratio = .18f;
        Dock(Panel::Inspector, {0, GroupOf(Panel::View), Zone::Right});
        nodes[nodes[windows[0].root].second].ratio = .735f;
        Dock(Panel::Projects, {0, GroupOf(Panel::Tree), Zone::Bottom});
        nodes[nodes[windows[0].root].first].ratio = .72f;
        Dock(Panel::Assets, {0, GroupOf(Panel::Projects), Zone::Tab});
        Activate(Panel::Projects);
    }

    void Desktop::ArrangeFor(Arrangement task)
    {
        const auto bounds = windows[0].bounds;
        *this = {};
        windows[0].bounds = bounds;
        if (task == Arrangement::Default) return;

        // Keep the viewport, inspector and project switcher reachable. The
        // terrain layout frees the entire left side for the scene.
        if (task == Arrangement::Terrain)
        {
            Hide(Panel::Tree);
            Hide(Panel::Assets);
            Hide(Panel::Projects);
            nodes[windows[0].root].ratio = .71f;
            const auto inspector = GroupOf(Panel::Inspector);
            for (auto panel : {Panel::Tree, Panel::Projects, Panel::Landscape})
                Dock(panel, {0, inspector, Zone::Tab});
        }
        else
        {
            Dock(Panel::Details, {0, GroupOf(Panel::Inspector), Zone::Tab});
            Activate(Panel::Assets);
            nodes[nodes[windows[0].root].first].ratio = .49f;
        }
    }

    auto Desktop::Allocate(Panel panel) -> int
    {
        for (int i = 0; i < NodeCount; ++i)
        {
            if (!nodes[i].Empty()) continue;
            nodes[i].active = panel;
            nodes[i].tabs.PushBack(panel);
            return i;
        }
        throw std::logic_error("Dock tree exceeded its panel bound");
    }

    auto Desktop::GroupOf(Panel panel) const -> int
    {
        for (int i = 0; i < NodeCount; ++i)
            for (auto p : nodes[i].tabs)
                if (p == panel) return i;
        return -1;
    }

    auto Desktop::Contains(int parent, int node) const -> bool
    {
        if (parent < 0 || node < 0) return false;
        const auto& group = nodes[parent];
        return parent == node || (!group.Group() && (Contains(group.first, node) || Contains(group.second, node)));
    }

    auto Desktop::HostOf(Panel panel) const -> int
    {
        const auto group = GroupOf(panel);
        for (int i = 0; i < WindowCount; ++i)
            if (Contains(windows[i].root, group)) return i;
        return -1;
    }

    void Desktop::Activate(Panel panel)
    {
        if (const auto i = GroupOf(panel); i >= 0)
        {
            auto& host = windows[HostOf(panel)];
            if (host.maximized != i) host.maximized = -1;
            nodes[i].active = panel;
        }
    }

    void Desktop::Maximize(Panel panel)
    {
        const auto host = HostOf(panel);
        if (host < 0) return;
        auto& current = windows[host].maximized;
        const auto i = GroupOf(panel);
        current = current == i ? -1 : i;
        nodes[i].active = panel;
    }

    void Desktop::Hide(Panel panel)
    {
        const int i = GroupOf(panel);
        if (i < 0) return;
        auto& window = windows[HostOf(panel)];
        auto& node = nodes[i];
        for (UIntSize j = 0; j < node.tabs.Size(); ++j)
            if (node.tabs[j] == panel) { node.tabs.Erase(j); break; }
        if (node.tabs.Size())
        {
            if (node.active == panel) node.active = node.tabs[0];
            return;
        }
        node = {};
        if (window.maximized == i) window.maximized = -1;
        if (window.root == i) { window.root = -1; return; }
        // Keep sibling indices stable, including the target of an in-progress drop.
        for (int j = 0; j < NodeCount; ++j)
        {
            auto& parent = nodes[j];
            if (parent.first != i && parent.second != i) continue;
            const auto sibling = parent.first == i ? parent.second : parent.first;
            if (window.root == j) window.root = sibling;
            for (auto& n : nodes)
            {
                if (n.first == j) n.first = sibling;
                if (n.second == j) n.second = sibling;
            }
            parent = {};
            break;
        }
    }

    void Desktop::Dock(Panel panel, Drop destination)
    {
        const auto [host, index, zone, before, preview] = destination;
        if (panel >= Panel::Count || host < 0 || host >= WindowCount || zone == Zone::Outside) return;
        auto& window = windows[host];
        if (index < 0)
        {
            if (window.root != -1) return;
            Hide(panel);
            window.root = Allocate(panel);
            return;
        }
        if (!Contains(window.root, index) || !nodes[index].Group()) return;
        auto& group = nodes[index];
        if (GroupOf(panel) == index && (group.tabs.Size() == 1 || before == panel)) { Activate(panel); return; }
        Hide(panel);
        window.maximized = -1;
        if (zone == Zone::Tab)
        {
            UIntSize slot{};
            while (slot < group.tabs.Size() && group.tabs[slot] != before) ++slot;
            group.tabs.PushBack(panel);
            for (auto i = group.tabs.Size() - 1; i > slot; --i) std::swap(group.tabs[i - 1], group.tabs[i]);
            group.active = panel;
            return;
        }
        const int incoming = Allocate(panel);
        const int prior = Allocate(group.active);
        nodes[prior] = std::move(group);
        group = {};
        const bool start = zone == Zone::Left || zone == Zone::Top;
        group.first = start ? incoming : prior;
        group.second = start ? prior : incoming;
        group.vertical = zone == Zone::Top || zone == Zone::Bottom;
    }

    void Desktop::Show(Panel panel)
    {
        if (GroupOf(panel) >= 0) { Activate(panel); return; }
        int index = windows[0].root;
        if (index < 0) { Dock(panel, {0, -1, Zone::Tab}); return; }
        Panel anchor = Panel::View;
        Zone zone = Zone::Tab;
        switch (panel)
        {
        case Panel::Inspector: zone = Zone::Right; break;
        case Panel::Tree: zone = Zone::Left; break;
        case Panel::Details: case Panel::Landscape: anchor = Panel::Inspector; break;
        case Panel::Projects: anchor = Panel::Assets; break;
        case Panel::Assets: anchor = Panel::Projects; break;
        default: break;
        }
        if (HostOf(anchor) == 0) index = GroupOf(anchor);
        else if ((panel == Panel::Assets || panel == Panel::Projects) && HostOf(Panel::Tree) == 0)
        {
            index = GroupOf(Panel::Tree);
            zone = Zone::Bottom;
        }
        while (!nodes[index].Group()) index = nodes[index].first;
        Dock(panel, {0, index, zone});
    }

    void Desktop::Float(Panel panel, Platform::WindowBounds placement)
    {
        if (panel >= Panel::Count) return;
        Hide(panel);
        for (int i = 1; i < WindowCount; ++i)
            if (windows[i].root < 0)
            {
                windows[i] = {Allocate(panel), -1, placement};
                return;
            }
    }

    void Desktop::ReturnWindow(int host)
    {
        if (host <= 0 || host >= WindowCount) return;
        for (int i = 0; i < PanelCount; ++i)
        {
            auto panel = Panel(i);
            if (HostOf(panel) != host) continue;
            Hide(panel);
            Show(panel);
        }
    }

    auto Desktop::Arrange(int host) const -> Layout
    {
        const auto& window = windows[host];
        const auto root = window.maximized >= 0 ? window.maximized : window.root;
        std::array<Size, NodeCount> sizes{};
        const auto measure = [&](auto& self, int i) -> Size {
            const auto& n = nodes[i];
            if (n.Group()) return sizes[i] = Minimum(n);
            const auto a = self(self, n.first), b = self(self, n.second);
            return sizes[i] = n.vertical ? Size{std::max(a.w, b.w), a.h + Divider + b.h}
                                         : Size{a.w + Divider + b.w, std::max(a.h, b.h)};
        };
        auto minimum = root < 0 ? Size{100, 100} : measure(measure, root);
        if (!host) minimum = {std::max(815.f, minimum.w), std::max(460.f, minimum.h + Toolbar + Footer)};
        const auto& bounds = window.bounds;
        Layout result;
        result.scale = std::min({bounds.scale, float(bounds.width) / minimum.w, float(bounds.height) / minimum.h});
        if (!(result.scale > 0)) { result.scale = 1; return result; }
        result.width = float(bounds.width) / result.scale;
        result.height = float(bounds.height) / result.scale;
        result.canvas = host ? Rect{0, 0, result.width, result.height}
                             : Rect{0, Toolbar, result.width, result.height - Toolbar - Footer};
        const auto arrange = [&](auto& self, int i, Rect r) -> void {
            result.areas[i] = r;
            const auto& n = nodes[i];
            if (n.Group()) return;
            const auto a = sizes[n.first], b = sizes[n.second];
            const float length = (n.vertical ? r.h : r.w) - Divider;
            const float lo = n.vertical ? a.h : a.w;
            const float hi = std::max(lo, length - (n.vertical ? b.h : b.w));
            const float first = std::clamp(std::round(n.ratio * length), lo, hi);
            auto left = r, right = r, bar = r;
            if (n.vertical)
            {
                left.h = first;
                bar.y += first;
                bar.h = Divider;
                right.y = bar.y + Divider;
                right.h = length - first;
            }
            else
            {
                left.w = first;
                bar.x += first;
                bar.w = Divider;
                right.x = bar.x + Divider;
                right.w = length - first;
            }
            result.bars[i] = bar;
            self(self, n.first, left);
            self(self, n.second, right);
        };
        if (root >= 0) arrange(arrange, root, result.canvas);
        return result;
    }

    void Desktop::Resize(int host, int index, float x, float y)
    {
        auto& n = nodes[index];
        const auto r = Arrange(host).areas[index];
        if (n.Group() || !r.w || !r.h) return;
        const float fraction = n.vertical ? (y - r.y - Divider / 2) / (r.h - Divider)
                                          : (x - r.x - Divider / 2) / (r.w - Divider);
        n.ratio = std::clamp(fraction, Guard, 1 - Guard);
    }

    auto Desktop::Target(int host, float x, float y) const -> Drop
    {
        const auto layout = Arrange(host);
        if (!layout.canvas.Contains(x, y)) return {};
        if (windows[host].root < 0) return {host, -1, Zone::Tab, Panel::Count, layout.canvas};
        for (int i = 0; i < NodeCount; ++i)
        {
            const auto& n = nodes[i];
            auto r = layout.areas[i];
            if (!n.Group() || !r.Contains(x, y)) continue;
            if (y < r.y + TabHeight)
            {
                const auto tab = std::min(124.f, (r.w - Tools) / float(n.tabs.Size()));
                auto slot = std::min(n.tabs.Size(), UIntSize((x - r.x) / tab + .5f));
                return {host, i, Zone::Tab, slot < n.tabs.Size() ? n.tabs[slot] : Panel::Count,
                        {r.x + slot * tab, r.y, 3, TabHeight}};
            }
            const auto dx = (x - r.x) / r.w, dy = (y - r.y - TabHeight) / (r.h - TabHeight);
            Zone z = Zone::Tab;
            if (std::min({dx, 1 - dx, dy, 1 - dy}) < .24f)
                z = std::min(dx, 1 - dx) < std::min(dy, 1 - dy) ?
                    (dx < .5f ? Zone::Left : Zone::Right) : (dy < .5f ? Zone::Top : Zone::Bottom);
            return {host, i, z, Panel::Count, Mix(z, r)};
        }
        return {};
    }

    auto Desktop::Save() const -> std::string
    {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << "NGIN-DESKTOP 2\n" << std::setprecision(std::numeric_limits<float>::max_digits10);
        for (const auto& w : windows)
        {
            const auto& b = w.bounds;
            stream << w.root << ' ' << w.maximized << ' ' << b.x << ' ' << b.y << ' ' << b.width << ' '
                   << b.height << ' ' << b.maximized << '\n';
        }
        for (const auto& n : nodes)
        {
            stream << n.first << ' ' << n.second << ' ' << n.vertical << ' ' << n.ratio
                   << ' ' << int(n.active) << ' ' << n.tabs.Size();
            for (auto tab : n.tabs) stream << ' ' << int(tab);
            stream << '\n';
        }
        return stream.str();
    }

    auto Desktop::SaveTo(const std::filesystem::path& path) const -> bool
    {
        const auto name = path.generic_u8string();
        const IO::Path file{std::string_view(reinterpret_cast<const char*>(name.data()), name.size())};
        IO::LocalFileSystem files;
        return IO::WriteAllTextAtomic(files, file, Save()).has_value();
    }

    auto Desktop::LoadFrom(const std::filesystem::path& path) -> bool
    {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        std::array<char, 8193> data{};
        file.read(data.data(), data.size());
        return !file.bad() && Restore({data.data(), UIntSize(file.gcount())});
    }

    auto Desktop::Restore(std::string_view data) -> bool
    {
        if (data.size() > 8192) return false;
        std::istringstream input{std::string(data)};
        input.imbue(std::locale::classic());
        std::string signature;
        int version;
        if (!(input >> signature >> version) || signature != "NGIN-DESKTOP" || (version != 1 && version != 2)) return false;
        const int panelSlots = version == 1 ? 6 : PanelCount;
        Desktop next;
        next.nodes = {};
        for (int i = 0; i <= panelSlots; ++i)
        {
            auto& w = next.windows[i];
            auto& b = w.bounds;
            if (!(input >> w.root >> w.maximized >> b.x >> b.y >> b.width >> b.height >> b.maximized)) return false;
            if (w.root < -1 || w.root >= NodeCount || w.maximized < -1 || w.maximized >= NodeCount ||
                b.width > 32768 || b.height > 32768 || ((w.root >= 0 || &w == &next.windows[0]) &&
                (!b.width || !b.height))) return false;
        }
        std::array<bool, PanelCount> panels{};
        for (int i = 0; i < 2 * panelSlots - 1; ++i)
        {
            auto& n = next.nodes[i];
            int active, count;
            if (!(input >> n.first >> n.second >> n.vertical >> n.ratio >> active >> count)) return false;
            if (n.first < -1 || n.second < -1 || n.first >= NodeCount || n.second >= NodeCount ||
                ((n.first < 0) != (n.second < 0)) || !std::isfinite(n.ratio) || n.ratio < Guard ||
                n.ratio > 1 - Guard || count < 0 || count > PanelCount || (count && !n.Group())) return false;
            if (!count && active == panelSlots) active = PanelCount;
            n.active = Panel(active);
            for (int j = 0; j < count; ++j)
            {
                int tab;
                if (!(input >> tab) || tab < 0 || tab >= panelSlots || panels[tab]) return false;
                panels[tab] = true;
                n.tabs.PushBack(Panel(tab));
            }
            if (count && std::ranges::find(n.tabs, n.active) == n.tabs.end()) return false;
            if (!count && active != PanelCount) return false;
        }
        if (!(input >> std::ws).eof()) return false;
        std::array<bool, NodeCount> visited{};
        const auto visit = [&](auto& self, int i) -> bool {
            if (visited[i] || next.nodes[i].Empty()) return false;
            visited[i] = true;
            const auto& n = next.nodes[i];
            return n.Group() || (self(self, n.first) && self(self, n.second));
        };
        for (const auto& w : next.windows)
        {
            if (w.root >= 0 && !visit(visit, w.root)) return false;
            if (w.maximized >= 0 && (!next.Contains(w.root, w.maximized) ||
                                     !next.nodes[w.maximized].Group())) return false;
        }
        for (int i = 0; i < NodeCount; ++i)
            if (!visited[i] && !next.nodes[i].Empty()) return false;
        *this = std::move(next);
        return true;
    }
}
