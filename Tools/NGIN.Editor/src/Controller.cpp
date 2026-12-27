#include "Controller.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>

namespace NGIN::Editor
{
    namespace
    {
        using Key = Platform::Key;
        using Math::Vector2D;
        using Math::Vector3D;

        auto Path(const std::filesystem::path& path) -> IO::Path
        {
            const auto utf8 = path.generic_u8string();
            return IO::Path(std::string_view(reinterpret_cast<const char*>(utf8.data()), utf8.size()));
        }

        auto Load(IO::FileView& file, const std::filesystem::path& path) -> Assets::PackView
        {
            if (!file.Open(Path(path))) throw std::runtime_error("Cannot map pack " + path.string());
            auto pack = Assets::PackView::Open(file.Data());
            if (!pack) throw std::runtime_error(std::string(pack.error()));
            return *pack;
        }

        auto Hierarchy(const Scene::Document& document) -> Containers::Vector<Row>
        {
            using Children = Containers::Vector<const Scene::Object*>;
            Containers::FlatHashMap<UInt64, Children> children;
            for (const auto& object : document.objects) children[object.parent].PushBack(&object);
            struct Level { UInt64 parent; UIntSize index; };
            Containers::Vector<Level> stack;
            stack.PushBack({0, 0});
            Containers::Vector<Row> rows(document.objects.Size());
            while (stack.Size())
            {
                auto& level = stack[stack.Size() - 1];
                const auto* list = children.GetPtr(level.parent);
                if (!list || level.index == list->Size())
                {
                    stack.PopBack();
                    continue;
                }
                const auto& object = *(*list)[level.index++];
                auto name = std::string(object.Name());
                if (name.empty()) name = std::format("{} {}", object.mesh.value ? "Mesh" : "Group", object.id);
                rows.PushBack({object.id, stack.Size() - 1, std::move(name)});
                stack.PushBack({object.id, 0});
            }
            return rows;
        }
    }

    OpenScene::OpenScene(const Source& source) : pack(Load(storage, source.files.pack))
    {
        if (auto r = session.Open(Path(source.files.scene), pack); !r) throw std::runtime_error(r.error().CStr());
        rows = Hierarchy(session.Document());
        // Transform commands never change membership or draw order.
        for (const auto& object : session.Document().objects)
            if (object.mesh.value) edit.objects.PushBack({object.id, object.mesh, {}, {}});
        std::ranges::sort(edit.objects, {}, &World::Instance::id);
        Refresh();
        if (edit.objects.Size()) (void)session.Select(edit.objects[0].id);
    }

    void OpenScene::Refresh()
    {
        for (auto& instance : edit.objects)
            instance.previous = instance.current = session.WorldTransform(instance.id).value();
    }

    Controller::Controller(Containers::Vector<Source> projects) : sources(std::move(projects))
    {
        if (!sources.Size()) throw std::runtime_error("No scene products supplied");
        Resize(1408, 832);
        Open(0);
    }

    auto Controller::Title() const -> std::string
    {
        const auto name = Document().Document().Name();
        return name.empty() ? sources[active].files.scene.filename().string() : std::string(name);
    }

    auto Controller::Snapshot() const -> const World::Snapshot&
    {
        return m_play ? m_frame : m_scene->edit;
    }

    auto Controller::Properties() const -> Fields
    {
        const auto* object = Document().Find(Document().Selected());
        return object ? Inspect(object->local, matrix) : Fields{};
    }

    auto Controller::Pivot() const -> Vector3D
    {
        if (auto pose = Document().WorldTransform(Document().Selected())) return pose->Translation();
        return {};
    }

    void Controller::Open(UIntSize index)
    {
        auto next = std::make_unique<OpenScene>(sources[index]);
        m_scene = std::move(next);
        ++m_generation;
        active = index;
        matrix = false;
        scroll = 0;
        camera = {.orthographic = sources[index].pipeline == Pipeline::TwoD, .yaw = .17, .pitch = .24};
        camera.Frame(viewport, Snapshot(), m_scene->pack);
        Layout();
    }

    void Controller::Resize(UInt32 w, UInt32 h)
    {
        if (!w || !h) return;
        scale = std::min({1.f, w / 1030.f, h / 720.f});
        width = w / scale;
        height = h / scale;
        viewport = {232, 104, width - 528., height - 136.};
        if (m_scene) Layout();
    }

    auto Controller::HierarchyCapacity() const -> UIntSize
    {
        return static_cast<UIntSize>((height - 332) / 34);
    }

