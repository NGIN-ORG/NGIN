#include "Controller.hpp"
#include "PostPanel.hpp"

#include <algorithm>
#include <cmath>

namespace NGIN::Editor
{
    namespace
    {
        auto Room(float size, float stride) -> UIntSize
        {
            return UIntSize(std::max(0.f, std::floor(size / stride)));
        }
    }

    void Controller::Resize(UInt32 w, UInt32 h)
    {
        if (!w || !h) return;
        auto& b = desktop.windows[host].bounds;
        b.width = w;
        b.height = h;
        Reflow();
    }

    void Controller::UseWindow(int index)
    {
        host = index;
        Reflow();
    }

    auto Controller::Capacity(Panel panel) const -> UIntSize
    {
        const auto h = Area(panel).h;
        if (panel == Panel::Tree) return Room(h - 46, 28);
        if (panel == Panel::Projects) return Room(h - (jobs.Enabled() ? 43 : 9), 33);
        return Room(h - 46, AssetRowHeight());
    }

    auto Controller::AssetRowHeight() const -> float
    {
        const auto p = Area(Panel::Assets);
        return p.h >= 344 && p.w >= 208 ? 69.f : 43.f;
    }

    auto Controller::Showing(Panel panel) const -> bool
    {
        const auto group = desktop.GroupOf(panel);
        const auto owner = desktop.HostOf(panel);
        if (group < 0 || owner < 0 || desktop.nodes[group].active != panel) return false;
        const auto maximized = desktop.windows[owner].maximized;
        return maximized < 0 || maximized == group;
    }

    auto Controller::HierarchyCapacity() const -> UIntSize { return Capacity(Panel::Tree); }

    auto Controller::InspectMesh() const -> UInt64
    {
        if (camera.orthographic || (overlay != Overlay::Levels && overlay != Overlay::Overdraw)) return 0;
        if (!Showing(Panel::Details)) return 0;
        const auto* object = Document().Find(Document().Selected());
        return object ? object->mesh.value : 0;
    }

