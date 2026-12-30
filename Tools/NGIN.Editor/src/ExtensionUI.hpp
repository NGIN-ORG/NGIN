#pragma once

#include "Docking.hpp"
#include <NGIN/Editor/Extension.hpp>
#include <NGIN/Platform/Input.hpp>
#include <chrono>

namespace NGIN::Editor
{
    class Controller;

    // The shell retains names and copied UI data only. Descriptor pointers and
    // callbacks are looked up for each event and never survive provider teardown.
    class ExtensionUI
    {
    public:
        struct Button
        {
            std::string label, keys, tip, command, arguments, path;
            bool enabled{true};
        };
        struct Mark
        {
            enum Kind { Box, Line, Text, Image, Swatch } kind{};
            float x, y, u, v;
            unsigned rgb;
            std::string text;
            UInt64 mesh{};
            unsigned width{}, height{};
            std::vector<unsigned char> pixels;
        };

        void Attach(Controller& app);
        bool HistoryControls(Controller& app);
        void RestoreFocus(Controller& app);
        void Detach(Controller& app);
        void Show(Controller& app, std::string_view viewId, std::string_view instance = {}, std::string_view document = {});
        void Focus(Panel panel) { m_focus = panel; }
        void FocusDocument(Controller& app, Panel panel);
        void Close(Controller& app, Panel panel);
        void Cancel(Controller& app);
        bool Captured() const { return !m_capture.view.empty(); }
        bool Animate(const Controller& app) const;
        bool Input(Controller& app, const Platform::InputFrame& input);
        bool RightClick(Controller& app);
        auto Paint(const Controller& app, Panel panel) const -> std::vector<Mark>;
        auto Actions(const Controller& app, std::string_view surface, std::string_view target = {},
                     UInt64 object = 0, UInt64 asset = 0) const -> std::vector<Button>;
        void ToolbarControls(Controller& app);
        void MenuControls(Controller& app, float y);
        void Activate(Controller& app, UInt64 id);

        std::vector<Button> buttons;
        std::string path;
        float toolbarEnd{};

    private:
        struct Target
        {
            std::string view, instance, resource, key;
            Rect bounds;
            int host{};
            UInt64 generation{}, revision{};
        };
        Target m_capture, m_click;
        std::string m_requested;
        Panel m_focus{Panel::Count};
        std::chrono::steady_clock::time_point m_time;
        float m_x{}, m_y{};
    };
}