    void Controller::Layout()
    {
        controls.Clear();
        const auto add = [&](Action action, F64 x, F64 y, F64 w, F64 h, bool enabled = true, UInt64 id = 0) {
            controls.PushBack({action, id, {x, y, w, h}, enabled});
        };
        const double center = width * .5, right = width - 296.;
        if (Prompt())
        {
            const double y = height * .5 + 29;
            add(Action::Cancel, center - 183, y, 88, 34);
            add(Action::Discard, center - 4, y, 86, 34);
            add(Action::SaveFirst, center + 92, y, 92, 34);
            return;
        }
        const auto& doc = Document();
        const bool edit = !Playing();
        add(Action::Save, 148, 13, 80, 34, edit);
        add(Action::Undo, 250, 13, 34, 34, edit && doc.CanUndo());
        add(Action::Redo, 288, 13, 34, 34, edit && doc.CanRedo());
        add(Action::Play, center - 89, 13, 88, 34);
        add(Action::Pause, center + 5, 13, 36, 34, Playing());
        add(Action::Step, center + 47, 13, 36, 34, Playing());
        add(Action::Reload, 186, 72, 26, 26, edit);
        const auto& rows = m_scene->rows;
        for (UIntSize i = scroll; i < std::min(scroll + HierarchyCapacity(), rows.Size()); ++i)
            add(Action::Select, 9, 112 + (i - scroll) * 34, 214, 32, edit, rows[i].id);
        for (UIntSize i = projectScroll; i < std::min(projectScroll + ProjectCapacity, sources.Size()); ++i)
            add(Action::Project, 9, height - 177 + (i - projectScroll) * 36, 214, 34, edit, i);
        add(Action::Grid, right - 116, 68, 34, 28);
        add(Action::Frame, right - 76, 68, 58, 28);
        if (!doc.Selected()) return;
        const auto properties = Properties();
        add(Action::Matrix, right + 179, 179, 58, 26, edit);
        add(Action::Reset, right + 244, 179, 34, 26, edit);
        const unsigned count = properties.matrix ? 12 : 9;
        for (unsigned i = 0; i < count; ++i)
            add(Action::Field, right + 16 + (i % 3) * 90, 244 + (i / 3) * 70, 84, 32, edit, i);
    }

    auto Controller::Hit(Vector2D point) const -> Control
    {
        for (const auto& control : controls)
            if (control.box.Contains(point)) return control;
        return {};
    }

    auto Controller::Apply(Session::Result result) -> bool
    {
        if (!result)
        {
            message = result.error().CStr();
            return false;
        }
        m_scene->Refresh();
        message.clear();
        return true;
    }

    void Controller::Focus()
    {
        const auto* item = Document().Find(Document().Selected());
        camera.Frame(viewport, Snapshot(), m_scene->pack, item && item->mesh.value ? item->id : 0);
    }

    void Controller::Invoke(Action action, UInt64 id)
    {
        auto& doc = m_scene->session;
        if (Prompt())
        {
            if (action == Action::Cancel) { m_pending = {}; Layout(); return; }
            if (action != Action::Discard && action != Action::SaveFirst) return;
            if (action == Action::SaveFirst && !Apply(doc.Save())) return;
            action = m_pending;
            id = m_target;
            m_pending = {};
        }
        else
        {
            if (action == Action::Close && Playing()) Invoke(Action::Play);
            if (action == Action::Close && doc.Editing() && !Finish()) return;
            if (action == Action::Project && id == active) return;
            if ((action == Action::Close || action == Action::Project || action == Action::Reload) && doc.Dirty())
            {
                m_pending = action;
                m_target = id;
                message.clear();
                Layout();
                return;
            }
        }

        if (action == Action::Play)
        {
            if (m_play)
            {
                m_play.reset();
                m_frame = {};
                camera = m_editCamera;
                grid = m_editGrid;
            }
            else
            {
                if (doc.Editing()) return;
                m_editCamera = camera;
                m_editGrid = grid;
                m_playTarget = doc.Selected();
                if (!m_playTarget && m_scene->edit.objects.Size()) m_playTarget = m_scene->edit.objects[0].id;
                m_play = std::make_unique<World::World>(doc.Document());
                m_frame = m_play->Extract();
            }
            message.clear();
            paused = m_step = false;
        }
        else if (action == Action::Grid) grid = !grid;
        else if (action == Action::Frame) Focus();
        else if (Playing())
        {
            if (action == Action::Pause) paused = !paused;
            if (action == Action::Step) paused = m_step = true;
        }
        else
        {
            switch (action)
            {
            case Action::Close: quit = true; break;
            case Action::Reload:
            case Action::Project:
                try { Open(action == Action::Project ? id : active); message.clear(); }
                catch (const std::exception& e) { message = e.what(); }
                break;
            case Action::Save: Apply(doc.Save()); break;
            case Action::Undo: if (doc.CanUndo()) Apply(doc.Undo()); break;
            case Action::Redo: if (doc.CanRedo()) Apply(doc.Redo()); break;
            case Action::Select: Apply(doc.Select(id)); break;
            case Action::Matrix: matrix = !matrix; break;
            case Action::Reset: Apply(doc.SetLocal({})); break;
            case Action::Field: StartDrag(Axis::None, int(id)); break;
            default: break;
            }
        }
        Layout();
    }