    void Controller::Reflow()
    {
        if (!landscapeTools)
        {
            desktop.Hide(Panel::Landscape);
            if (m_drag.action == Action::Surface || m_drag.action == Action::Timeline) m_drag = {};
            if (land.plan.draft || land.paintScene) land = {};
        }
        if (UIntSize(host) >= desktop.windows.size()) host = 0;
        ui.buttons.clear();
        ui.toolbarEnd = 348;
        layout = desktop.Arrange(host);
        scale = layout.scale;
        width = layout.width;
        height = layout.height;
        controls.Clear();
        panels.assign(desktop.Slots(), Rect{});
        viewport = {};
        const auto add = [&](Action action, float x, float y, float w, float h, bool enabled = true, UInt64 id = 0) {
            controls.PushBack({action, id, {x, y, w, h}, enabled});
        };
        for (int i = 0; i < int(desktop.nodes.size()); ++i)
        {
            const auto r = layout.areas[i];
            if (r.w <= 0) continue;
            const auto& group = desktop.nodes[i];
            if (!group.Group())
            {
                const auto bar = layout.bars[i];
                add(Action::DividerDrag, bar.x, bar.y, bar.w, bar.h, true, i);
                continue;
            }
            const auto tab = std::min(124.f, (r.w - TabTools) / float(group.tabs.Size()));
            for (UIntSize j = 0; j < group.tabs.Size(); ++j)
                add(Action::Tab, r.x + j * tab, r.y, tab, TabHeight, true, UInt64(group.tabs[j]));
            const auto activeTab = UInt64(group.active);
            add(host ? Action::DockBack : Action::Float, r.x + r.w - TabTools, r.y, TabButton, TabHeight, true, activeTab);
            add(Action::Maximize, r.x + r.w - 2*TabButton, r.y, TabButton, TabHeight, true, activeTab);
            add(Action::Hide, r.x + r.w - TabButton, r.y, TabButton, TabHeight, true, activeTab);
            panels[int(group.active)] = {r.x, r.y + TabHeight, r.w, r.h - TabHeight};
        }

        const auto v = Area(Panel::View);
        if (v.w > 0) viewport = m_sceneViewport = {v.x, v.y + 38., v.w, v.h - 38.};
        if (!m_scene) return;
        const auto center = width * .5f;
        if (Prompt())
        {
            controls.Clear();
            if (host) return;
            const float y = height * .5f + 29;
            add(Action::Cancel, center - 183, y, 88, 34);
            add(Recovering() ? Action::ForgetDraft : Action::Discard, center - 12, y, 90, 34);
            add(Recovering() ? Action::OpenCopy : Action::SaveFirst, center + 86, y, 98, 34);
            return;
        }
        const auto& doc = Document();
        if (tintOwner && (tintOwner != doc.Selected() || !doc.Find(tintOwner)->mesh.value)) tintOwner = 0;
        const bool edit = !Playing();
        if (!host)
        {
            add(Action::EditMenu, 98, 7, 45, 34);
            add(Action::WindowMenu, 144, 7, 76, 34);
            ui.ToolbarControls(*this);
            if (!ui.HistoryControls(*this))
            {
                const auto assetPage = studio.mesh && Showing(Panel::Inspector);
                add(assetPage ? Action::SaveAssets : Action::Save, 234, 8, 34, 32, edit);
                add(assetPage ? Action::UndoAsset : Action::Undo, 272, 8, 31, 32, edit &&
                    (assetPage ? Scene().recipes.CanUndo() : doc.CanUndo()));
                add(assetPage ? Action::RedoAsset : Action::Redo, 304, 8, 31, 32, edit &&
                    (assetPage ? Scene().recipes.CanRedo() : doc.CanRedo()));
            }
            add(Action::Palette, width - (Playing() ? 327 : 250), 8, 142, 32);
            add(Action::Play, width - (Playing() ? 175 : 98), 8, 84, 32);
            if (Playing())
            {
                add(Action::Pause, width - 84, 8, 33, 32);
                add(Action::Step, width - 47, 8, 33, 32);
            }
        }
        if (v.w)
        {
            for (int i = 0; i < 3; ++i) add(Action::Mode, v.x + 6 + 34*i, v.y + 4, 32, 30, edit, i);
            add(Action::Snap, v.x + 117, v.y + 4, 34, 30, edit);
            if (camera.orthographic && v.w >= 310) add(Action::TileBrush, v.x + 158, v.y + 4, 64, 30, edit);
            if (!camera.orthographic && v.w >= (previewAvailable ? 380 : 310))
                add(Action::PostInspector, v.x + v.w - (previewAvailable ? 219 : 147), v.y + 4, 63, 30, edit);
            if (previewAvailable && (!camera.orthographic || v.w >= 380))
                add(Action::Preview, v.x + v.w - 151, v.y + 4, 67, 30);
            add(Action::Grid, v.x + v.w - 79, v.y + 4, 34, 30);
            add(Action::Frame, v.x + v.w - 42, v.y + 4, 34, 30);
        }
        ListControls();
        if constexpr (HasLandscapeWorkspace)
            if (landscapeTools) LandscapeControls();
        if (const auto p = Area(Panel::Details); p.w && p.h >= 80)
        {
            const auto* obj = doc.Find(doc.Selected());
            const auto col = (p.w - 20) / 3;
            for (int i = 0; i < 6; ++i)
            {
                const auto active = (i == 1 || i == 2) ? !camera.orthographic && obj && obj->mesh.value :
                                    (i != 5 || InspectMesh());
                add(i == 5 ? (previewLit ? Action::Preview : Action::Freeze) : Action::Overlay,
                    p.x + 10 + col * (i%3), p.y + 9 + 31 * (i / 3), col - 2, 29, previewLit || active, i);
            }
            if (previewLit && supportsSunViews && p.h >= 114)
            {
                const auto half = (p.w - 20) / 2;
                add(Action::Overlay, p.x + 10, p.y + 71, half - 2, 29, true, UInt64(PreviewView::SunVisibility));
                add(Action::Overlay, p.x + 10 + half, p.y + 71, half - 2, 29, true, UInt64(PreviewView::SunCascades));
            }
            if (!previewLit && p.h >= 114)
            {
                const bool held = capture.passes.Size() != 0;
                add(Action::CaptureGraph, p.x + 10, p.y + 73, p.w - (held ? 92 : 20), 28,
                    held || capture.requested || Snapshot().objects.Size());
                if (held)
                {
                    add(Action::PassStep, p.x + p.w - 79, p.y + 73, 33, 28, capture.selected > 0);
                    add(Action::PassStep, p.x + p.w - 43, p.y + 73, 33, 28, capture.selected + 1 < capture.passes.Size(), 1);
                }
            }
        }
        if (const auto area = Area(Panel::Inspector); area.w && studio.mesh) AssetControls(area);
        else if (area.w && post.open) PostControls(area);
        else if (area.w && lighting.open) LightControls(area);
        else if (const auto p = Area(Panel::Inspector); p.w && doc.Selected())
        {
            const auto fields = Properties();
            const bool fixed = doc.AtFixedOrigin(doc.Selected());
            const auto rows = fields.matrix ? 4u : 3u;
            const auto material = doc.Find(doc.Selected())->mesh.value != 0;
            const float pickerHeight = tintOwner ? 140.f : 0.f;
            inspectorLimit = std::max(0.f, (material ? 334.f : 230.f) + rows * 65 + pickerHeight +
                                           (m_scene->prefabRoot ? 81.f : 0.f) - p.h);
            inspectorOffset = std::clamp(inspectorOffset, 0.f, inspectorLimit);
            const auto x = p.x + 14, y = p.y - inspectorOffset;
            const auto field = [&](Action action, float a, float b, float w, float h, bool enabled, UInt64 id = 0) {
                if (b >= p.y && b + h <= p.y + p.h) add(action, a, b, w, h, enabled, id);
            };
            field(Action::Rename, x, y + 10, p.w - 28, 32, edit);
            field(Action::Parent, x, y + 46, p.w - 28, 24, edit && doc.Find(doc.Selected())->parent);
            if (Playing()) field(Action::KeepPose, x + p.w - 120, y + 83, 92, 25, paused);
            else
            {
                field(Action::Matrix, x + p.w - 120, y + 83, 58, 25, true);
                field(Action::Reset, x + p.w - 58, y + 83, 30, 25, !fixed);
            }
            const auto stride = (p.w - 24) / 3;
            for (unsigned i = 0; i < rows * 3; ++i)
                field(Action::Field, x + (i % 3) * stride, y + 140 + (i / 3) * 65,
                      stride - 4, 30, edit && !fixed, i);
            const auto base = y + 160 + rows * 65;
            field(Action::Assign, x, base, p.w - 66, 42, edit && !fixed);
            field(Action::ClearMesh, x + p.w - 58, base, 30, 42, edit && !fixed && doc.Find(doc.Selected())->mesh.value);
            if (material)
            {
                field(Action::Tint, x, base + 48, p.w - 28, 27, edit);
                const auto width = (p.w - 24) / 4;
                for (unsigned i = 0; i < 4; ++i)
                    field(Action::Field, x + i * width, base + 82, width - 4, 30, edit, 12 + i);
                const auto tab = (p.w - 24) / 3;
                for (UInt64 i = 1; i <= 3; ++i)
                    field(Action::Author, x + (i-1)*tab, base + 125 + pickerHeight, tab - 4, 28, edit, i);
                if (tintOwner)
                {
                    if (m_tintDrag.action == Action::None) tintPicker.Read(doc.Find(tintOwner)->tint);
                    field(Action::Saturation, x, base + 124, p.w - 54, 100, edit);
                    field(Action::Hue, x + p.w - 45, base + 124, 17, 100, edit);
                    field(Action::Opacity, x, base + 234, p.w - 28, 16, edit);
                }
            }
            if (m_scene->prefabRoot)
            {
                const auto top = base + (material ? 170 : 67) + pickerHeight;
                const auto enable = edit && m_scene->prefabSource;
                field(Action::SourceObject, x, top, p.w-28, 27, enable);
                field(Action::RefreshLink, x, top+30, stride-4, 29, enable);
                field(Action::RevertLink, x+stride, top+30, stride-4, 29, enable);
                field(Action::Unlink, x+stride*2, top+30, stride-4, 29, edit);
            }
        }
        if (menu != Action::None && menuHost == host) MenuControls();
    }

