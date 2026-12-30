#include "../src/Docking.hpp"
#include <iostream>
#include <sstream>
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

    void Extensions()
    {
        Desktop d;
        const auto first = d.Register({"tools.timeline", "edit", "assets/mine.ngin", "Timeline"});
        const auto second = d.Register({"tools.timeline", "compare", "assets/mine.ngin", "Timeline"});
        Check(d.Valid(first) && d.Valid(second) && first != second && d.Key(first) ==
              "tools.timeline#edit@assets/mine.ngin", "Instances collided");
        Check(d.Register({"view", {}, {}, "Cannot shadow"}) == Panel::Count &&
              d.Register({"tools.panel", "an@alias", {}, "Invalid"}) == Panel::Count, "Ambiguous key accepted");
        d.Dock(first, {0, d.GroupOf(Panel::View), Zone::Bottom});
        d.Float(second, {23,41,620,450});
        for (int i = 0; i < 15; ++i)
        {
            const auto view = d.Register({"tools.other", std::to_string(i), {}, "Additional view"});
            d.Float(view, {100,100,320,480});
            Check(d.HostOf(view) == i+2 && d.Arrange(i+2).areas[d.GroupOf(view)].h == 480, "Hard-coded window limit");
        }
        RoundTrip(d);
        const auto saved = d.Save();
        Desktop missing;
        Check(missing.Restore(saved) && !missing.Identity(missing.Find(d.Key(first)))->available,
              "Lost missing provider placeholder");
        const auto key = d.Key(second);
        Check(missing.HostOf(missing.Find(key)) == 1, "Detached placeholder lost its frame");
        const auto restored = missing.Register({"tools.timeline", "compare", "assets/mine.ngin", "Updated"});
        Check(missing.Identity(restored)->available && missing.HostOf(restored) == 1 &&
              missing.Title(restored) == "Updated", "Provider did not reclaim its saved tab");
        Desktop reversed;
        (void)reversed.Register({"tools.other", "4", {}, "Other"});
        (void)reversed.Register({"tools.timeline", {}, {}, "Timeline"});
        Check(reversed.Restore(saved) && reversed.HostOf(reversed.Find(key)) == 1 &&
              reversed.Identity(reversed.Find(key))->available, "Provider order changed tab identity");
        reversed.ReturnWindow(1);
        Check(reversed.HostOf(reversed.Find(key)) == 0, "Extension tab did not return");
        RoundTrip(reversed);
        const auto good = reversed.Save();
        Check(!reversed.Restore("NGIN-DESKTOP 3\n1000000000\n") && reversed.Save() == good,
              "Unbounded view table changed active layout");
        for (int version = 1; version <= 2; ++version)
        {
            const auto slots = version == 1 ? 6 : 7;
            std::ostringstream legacy;
            legacy << "NGIN-DESKTOP " << version << "\n0 -1 25 46 1344 774 0\n";
            for (int i = 0; i < slots; ++i) legacy << "-1 -1 0 0 0 0 0\n";
            legacy << "-1 -1 0 0.5 0 2 0 " << slots-1 << '\n';
            for (int i = 1; i < 2*slots-1; ++i) legacy << "-1 -1 0 0.5 " << slots << " 0\n";
            Check(d.Restore(legacy.str()) && d.HostOf(Panel(slots-1)) == 0 && d.HostOf(Panel::View) == 0 &&
                  d.Find(key) != Panel::Count && d.HostOf(d.Find(key)) == -1, "Legacy layout migration lost panel names");
            RoundTrip(d);
        }
    }
}

int main()
try { Test(); Extensions(); return 0; }
catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
