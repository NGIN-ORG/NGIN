#pragma once

#include "Transform.hpp"
#include "TintPicker.hpp"
#include "Docking.hpp"
#include "Viewport.hpp"
#include "Workspace.hpp"
#include "ProjectJobs.hpp"
#include "Commands.hpp"
#include "ExtensionHost.hpp"
#include "ExtensionUI.hpp"
#include "AssetRecipes.hpp"
#include "LightPanel.hpp"
#include "WorldTools.hpp"
#include "Palette.hpp"
#include <NGIN/Containers/FlatHashMap.hpp>
#include <NGIN/Editor/Session.hpp>
#include <NGIN/Editor/PreviewQuery.hpp>
#include <NGIN/Platform/Input.hpp>
#include <NGIN/Scene/PostProcessing.hpp>
#include <chrono>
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
        bool branch{};
    };

    struct OpenScene
    {
        explicit OpenScene(const Source& source);
        // Editor owns a snapshot. Keeping the cook output mapped prevents atomic replacement on Windows.
        Containers::Vector<Byte> storage;
        Assets::PackView pack;
        AssetRecipes recipes;
        [[nodiscard]] auto Raw() const -> std::span<const Byte> { return {storage.data(), storage.Size()}; }
        Session session;
        Containers::Vector<Row> rows;
        World::Snapshot edit;
        Containers::Vector<UInt64> meshes;
        Containers::FlatHashMap<UInt64, std::string> imported;
        Containers::FlatHashMap<UInt64, bool> folded;
        Containers::Vector<UIntSize> visibleRows;
        Containers::Vector<UInt64> visibleMeshes;
        Containers::FlatHashMap<UInt64, UIntSize> meshUses;
        std::string treeFilter, assetFilter, prefabProject;
        void Filter();
        UInt64 structure{}, prefabRoot{}, prefabSource{};
        void Refresh();
        auto ReloadAssets(const Source& source, bool reimport) -> UIntSize;
        [[nodiscard]] auto MeshName(UInt64 id) const -> std::string;
        void Rebuild();
    };

    enum class Action
    {
        None, Select, Project, Save, Reload, Undo, Redo, Play, Pause, Step, Grid, Frame, Matrix, Field,
        Reset, Close, SaveFirst, Discard, Cancel,
        Tab, DividerDrag, Float, Maximize, Hide, WindowMenu, Show, SaveLayout, RecallLayout, Arrange, ResetLayout, DockBack,
        Create, Duplicate, Delete, Rename, Parent, Asset, Assign, ClearMesh,
        Tint, Saturation, Hue, Opacity,
        Instantiate, SourceObject, RefreshLink, RevertLink, Unlink,
        Mode, Snap, EditMenu, Brush, Radius, Wind, Surface, Timeline, AddKey, RemoveKey, Route, ReloadAssets,
        Overlay, Freeze, Preview, TerrainMode, MapOrigin, MapCamera, Strength, Angle, Reimport,
        Fold, Find, ClearFind, KeepPose, TileBrush, CopySource, PasteLink, CaptureGraph, PassStep, AssetUse, ProjectJob,
        OpenCopy, ForgetDraft, Palette, ReloadShaders, Author, AdjustAsset, UndoAsset, RedoAsset, SaveAssets, BakeAssets,
        PostInspector, PostControl, LightInspector, LightControl, WorldTool, Count
    };

    enum class Tool { Move, Rotate, Scale };

    struct Control
    {
        Action action{};
        UInt64 id{};
        Viewport box{};
        bool enabled{true};
        bool popup{};
        bool extension{};
    };

    // The host owns the lifetime of the authoring session. Only Play constructs
    // an ECS world. No command, camera or widget is serialized into that world.
    class Controller
    {
    public:
        explicit Controller(Containers::Vector<Source> projects);
        CommandRegistry commands;
        ExtensionHost extensions;
        // The conventional ngin product includes the workspace. Minimal hosts
        // can omit it at composition time, keeping world services and picking.
#if defined(NGIN_EDITOR_WITHOUT_LANDSCAPE)
        static constexpr bool HasLandscapeWorkspace = false;
#else
        static constexpr bool HasLandscapeWorkspace = true;
#endif
        bool landscapeTools{HasLandscapeWorkspace};
        void EnableLandscape(bool enabled);
        Palette palette;
        AssetInspector studio;
        LightTools lighting;
        [[nodiscard]] auto LightPreview() const -> std::span<const Scene::Light>;
        struct PostTools
        {
            bool open{}, advanced{};
            Scene::PostProcessing preview{};
        } post;
        [[nodiscard]] auto PostPreview() const -> const Scene::PostProcessing&;
        [[nodiscard]] auto AuthorMesh() const -> UInt64;
        [[nodiscard]] auto ExtensionMesh() const -> UInt64
        {
            return m_chooseAsset && asset ? asset : AuthorMesh();
        }
        [[nodiscard]] auto Unsaved() const -> bool { return Document().Dirty() || Scene().recipes.Dirty() || extensions.Dirty(); }
        void EditAsset(UInt64 mesh, AssetRecipe recipe);
        void AssetAction(Action action, UInt64 id);
        void EnableRecovery();
        [[nodiscard]] auto Recovering() const -> bool { return m_pending == Action::OpenCopy; }
        [[nodiscard]] auto RecoveryConflict() const -> bool { return m_recoveryConflict; }
        void Resize(UInt32 width, UInt32 height);
        void UseWindow(int index);
        void Reflow();
        void Update(const Platform::InputFrame& input, F64 dt);
        void Invoke(Action action, UInt64 id = 0);
        [[nodiscard]] auto Snapshot() const -> const World::Snapshot&;
        [[nodiscard]] auto Pivot() const -> Math::Vector3D;
        [[nodiscard]] auto Properties() const -> Fields;
        [[nodiscard]] auto Title() const -> std::string;
        [[nodiscard]] auto LastTransformCommit() const -> std::chrono::steady_clock::time_point { return m_lastCommit; }
        [[nodiscard]] auto Playing() const -> bool { return bool(m_play); }
        [[nodiscard]] auto NeedsContinuousFrames() const -> bool
        {
            return Playing() || land.running || PointerCaptured() || speedHint > 0 || Document().Editing() || Dragging() ||
                   ui.Animate(*this) || ((m_hover.action != Action::None || m_hover.extension) && tip.label.empty());
        }
        [[nodiscard]] auto PointerCaptured() const -> bool { return m_pointer != Pointer::Idle || ui.Captured(); }
        [[nodiscard]] auto Hit(Math::Vector2D point) const -> Control;
        [[nodiscard]] auto Scene() const -> const OpenScene& { return *m_scene; }
        [[nodiscard]] auto Document() const -> const Session& { return m_scene->session; }
        [[nodiscard]] auto ActiveField() const -> int { return m_field; }
        [[nodiscard]] auto Typed() const -> std::string_view { return m_typed; }
        [[nodiscard]] auto Prompt() const -> bool { return m_pending != Action::None; }
        [[nodiscard]] auto Generation() const -> UInt64 { return m_generation; }
        [[nodiscard]] auto HierarchyCapacity() const -> UIntSize;
        [[nodiscard]] auto Capacity(Panel panel) const -> UIntSize;
        [[nodiscard]] auto AssetRowHeight() const -> float;
        [[nodiscard]] auto Showing(Panel panel) const -> bool;
        [[nodiscard]] auto InspectMesh() const -> UInt64;
        [[nodiscard]] auto SceneViewport() const -> Viewport { return m_sceneViewport; }
        enum class Overlay { Scene, Levels, Overdraw, Motion, Bounds };
        Overlay overlay{};
        bool frozen{};
        bool previewAvailable{}, previewLit{}, flying{};
        PreviewView previewView{};
        PreviewLighting previewLighting{};
        PreviewRendering previewRendering{};
        unsigned indirectMask{};
        bool supportsRendering{};
        bool supportsStreamLighting{}, supportsSunViews{};
        bool landscapeSupported{true};
        PreviewWeather previewWeather{};
        bool supportsWeather{};
        bool supportsPostProcessing{}, freezeExposure{};
        bool supportsLights{}, supportsSurfaceGI{};
        unsigned postDebug{};
        PreviewDiagnostics previewStats{};
        std::chrono::steady_clock::time_point lastEditAccepted{};
        double lastLandscapePresentMs{-1};
        std::array<float,2> streamExtent{};
        bool pinnedView{};
        Camera pinnedCamera{};
        [[nodiscard]] auto Streaming() const -> bool { return previewLit && streamExtent[0] > 0; }
        PreviewPick previewPick{};
        PreviewPlay previewPlay{};
        PreviewStop previewStop{};
        bool projectPlayRequired{};
        void* previewContext{};
        PreviewHit previewHit{};
        [[nodiscard]] auto Pick(Math::Vector2D point) -> UInt64;
        float (*groundHeight)(float, float, const NGIN::Scene::Landscape&){};
        F64 flightSpeed{8};
        Camera frozenCamera;
        Viewport frozenViewport;
        [[nodiscard]] auto Selected(UInt64 id) const -> bool;
        [[nodiscard]] auto CursorShape() const -> Platform::Cursor;
        [[nodiscard]] auto Dragging() const -> bool { return m_drag.action != Action::None; }
        [[nodiscard]] auto Naming() const -> bool { return m_naming; }
        [[nodiscard]] auto Searching() const -> Panel { return m_search; }
        [[nodiscard]] auto Area(Panel panel) const -> Rect
        {
            return UIntSize(panel) < panels.size() ? panels[int(panel)] : Rect{};
        }
        Desktop desktop;
        ExtensionUI ui;
        friend class ExtensionUI;
        std::filesystem::path layoutBookmark;
        bool bookmarkAvailable{}, replaceWindows{};
        Editor::Layout layout;
        std::vector<Rect> panels;
        int host{}, inputHost{}, menuHost{};
        Action menu{};
        Drop drop;
        Tool tool{};
        bool snap{}, draggingTab{};
        struct Hint
        {
            std::string label, shortcut, reason;
            Viewport anchor;
        } tip;
        struct Context
        {
            struct Item { std::string label, shortcut, command, arguments; };
            std::vector<Item> items;
            Rect bounds;
            int host{-1}, selected{-1};
            UInt64 generation{}, revision{}, object{}, asset{};
            [[nodiscard]] auto Row(int index) const -> Rect;
            [[nodiscard]] auto Hit(Math::Vector2D point) const -> int;
        } context;
        F64 speedHint{};
        UIntSize assetScroll{};
        float inspectorOffset{}, inspectorLimit{}, detailsOffset{}, detailsLimit{};
        UInt64 tintOwner{};
        TintPicker tintPicker;
        UInt64 asset{}, dragRow{};
        bool tileBrush{}, erasing{};
        Containers::Vector<Session::Tile> tiles;
        [[nodiscard]] auto HoverTile() const -> Utilities::Optional<Session::Tile>;
        Containers::Vector<UInt64> selection;
        struct LandscapeTools
        {
            UInt64 brush{};
            float radius{3}, strength{.25f}, extent{64};
            Scene::Biome biome{Scene::Biome::Meadow};
            Scene::Tree species{Scene::Tree::Spruce};
            float treeScale{1};
            UInt64 nextTree{1}, grabbed{};
            Math::Vector2D grabOffset{};
            [[nodiscard]] auto BrushRadius() const -> float { return brush == 5 ? treeScale : radius; }
            Math::Vector2D center{};
            F64 tick{};
            bool running{}, paintScene{};
            Scene::Landscape preview;
            WorldTools::Plan plan;
        } land;
        [[nodiscard]] auto MapPoint(Viewport box, Math::Vector2D pixel) const -> Math::Vector2D;
        [[nodiscard]] auto PaintInScene() const -> bool;
        [[nodiscard]] auto TerrainHit(Math::Vector2D pixel) const -> Utilities::Optional<Math::Vector2D>;
        [[nodiscard]] auto Ground(F32 x, F32 z) const -> F32;
        [[nodiscard]] auto SurfacePreview() const -> const Scene::Landscape&;
        [[nodiscard]] auto PlanPreview(bool validOnly = false) const -> const Scene::Landscape&;
        [[nodiscard]] auto TrackLength() const -> F64;
        void Seek(F64 tick);

        Containers::Vector<Source> sources;
        ProjectJobs jobs;
        UIntSize active{}, scroll{}, projectScroll{};
        Containers::Vector<Control> controls;
        Camera camera;
        Viewport viewport{};
        Math::Vector2D mouse{};
        float width{}, height{}, scale{1};
        bool quit{}, paused{}, grid{true}, matrix{}, reloadShaders{}, shaderReloadAvailable{};
        std::string message;
        struct Metrics
        {
            struct Pass { std::string name; double us{-1}; };
            UInt64 draws{}, uploadBytes{};
            UInt64 mesh{}, visible{}, tested{}, maxLevel{};
            Containers::Vector<Pass> passes;
        } metrics;
        // Own only display values. Record callbacks, handles and transient
        // resources expire as soon as the captured frame retires.
        struct CapturedGraph
        {
            struct Use
            {
                std::string name, access;
                UIntSize first{}, last{};
                bool transient{};
            };
            struct Pass
            {
                std::string name, queue;
                F64 us{-1};
                UIntSize waits{}, barriers{};
                Containers::Vector<UIntSize> dependencies;
                Containers::Vector<Use> uses;
            };
            bool requested{};
            UIntSize selected{};
            UInt64 frame{}, logical{}, physical{};
            Containers::Vector<Pass> passes;
        } capture;

    private:
        friend class SceneCommands;
        friend class ScenePreview;
        friend class CommandRegistry;
        friend void RegisterHostCommands(CommandRegistry&);
        void Execute(Action action, UInt64 id);
        UInt64 m_documentSerial{};
        bool m_chooseAsset{};
        bool m_commandFailed{};
        void Open(UIntSize index, bool recovered = false);
        void RecoveryChoice(Action action);
        bool m_recovery{}, m_recoveryBlocked{}, m_recoveryConflict{};
        std::chrono::steady_clock::time_point m_lastCommit{};
        void ProjectLink(Action action);
        std::string m_sourceProject;
        UInt64 m_sourceObject{};
        void ListControls();
        void MenuControls();
        void LandscapeControls();
        void PlanControls(Rect panel);
        void PlanCommand(WorldTools::Button button);
        void PlanStamp(Math::Vector2D point);
        void Propose(Scene::Landscape next);
        void AssetControls(Rect area);
        void PostControls(Rect area);
        void LightControls(Rect area);
        void LightInput(Control hit, bool held);
        void LightSlide(bool finish, bool cancel);
        void PostInput(Control hit, bool held, bool reset);
        void PostSlide(bool finish, bool cancel, bool reset = false);
        void LandscapeCommand(Action action, UInt64 id);
        void CameraCommand(Action action, UInt64 id);
        void Stamp(Math::Vector2D point);
        void StampTree(Math::Vector2D point);
        void PaintLandscape(bool finish, bool cancel);
        void PaintTiles(bool finish, bool cancel);
        Utilities::Optional<Session::Tile> m_lastTile;
        bool m_tileOverflow{};
        void Select(UInt64 id, bool extend);
        auto Interact(const Platform::InputFrame& input) -> bool;
        enum class Pointer { Idle, Fly, Orbit, Pan, Context };
        Pointer m_pointer{};
        bool m_travelled{};
        Control m_targetControl{}, m_hover{}, m_click{};
        F64 m_dwell{};
        Math::Vector2D m_pressPoint{}, m_clickPoint{};
        std::chrono::steady_clock::time_point m_clickTime{};
        auto Navigate(const Platform::InputFrame& input, F64 dt) -> bool;
        void OpenContext(Control target, Math::Vector2D point);
        auto ContextInput(const Platform::InputFrame& input) -> bool;
        void Hover(const Platform::InputFrame& input, F64 dt);
        auto DoubleClick(Control target, const Platform::InputFrame& input) -> bool;
        [[nodiscard]] auto Placement(UInt64 mesh, Math::Vector2D point) const -> std::string;
        auto NameInput(const Platform::InputFrame& input) -> bool;
        void PlaceAsset(UInt64 mesh, Math::Vector2D point);
        void EditCommand(Action action, UInt64 id);
        Control m_drag;
        Math::Vector2D m_grab{};
        bool m_moved{}, m_naming{}, m_replace{}, m_continuousStroke{};
        Panel m_search{Panel::Count};
        Viewport m_sceneViewport{};
        void Focus();
        void Abort();
        void StartDrag(Axis axis, int field);
        void Drag();
        auto Finish() -> bool;
        void Keyboard(const Platform::InputFrame& input);
        void PlayFrame(const Platform::InputFrame& input, F64 dt);
        void ProjectFrame(const Platform::InputFrame& input, bool begin, float elapsed = 0);
        [[nodiscard]] auto PlayPose(UInt64 id) const -> Utilities::Optional<Math::AffineMatrix3D>;
        auto Apply(Session::Result result) -> bool;

        std::unique_ptr<OpenScene> m_scene;
        std::unique_ptr<World::World> m_play;
        World::Snapshot m_frame;
        Camera m_editCamera;
        bool m_editGrid{};
        UInt64 m_playTarget{};
        Containers::Vector<UInt64> m_editSelection;
        UInt64 m_generation{};
        Action m_pending{};
        UIntSize m_target{};
        Math::Vector2D m_from{};
        Math::Vector3D m_pivot{};
        Math::AffineMatrix3D m_local{};
        F64 m_rotation{};
        Math::Vector2D m_last{};
        Fields m_fields{};
        Scene::Tint m_tint{};
        Control m_tintDrag;
        TintPicker m_beforeTint;
        Axis m_axis{};
        int m_field{-1};
        bool m_scrub{}, m_held{}, m_step{};
        std::string m_typed;
    };
}