    void Controller::ListControls()
    {
        const bool edit = !Playing();
        const auto list = [&](Panel panel, Action action, UIntSize& offset, UIntSize count, float top, float step,
                              const auto& value, bool enabled) {
            const auto r = Area(panel);
            if (!r.w) return;
            const auto capacity = Capacity(panel);
            offset = std::min(offset, count > capacity ? count - capacity : 0);
            for (UIntSize i = offset; i < std::min(offset + capacity, count); ++i)
                controls.PushBack({action, value(i), {r.x + 6., r.y + top + (i - offset) * step, r.w - 12., step - 1.}, enabled});
        };
        const auto find = [&](Panel panel, bool expanded) {
            const auto r = Area(panel);
            if (!r.w) return;
            const auto id = UInt64(panel);
            const auto x = expanded ? r.x + 8. : r.x + r.w - 135.;
            const auto canImport = panel == Panel::Assets && r.w >= 210 && sources[active].files.assetInputs.Size();
            const auto reserve = canImport ? 68. : 0.;
            controls.PushBack({Action::Find, id, {x, r.y + 6., expanded ? r.w - 16. - reserve : 30., 28}, edit});
            if (panel == Panel::Tree ? expanded : !m_scene->assetFilter.empty())
                controls.PushBack({Action::ClearFind, id, {r.x + r.w - 36. - reserve, r.y + 6., 28, 28}, edit});
            if (canImport)
                controls.PushBack({m_scene->imported.Size() ? Action::ReloadAssets : Action::Reimport,
                                   0, {r.x + r.w - 71., r.y + 6., 63, 28}, true});
        };
        const auto tree = Area(Panel::Tree);
        const bool searching = m_search == Panel::Tree || !m_scene->treeFilter.empty();
        find(Panel::Tree, searching);
        find(Panel::Assets, true);
        if (const auto r = tree; r.w && !searching)
        {
            controls.PushBack({Action::Create, 0, {r.x + 8., r.y + 6., std::min(78., r.w - 143.), 28}, edit});
            const auto selected = Document().Selected();
            const auto editable = edit && selected && !Document().AtFixedOrigin(selected);
            controls.PushBack({Action::Duplicate, 0, {r.x + r.w - 103., r.y + 6., 30, 28}, editable});
            controls.PushBack({Action::Delete, 0, {r.x + r.w - 71., r.y + 6., 30, 28}, editable});
            controls.PushBack({Action::Reload, 0, {r.x + r.w - 39., r.y + 6., 30, 28}, edit});
        }
        list(Panel::Tree, Action::Select, scroll, m_scene->visibleRows.Size(), 41, 28,
             [&](UIntSize i) { return m_scene->rows[m_scene->visibleRows[i]].id; }, true);
        if (tree.w && m_scene->treeFilter.empty())
            for (auto i = scroll; i < std::min(scroll + HierarchyCapacity(), m_scene->visibleRows.Size()); ++i)
            {
                const auto& row = m_scene->rows[m_scene->visibleRows[i]];
                if (!row.branch) continue;
                const double x = tree.x + 7 + 15. * std::min<UIntSize>(row.depth, 6);
                controls.PushBack({Action::Fold, row.id, {x, tree.y + 41. + (i - scroll)*28, 17, 27}, true});
            }
        if (jobs.page == JobPage::Projects)
            list(Panel::Projects, Action::Project, projectScroll, sources.Size(), jobs.Enabled() ? 39 : 5, 33,
                 [](UIntSize i) { return i; }, edit);
        if (const auto p = Area(Panel::Projects); p.w && jobs.Enabled())
        {
            const auto button = [&](JobAction choice, double x, double y, double w, bool enabled = true) {
                controls.PushBack({Action::ProjectJob, UInt64(choice), {p.x + x, p.y + y, w, 27}, enabled});
            };
            const auto target = !sources[active].files.manifest.empty();
            if (jobs.page == JobPage::Projects)
                button(JobAction::Open, 6, 5, p.w - 12, target || jobs.state != JobState::Idle);
            else
            {
                button(JobAction::Back, 6, 5, 47);
                if (jobs.page == JobPage::Actions)
                {
                    constexpr JobAction actions[]{JobAction::Validate, JobAction::Cook, JobAction::Build,
                                                  JobAction::Launch, JobAction::Package, JobAction::Output};
                    const auto column = (p.w - 10.) / 3;
                    for (int i = 0; i < 6; ++i)
                    {
                        const bool enabled = actions[i] == JobAction::Output ? jobs.state != JobState::Idle :
                            target && !jobs.Running();
                        button(actions[i], 7 + (i % 3) * column, 39 + (i / 3) * 32, column - 4, enabled);
                    }
                }
                else
                {
                    if (jobs.Running()) button(JobAction::Stop, p.w - 55, 5, 49, jobs.state == JobState::Running);
                    const auto column = (p.w - 10.) / 3;
                    button(JobAction::Earlier, 7, p.h - 31, column - 4, jobs.offset + 1 < jobs.lines.size());
                    button(JobAction::Later, 7 + column, p.h - 31, column - 4, jobs.offset != 0);
                    button(JobAction::Tail, 7 + 2 * column, p.h - 31, column - 4, jobs.offset != 0);
                }
            }
        }
        const auto step = AssetRowHeight();
        list(Panel::Assets, Action::Asset, assetScroll, m_scene->visibleMeshes.Size(), 41, step,
             [&](UIntSize i) { return m_scene->visibleMeshes[i]; }, edit);
        const auto assets = Area(Panel::Assets);
        if (assets.w >= 192)
            for (auto i = assetScroll; i < std::min(assetScroll + Capacity(Panel::Assets), m_scene->visibleMeshes.Size()); ++i)
            {
                const auto mesh = m_scene->visibleMeshes[i];
                if (m_scene->meshUses.Contains(mesh))
                    controls.PushBack({Action::AssetUse, mesh, {assets.x + assets.w - 54.,
                                       assets.y + 41. + (i - assetScroll) * step + (step - 27.) / 2., 44, 26}, edit});
            }
    }

