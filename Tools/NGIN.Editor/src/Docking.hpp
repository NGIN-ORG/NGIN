#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <NGIN/Platform/Window.hpp>
#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace NGIN::Editor
{
    enum class Panel { View, Tree, Inspector, Projects, Assets, Details, Landscape, Count };
    enum class Zone { Tab, Left, Right, Top, Bottom, Outside };
    enum class Arrangement { Default, Terrain, Rendering };
    constexpr int PanelCount = int(Panel::Count);
    constexpr std::string_view PanelNames[] = {"view", "tree", "inspector", "projects", "assets", "details", "landscape"};
    static_assert(std::size(PanelNames) == PanelCount);
    constexpr float TabHeight = 32, Toolbar = 48, Footer = 25, Divider = 5;
    constexpr float TabButton = 24, TabTools = 3 * TabButton;

    [[nodiscard]] auto TitleOf(Panel panel) -> std::string_view;

    struct Rect
    {
        float x{}, y{}, w{}, h{};
        auto Contains(float u, float v) const -> bool { return u >= x && v >= y && u < x + w && v < y + h; }
    };

    struct DockNode
    {
        Containers::Vector<Panel> tabs;
        Panel active{Panel::Count};
        int first{-1}, second{-1};
        bool vertical{}; // Top and bottom children.
        float ratio{.5f};
        auto Group() const -> bool { return first < 0; }
        auto Empty() const -> bool { return Group() && !tabs.Size(); }
    };

    struct DockWindow
    {
        int root{-1}, maximized{-1};
        Platform::WindowBounds bounds{};
    };

    struct Layout
    {
        std::vector<Rect> areas, bars;
        Rect canvas;
        float width{}, height{}, scale{1};
    };

    struct Drop
    {
        int host{-1}, index{-1};
        Zone zone{Zone::Outside};
        Panel before{Panel::Count};
        Rect preview{};
    };

    // Panel is a process-local handle. Count is reserved as the no-selection
    // sentinel. Layouts and commands address views by name, never by handle.
    struct ViewIdentity
    {
        std::string type, instance, document, title;
        bool available{true};
    };

    /// Window 0 is the main frame and may remain empty. A floating frame
    /// disappears with its last tab. Each panel has at most one owner.
    class Desktop
    {
    public:
        Desktop();
        [[nodiscard]] auto Register(ViewIdentity view) -> Panel;
        [[nodiscard]] auto Find(std::string_view key) const -> Panel;
        [[nodiscard]] auto Identity(Panel panel) const -> const ViewIdentity*;
        [[nodiscard]] auto Title(Panel panel) const -> std::string_view;
        [[nodiscard]] auto Key(Panel panel) const -> std::string;
        void DetachProviders();
        auto Slots() const -> int { return PanelCount + 1 + int(m_views.size()); }
        auto Valid(Panel panel) const -> bool { return int(panel) >= 0 && panel != Panel::Count && int(panel) < Slots(); }
        void ArrangeFor(Arrangement task);
        [[nodiscard]] auto HostOf(Panel panel) const -> int;
        [[nodiscard]] auto GroupOf(Panel panel) const -> int;
        [[nodiscard]] auto Arrange(int host) const -> Layout;
        [[nodiscard]] auto Target(int host, float x, float y) const -> Drop;
        void Resize(int host, int index, float x, float y);
        void Activate(Panel panel);
        void Maximize(Panel panel);
        void Hide(Panel panel);
        void Show(Panel panel);
        void Dock(Panel panel, Drop destination);
        void Float(Panel panel, Platform::WindowBounds placement);
        void ReturnWindow(int host);
        [[nodiscard]] auto Save() const -> std::string;
        auto Restore(std::string_view data) -> bool;
        [[nodiscard]] auto SaveTo(const std::filesystem::path& path) const -> bool;
        auto LoadFrom(const std::filesystem::path& path) -> bool;

        std::vector<DockWindow> windows;
        std::vector<DockNode> nodes;

    private:
        std::vector<ViewIdentity> m_views;
        void Grow();
        auto Allocate(Panel panel) -> int;
        auto Contains(int parent, int node) const -> bool;
    };
}
