#pragma once

#include "Transform.hpp"
#include "Viewport.hpp"
#include "Workspace.hpp"
#include <NGIN/Editor/Session.hpp>
#include <NGIN/IO/FileView.hpp>
#include <NGIN/Platform/Input.hpp>
#include <memory>
#include <string>

namespace NGIN::Editor
{
    struct Source
    {
        std::string name;
        SceneFiles files;
        Pipeline pipeline;
    };

    struct Row
    {
        UInt64 id;
        UIntSize depth;
        std::string name;
    };

    struct OpenScene
    {
        explicit OpenScene(const Source& source);
        IO::FileView storage;
        Assets::PackView pack;
        Session session;
        Containers::Vector<Row> rows;
        World::Snapshot edit;
        void Refresh();
    };

    enum class Action
    {
        None, Select, Project, Save, Reload, Undo, Redo, Play, Pause, Step, Grid, Frame, Matrix, Field,
        Reset, Close, SaveFirst, Discard, Cancel
    };

    struct Control
    {
        Action action{};
        UInt64 id{};
        Viewport box{};
        bool enabled{true};
    };

    // The host owns the lifetime of the authoring session. Only Play constructs
    // an ECS world. No command, camera or widget is serialized into that world.
    class Controller
    {
    public:
        explicit Controller(Containers::Vector<Source> projects);
        void Resize(UInt32 width, UInt32 height);
        void Update(const Platform::InputFrame& input, F64 dt);
        void Invoke(Action action, UInt64 id = 0);
        [[nodiscard]] auto Snapshot() const -> const World::Snapshot&;
        [[nodiscard]] auto Pivot() const -> Math::Vector3D;
        [[nodiscard]] auto Properties() const -> Fields;
        [[nodiscard]] auto Title() const -> std::string;
        [[nodiscard]] auto Playing() const -> bool { return bool(m_play); }
        [[nodiscard]] auto Hit(Math::Vector2D point) const -> Control;
        [[nodiscard]] auto Scene() const -> const OpenScene& { return *m_scene; }
        [[nodiscard]] auto Document() const -> const Session& { return m_scene->session; }
        [[nodiscard]] auto ActiveField() const -> int { return m_field; }
        [[nodiscard]] auto Typed() const -> std::string_view { return m_typed; }
        [[nodiscard]] auto Prompt() const -> bool { return m_pending != Action::None; }
        [[nodiscard]] auto Generation() const -> UInt64 { return m_generation; }
        [[nodiscard]] auto HierarchyCapacity() const -> UIntSize;
        static constexpr UIntSize ProjectCapacity = 3;

        Containers::Vector<Source> sources;
        UIntSize active{}, scroll{}, projectScroll{};
        Containers::Vector<Control> controls;
        Camera camera;
        Viewport viewport{};
        Math::Vector2D mouse{};
        float width{}, height{}, scale{1};
        bool quit{}, paused{}, grid{true}, matrix{};
        std::string message;

    private:
        void Open(UIntSize index);
        void Layout();
        void Focus();
        void Abort();
        void StartDrag(Axis axis, int field);
        void Drag();
        auto Finish() -> bool;
        void Keyboard(const Platform::InputFrame& input);
        void PlayFrame(const Platform::InputFrame& input, F64 dt);
        auto Apply(Session::Result result) -> bool;

        std::unique_ptr<OpenScene> m_scene;
        std::unique_ptr<World::World> m_play;
        World::Snapshot m_frame;
        Camera m_editCamera;
        bool m_editGrid{};
        UInt64 m_playTarget{};
        UInt64 m_generation{};
        Action m_pending{};
        UIntSize m_target{};
        Math::Vector2D m_from{};
        Math::Vector3D m_pivot{};
        Math::AffineMatrix3D m_parent{}, m_local{};
        Fields m_fields{};
        Axis m_axis{};
        int m_field{-1};
        bool m_scrub{}, m_held{}, m_step{};
        std::string m_typed;
    };
}