    void Controller::LightControls(Rect p)
    {
        using enum LightItem;
        const auto lights = LightPreview();
        const bool edit = !Playing();
        controls.PushBack({Action::Author, 0, {p.x+p.w-75, p.y+8, 63, 28}, edit});
        // Collapse large rigs to one switch per circuit, sorted by authored ID.
        std::vector<unsigned> circuits;
        for (const auto& light : lights) circuits.push_back(light.circuit);
        std::ranges::sort(circuits);
        circuits.erase(std::unique(circuits.begin(), circuits.end()), circuits.end());
        const auto door = SingleDoor(Document().Document());
        const auto rows = [&](bool emit) {
            float y = p.y + 64 - inspectorOffset;
            const auto row = [&](std::initializer_list<LightItem> items) {
                if (emit && y >= p.y + 60 && y + 28 <= p.y + p.h)
                {
                    const auto w = (p.w - 24 - (items.size()-1)*4) / items.size();
                    auto x = p.x + 12;
                    for (auto item : items)
                    {
                        const bool enabled = edit && (item != Add || lights.size() < Scene::MaxLights) &&
                            ((item != Previous && item != Next) || lights.size() > 1);
                        controls.PushBack({Action::LightControl, UInt64(item), {x, y, w, 28}, enabled});
                        x += w + 4;
                    }
                }
                y += 32;
            };
            if (supportsRendering && previewLit)
            {
                if (supportsSurfaceGI || supportsStreamLighting) row({Cache, Probes, Direct});
                if (indirectMask & PreviewBit(PreviewIndirect::DDGI)) row({Hybrid, DDGI, SplitRC});
                else if (indirectMask & PreviewBit(PreviewIndirect::Hybrid)) row({Hybrid});
                const auto model = previewRendering.surface.model;
                if (previewRendering.indirect == PreviewIndirect::Surface && model != Scene::SurfaceModel::Default &&
                    previewLighting != PreviewLighting::Direct && previewLighting != PreviewLighting::Ambient)
                {
                    row({SurfaceOptions});
                    if (lighting.surfaceOpen && model == Scene::SurfaceModel::Patches)
                    {
                        row({PatchOriginal, PatchSpatial, PatchStable});
                        row({Rays2, Rays4, Rays8});
                        row({History32, History64, History96});
                        row({LiveGI, SettleGI});
                    }
                    else if (lighting.surfaceOpen)
                    {
                        row({Batches4, Batches8, Batches32});
                        row({Slices1, Slices8, Slices16});
                    }
                }
                row({NoAA, Spatial, Quality, SSAA});
                if (supportsLights)
                {
                    row({Coverage, Resolution});
                    row({SmallMap, MediumMap, LargeMap});
                }
                row({ApplyRendering});
            }
            else if (supportsSurfaceGI && previewLit) row({Surface, Direct});
            if (door) row({Door});
            for (UIntSize i = 0; i < circuits.size(); i += 2)
            {
                const auto item = LightItem(unsigned(Switch) + circuits[i]);
                if (i + 1 < circuits.size()) row({item, LightItem(unsigned(Switch) + circuits[i+1])});
                else row({item});
            }
            if (lights.empty()) row({Add});
            else
            {
                y += 10;
                row({Previous,Next});
                row({Enabled, Spot, Shadow});
                row({Intensity});
                row({Range});
                row({Radius});
                row({Circuit});
                row({X,Y,Z});
                row({Red,Green,Blue});
                if (lights[lighting.Index(lights)].spot)
                {
                    row({AimX,AimY,AimZ});
                    row({Inner,Outer});
                }
                row({Add,Remove});
            }
            return y - p.y + inspectorOffset + 8;
        };
        inspectorLimit = std::max(0.f, rows(false) - p.h);
        inspectorOffset = std::clamp(inspectorOffset, 0.f, inspectorLimit);
        rows(true);
    }

