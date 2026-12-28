#include "../src/Docking.hpp"
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN::Editor;

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    void RoundTrip(const Desktop& layout)
    {
        Desktop restored;
        const auto saved = layout.Save();
        Check(restored.Restore(saved) && restored.Save() == saved, "Incomplete layout round trip");
        Check(!restored.Restore(saved + " trailing") && !restored.Restore(saved.substr(0, saved.size() / 2)) &&
              restored.Save() == saved, "Bad input displaced a working layout");
    }

    void Test()
    {
        Desktop d;
        const auto start = d.Save();
        RoundTrip(d);
        const auto tree = d.GroupOf(Panel::Tree);
        const auto scene = d.GroupOf(Panel::View);
        Check(d.HostOf(Panel::Details) < 0 && d.HostOf(Panel::Inspector) == 0, "Default layout");
        const auto frame = d.Arrange(0);
        const auto r = frame.areas[scene];
        Check(d.Target(0, r.x + 2, r.y + r.h / 2).zone == Zone::Left &&
              d.Target(0, r.x + r.w / 2, r.y + r.h - 2).zone == Zone::Bottom &&
              d.Target(0, -10, -5).zone == Zone::Outside, "Incorrect dock preview");
        d.Resize(0, d.windows[0].root, 411, 0);
        Check(d.Arrange(0).areas[tree].w > frame.areas[tree].w, "Divider ignored");
        d.Maximize(Panel::Tree);
        Check(d.Arrange(0).areas[scene].w == 0 && d.Arrange(0).areas[tree].w == 1408, "Maximize");
        d.Activate(Panel::View);
        d.Float(Panel::Inspector, {-480, 40, 440, 720});
        const auto id = d.HostOf(Panel::Inspector);
        Check(id > 0 && d.Arrange(id).areas[d.GroupOf(Panel::Inspector)].h == 720, "Detached inspector");
        d.Dock(Panel::Details, {id, d.GroupOf(Panel::Inspector), Zone::Tab, Panel::Inspector});
        Check(d.nodes[d.GroupOf(Panel::Details)].tabs[0] == Panel::Details, "Tab insert order");
        d.Dock(Panel::Tree, {id, d.GroupOf(Panel::Details), Zone::Bottom});
        RoundTrip(d);
        d.ReturnWindow(id);
        Check(d.HostOf(Panel::Inspector) == 0 && d.HostOf(Panel::Tree) == 0 && d.windows[id].root < 0,
              "Closing a window lost its panels");
        for (int i = 0; i < PanelCount; ++i) d.Hide(Panel(i));
        RoundTrip(d);
        Check(d.windows[0].root == -1, "Empty frame not reusable");
        for (int i = 0; i < PanelCount; ++i) d.Show(Panel(i));
        for (int i = 0; i < 80; ++i)
        {
            const auto item = Panel(i % PanelCount);
            d.Float(item, {90, 140, 540, 440});
            d.Dock(item, {0, d.GroupOf(Panel((i + 1) % PanelCount)), Zone(i % 5)});
            RoundTrip(d);
        }
        Check(d.Restore(start), "Defaults not restored");
        d.windows[0].bounds = {-1840, 100, 1720, 850, 1.75f};
        d.ArrangeFor(Arrangement::Terrain);
        const auto terrain = d.Arrange(0);
        const auto land = d.GroupOf(Panel::Landscape);
        Check(d.windows[0].bounds.x == -1840 && d.windows[0].bounds.scale == 1.75f && land >= 0 &&
              d.nodes[land].active == Panel::Landscape && terrain.areas[land].h >= 362 &&
              terrain.areas[d.GroupOf(Panel::View)].w > terrain.areas[land].w, "Terrain layout at high DPI");
        RoundTrip(d);
        d.ArrangeFor(Arrangement::Rendering);
        Check(d.nodes[d.GroupOf(Panel::Assets)].active == Panel::Assets &&
              d.nodes[d.GroupOf(Panel::Details)].active == Panel::Details, "Renderer layout");
        RoundTrip(d);
        d.ArrangeFor(Arrangement::Default);
        Check(d.HostOf(Panel::Landscape) < 0 && d.windows[0].bounds.width == 1720, "Restored frame placement");
        Check(d.Restore(start), "Defaults not restored");
        auto invalid = d;
        invalid.nodes[invalid.windows[0].root].first = invalid.windows[0].root;
        Check(!d.Restore(invalid.Save()) && d.Save() == start, "Cyclic split accepted");
    }
}

int main()
try { Test(); return 0; }
catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