    void Controller::Abort()
    {
        if (Document().Editing()) Apply(m_scene->session.Cancel());
        m_axis = Axis::None;
        m_field = -1;
        m_typed.clear();
        m_held = m_scrub = false;
        Layout();
    }

    void Controller::StartDrag(Axis axis, int field)
    {
        auto& doc = m_scene->session;
        if (!doc.Selected() || !Apply(doc.BeginEdit())) return;
        const auto& object = *doc.Find(doc.Selected());
        m_axis = axis;
        m_field = field;
        m_pivot = Pivot();
        m_parent = object.parent ? *doc.WorldTransform(object.parent) : Math::AffineMatrix3D{};
        m_from = mouse;
        m_local = object.local;
        m_fields = Properties();
        m_scrub = false;
        m_held = true;
        m_typed.clear();
    }

    void Controller::Drag()
    {
        auto& doc = m_scene->session;
        if (m_axis != Axis::None)
        {
            const auto delta = camera.Drag(viewport, m_pivot, m_axis, m_from, mouse, m_parent);
            if (!delta) { message = "Cannot move this axis under a singular parent"; return; }
            auto local = m_local;
            local.SetTranslation(local.Translation() + *delta);
            Apply(doc.Preview(local));
        }
        else
        {
            const double dx = mouse.X() - m_from.X();
            if (std::abs(dx) < 3 && !m_scrub) return;
            m_scrub = true;
            const auto speed = !m_fields.matrix && m_field >= 3 && m_field < 6 ? .5 : .01;
            auto next = Replace(m_local, m_fields, m_field, m_fields.values[m_field] + dx * speed);
            if (next) Apply(doc.Preview(*next));
            else message = next.error().CStr();
        }
    }

    auto Controller::Finish() -> bool
    {
        auto& doc = m_scene->session;
        if (!m_typed.empty())
        {
            double number{};
            const auto end = m_typed.data() + m_typed.size();
            const auto r = std::from_chars(m_typed.data(), end, number);
            if (r.ec != std::errc{} || r.ptr != end || !std::isfinite(number))
            {
                message = "Enter a finite number or press Escape";
                return false;
            }
            auto next = Replace(m_local, m_fields, m_field, number);
            if (!next) { message = next.error().CStr(); return false; }
            if (!Apply(doc.Preview(*next))) return false;
        }
        if (!Apply(doc.Commit())) return false;
        m_axis = Axis::None;
        m_field = -1;
        m_held = m_scrub = false;
        m_typed.clear();
        Layout();
        return true;
    }

    void Controller::Keyboard(const Platform::InputFrame& input)
    {
        if (input.PressesOverflowed()) { Abort(); message = "Too many keys, edit canceled"; return; }
        for (auto key : input.Presses())
        {
            if (key == Key::Enter || key == Key::Tab)
            {
                const auto next = m_field + 1;
                if (Finish() && key == Key::Tab)
                {
                    StartDrag(Axis::None, next % (Properties().matrix ? 12 : 9));
                    m_held = false;
                }
                return;
            }
            if (key == Key::Backspace && !m_typed.empty()) m_typed.pop_back();
            if (key == Key::Delete) m_typed.clear();
            if (m_typed.size() >= 28) continue;
            if (key >= Key::Digit0 && key <= Key::Digit9) m_typed += char('0' + int(key) - int(Key::Digit0));
            if (key == Key::Period || key == Key::Comma) m_typed += '.';
            if (key == Key::Minus) m_typed += '-';
            if (key == Key::E) m_typed += 'e';
        }
    }