    void Controller::PostControls(Rect p)
    {
        using enum PostItem;
        const bool edit = !Playing(), live = previewLit && supportsPostProcessing;
        const bool automatic = PostPreview().automatic;
        controls.PushBack({Action::Author, 0, {p.x+p.w-75, p.y+8, 63, 28}, edit});
        // Measure the same rows we will draw so collapsing metering, resizing a
        // floating window or undoing an automatic exposure edit clamps scrolling.
        const auto rows = [&](bool emit) {
            float y = p.y + 60 - inspectorOffset;
            const auto row = [&](std::initializer_list<PostItem> items, bool advanced = false) {
                const auto count = float(items.size());
                const auto w = (p.w - 24 - (count-1)*4) / count;
                auto x = p.x + 12;
                const auto start = y;
                if (!advanced && !PostSection(*items.begin()).empty()) y += 24;
                if (emit && start >= p.y + 60 && y + 30 <= p.y + p.h)
                {
                    for (auto item : items)
                    {
                        const auto enabled = edit && (item != Freeze || (live && (automatic || freezeExposure)));
                        controls.PushBack({advanced ? Action::PostInspector : Action::PostControl,
                                           advanced ? 1u : UInt64(item), {x, y, w, 30}, enabled});
                        x += w + 4;
                    }
                }
                y += 34;
            };
            row({Natural, Canopy, Night});
            row({AgX, ACES2, Neutral});
            row({Classic, Interior});
            if (live) row({Manual, Automatic, Freeze});
            else row({Manual, Automatic});
            row({Exposure});
            if (automatic)
            {
                row({Center}, true);
                if (post.advanced)
                {
                    row({Center, Uniform});
                    row({MinEV});
                    row({MaxEV});
                    row({SpeedUp});
                    row({SpeedDown});
                    row({LowPercent});
                    row({HighPercent});
                    row({Deadband});
                }
            }
            row({Temperature});
            row({Tint});
            row({Contrast});
            row({Saturation});
            row({Bloom});
            row({Vignette});
            row({Reset});
            if (live)
            {
                row({Normal, Histogram});
                row({FalseColor, Calibration});
            }
            return y - p.y + inspectorOffset + 8;
        };
        inspectorLimit = std::max(0.f, rows(false) - p.h);
        inspectorOffset = std::clamp(inspectorOffset, 0.f, inspectorLimit);
        rows(true);
    }