    void Controller::PlayFrame(const Platform::InputFrame& input, F64 dt)
    {
        const auto direction = [&](Key plus, Key minus) {
            return input.focused ? double(input.Down(plus)) - double(input.Down(minus)) : 0.;
        };
        const auto velocity = Vector3D{direction(Key::Right, Key::Left), direction(Key::Up, Key::Down),
                                       direction(Key::S, Key::W)};
        if (m_playTarget && !m_play->SetVelocity(m_playTarget, velocity))
            throw std::runtime_error("Play object disappeared");
        m_play->SetPaused(paused);
        if (m_step) m_play->Step();
        else m_play->Advance(std::min(dt, .1));
        m_step = false;
        m_frame = m_play->Extract();
    }

    void Controller::Update(const Platform::InputFrame& input, F64 dt)
    {
        const auto pressed = [&](Key k) { return input.Pressed(k); };
        const auto down = [&](Key k) { return input.Down(k); };
        mouse = Vector2D{input.mouseX / scale, input.mouseY / scale};
        if (input.quit && !Prompt()) { Invoke(Action::Close); return; }
        if (!input.focused && Document().Editing()) { Abort(); return; }
        if (Prompt())
        {
            if (pressed(Key::Escape)) Invoke(Action::Cancel);
            else if (pressed(Key::MouseLeft)) Invoke(Hit(mouse).action);
            return;
        }
        if (Document().Editing())
        {
            if (pressed(Key::Escape)) { Abort(); return; }
            if (m_held)
            {
                Drag();
                if (!down(Key::MouseLeft))
                {
                    m_held = false;
                    if (m_axis != Axis::None || m_scrub) Finish();
                }
                return;
            }
            const bool shortcut = down(Key::Control) && (pressed(Key::S) || pressed(Key::Z) || pressed(Key::Y));
            if (!pressed(Key::MouseLeft) && !pressed(Key::F5) && !shortcut)
            {
                Keyboard(input);
                return;
            }
            if (!Finish()) return;
        }
        if (pressed(Key::F5) || (Playing() && pressed(Key::Escape))) Invoke(Action::Play);
        else if (Playing() && pressed(Key::Space)) Invoke(Action::Pause);
        else if (Playing() && pressed(Key::F6)) Invoke(Action::Step);
        else if (down(Key::Control))
        {
            if (pressed(Key::S)) Invoke(Action::Save);
            if (pressed(Key::Y) || (down(Key::Shift) && pressed(Key::Z))) Invoke(Action::Redo);
            else if (pressed(Key::Z)) Invoke(Action::Undo);
        }
        else if (pressed(Key::F)) Invoke(Action::Frame);
        else if (pressed(Key::G)) Invoke(Action::Grid);
        else if (pressed(Key::Escape)) Invoke(Action::Select);
        if (Playing()) PlayFrame(input, dt);
        if (pressed(Key::MouseLeft))
        {
            auto control = Hit(mouse);
            if (control.action != Action::None)
            {
                if (control.enabled) Invoke(control.action, control.id);
                if (m_held && !down(Key::MouseLeft)) m_held = false;
                return;
            }
            if (viewport.Contains(mouse) && !Playing())
            {
                const auto axis = Document().Selected() ? camera.HitAxis(viewport, Pivot(), mouse) : Axis::None;
                if (axis != Axis::None && down(Key::MouseLeft)) StartDrag(axis, -1);
                else Invoke(Action::Select, camera.Pick(viewport, mouse, Snapshot(), m_scene->pack));
            }
        }
        if (viewport.Contains(mouse))
        {
            if (input.wheel) camera.Zoom(input.wheel);
            const auto delta = Vector2D{input.deltaX / scale, input.deltaY / scale};
            if (down(Key::MouseMiddle) || (camera.orthographic && down(Key::MouseRight))) camera.Pan(viewport, delta);
            else if (down(Key::MouseRight)) camera.Orbit(delta);
        }
        else if (mouse.X() < 232 && input.wheel)
        {
            const bool projects = mouse.Y() >= height - 229;
            auto& first = projects ? projectScroll : scroll;
            const auto count = projects ? int(sources.Size()) - int(ProjectCapacity)
                                        : int(m_scene->rows.Size()) - int(HierarchyCapacity());
            first = std::clamp(int(first) - int(input.wheel), 0, std::max(0, count));
            Layout();
        }
    }
}