    void Controller::MenuControls()
    {
        float y = 46;
        const auto start = controls.Size();
        const auto append = [&](Action action, UInt64 id = 0) {
            const auto* command = commands.Binding(action, id);
            if (!command) return;
            const auto enabled = commands.Reason(*this, *command).empty();
            controls.PushBack({action, id, {menu == Action::WindowMenu ? 144. : 94., y, MenuWidth, 31}, enabled, true});
            y += 31;
        };
        if (ui.path.empty() && menu == Action::WindowMenu)
        {
            for (int i = 0; i < PanelCount; ++i)
                if (Panel(i) != Panel::Landscape || landscapeTools) append(Action::Show, i);
            append(Action::PostInspector);
            append(Action::LightInspector);
            y += 6;
            if (landscapeTools) append(Action::Arrange, UInt64(Arrangement::Terrain));
            append(Action::Arrange, UInt64(Arrangement::Rendering));
            append(Action::ResetLayout);
            y += 6;
            append(Action::SaveLayout);
            append(Action::RecallLayout);
        }
        else if (ui.path.empty())
        {
            append(Action::Create);
            append(Action::Rename);
            append(Action::Duplicate);
            append(Action::Instantiate);
            if (sources.Size() > 1)
            {
                append(Action::CopySource);
                append(Action::PasteLink);
            }
            append(Action::Delete);
            append(Action::Parent);
            append(Action::Reload);
            append(Action::ReloadAssets);
            append(Action::Reimport);
        }
        ui.MenuControls(*this, y);
        if (controls.Size() > start)
        {
            const auto& last = controls[controls.Size() - 1].box;
            const double factor = std::min(1., (height-56.) / (last.y+last.height-46.));
            for (auto j = start; j < controls.Size(); ++j)
            {
                auto& box = controls[j].box;
                box.y = 46 + factor * (box.y - 46);
                box.height *= factor;
            }
        }
    }
}
