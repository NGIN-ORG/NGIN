#include "../src/Viewport.hpp"
#include <NGIN/IO/FileView.hpp>

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace NGIN;
    using namespace Editor;
    using namespace Math;

    constexpr Viewport Area{173, 64, 900, 600};
    constexpr Vector2D Center{623, 364};

    void Check(bool success, const char* message)
    {
        if (!success) throw std::runtime_error(message);
    }

    auto Position(const Camera& camera, Vector3D point) -> Vector2D
    {
        const auto pixel = camera.Project(Area, point);
        Check(pixel.has_value(), "Expected a projected point");
        return *pixel;
    }

    void Navigation(bool ortho)
    {
        Camera camera{.orthographic = ortho};
        Check(Area.Contains(Vector2D{173, 64}) && !Area.Contains(Vector2D{1073, 64}) &&
              !Area.Contains(Vector2D{623, 664}), "Viewport bounds");
        Check(!camera.Project({}, camera.focus), "Projected into a collapsed viewport");
        Check(!camera.Project(Area, camera.Origin() * 2.0), "Projected behind the eye");
        Check(Distance(Position(camera, camera.focus), Center) < 1e-8, "Offset viewport center");

        const auto old = camera.Origin();
        camera.Orbit(Vector2D{35, 40});
        Check((old == camera.Origin()) == ortho, "Orbit mode");
        const auto pivot = camera.focus;
        const Vector2D drag{14, -27};
        camera.Pan(Area, drag);
        Check(Distance(Position(camera, pivot), Center + drag) < 1e-8, "Pan must follow the cursor");
        camera.Zoom(1);
        Check(camera.distance < 6 && Distance(Position(camera, pivot), Center) > Length(drag), "Zoom direction");
        camera.Zoom(-1);
        Check(std::abs(camera.distance - 6) < 1e-8, "Inverse zoom");

        const auto underCursor = Position(camera, pivot);
        camera.ZoomAt(Area, underCursor, 3);
        Check(Distance(Position(camera, pivot), underCursor) < 1e-8, "Zoom drifted away from cursor");
        camera.ZoomAt(Area, underCursor, -3);
        const auto eye = camera.Origin();
        camera.Fly(Vector2D{64, -10}, {}, 0);
        Check(Distance(camera.Origin(), eye) < 1e-10, "Free look must rotate around eye");
        camera.Fly({}, Vector3D{0, 0, 1}, 20);
        Check(std::abs(Distance(camera.Origin(), eye) - (ortho ? 0 : 20)) < 1e-10, "Flight distance");

        // Match GPU clip coordinates after subtracting the double camera origin.
        camera.focus = Vector3D{1e12, .5, -1e12};
        const auto world = camera.focus + Vector3D{.125, .375, .25};
        const auto point = world - camera.Origin();
        const auto clip = camera.ViewProjection(Area) * Vector4F{point.X(), point.Y(), point.Z(), 1};
        const auto pixel = Center + Vector2D{450.0 * clip.X() / clip.W(), -300.0 * clip.Y() / clip.W()};
        Check(Distance(Position(camera, world), pixel) < .001, "Camera-relative clip coordinates");
    }

    void Picking(const Assets::PackView& pack, bool ortho)
    {
        Camera camera{.orthographic = ortho, .yaw = 0, .pitch = 0};
        World::Snapshot scene;
        // Very different local Z scales must leave the nearest hit unchanged.
        scene.objects.PushBack({.id = 3, .mesh = {101},
            .current = AffineMatrix3D{1, 0, 0, 0, 0, 1, 0, -.5, 0, 0, 100, -1}});
        scene.objects.PushBack({.id = 6, .mesh = {101},
            .current = AffineMatrix3D{-2, .2, 0, -.1, 0, .5, 0, -.25, 0, 0, .01, 1}});
        scene.objects.PushBack({.id = 8, .mesh = {101},
            .current = AffineMatrix3D{1, 0, 0, 0, 0, 1, 0, -.5, 0, 0, 1, 8}});
        Check(camera.Pick(Area, Center, scene, pack) == 6, "Nearest mirrored quad on shared triangle edge");
        const auto point = TransformPoint(scene.objects[1].current, Vector3D{-.39, .87, 0});
        Check(camera.Pick(Area, Position(camera, point), scene, pack) == 6, "Second indexed triangle");
        Check(!camera.Pick(Area, Vector2D{100, 364}, scene, pack), "Outside viewport");
        Check(!camera.Pick(Area, Vector2D{200, 80}, scene, pack), "Empty space");
        scene.objects[1].current(2, 3) = -2;
        Check(camera.Pick(Area, Center, scene, pack) == (ortho ? 6 : 3),
              "Picking must honor 2D painter order and 3D depth testing");
        scene.objects[1].current(0, 0) = 0;
        Check(camera.Pick(Area, Center, scene, pack) == 3, "Degenerate triangles must not mask a hit");

        World::Snapshot grove;
        grove.objects.PushBack({.id = 9, .mesh = {102}});
        Check(camera.Frame(Area, grove, pack, 9), "Frame tree");
        Check(std::abs(camera.focus.Y() - 1.6) < 1e-6, "Framing must use mesh bounds");
        Check(camera.Pick(Area, Center, grove, pack) == 9, "Tree crown");
        Check(!camera.Pick(Area, Position(camera, Vector3D{.65, 2.9, 0}), grove, pack),
              "Empty corner of the tree bounding box");
        const auto center = camera.focus;
        Check(!camera.Frame(Area, grove, pack, 10) && camera.focus == center, "Missing selection changed focus");
        Check(!camera.Frame({}, grove, pack), "Framed a collapsed viewport");

        grove.objects.PushBack({.id = 12, .mesh = {101}});
        grove.objects[1].current(0, 3) = 12;
        constexpr Viewport narrow{25, 49, 175, 530};
        camera.Orbit(Vector2D{45, 28});
        Check(camera.Frame(narrow, grove, pack), "Frame all");
        for (auto world : {Vector3D{-.8, .8, -.8}, Vector3D{0, 3.2, 0}, Vector3D{12.5, 0, 0}})
        {
            const auto pixel = camera.Project(narrow, world);
            Check(pixel && narrow.Contains(*pixel), "Frame all must account for aspect ratio and depth");
        }
        const auto trunk = camera.Project(narrow, Vector3D{0, .42, 0});
        Check(trunk && camera.Pick(narrow, *trunk, grove, pack) == 9, "Orbit and pick with viewport offset");
    }

    void Translation(bool ortho)
    {
        Camera camera{.orthographic = ortho};
        const Vector3D pivot{.28, .4, -.1};
        const AffineMatrix3D parent{0, -3, .1, 100, -2, 0, 0, -5, .2, .3, .5, 15};
        const auto handles = camera.Handles(Area, pivot);
        constexpr std::array axes{Axis::X, Axis::Y, Axis::Z};
        for (UIntSize i = 0; i < axes.size(); ++i)
        {
            const auto& handle = handles[i];
            if (ortho && i == 2)
            {
                Check(handle.axis == Axis::None && !camera.Drag(Area, pivot, Axis::Z, Center, Center),
                      "Orthographic depth handle");
                continue;
            }
            Check(handle.axis == axes[i], "Expected axis handle");
            Check(std::abs(Distance(handle.start, handle.end) - 70) < 1e-7, "Axis handle length");
            Check(camera.HitAxis(Area, pivot, handle.end) == handle.axis, "Axis hit testing");
            auto direction = Vector3D{};
            direction[i] = handle.length;
            Check(Distance(Position(camera, pivot + direction), handle.end) < 1e-7, "Projected axis endpoint");
            const auto from = Position(camera, pivot + direction * .3);
            const auto to = Position(camera, pivot + direction * 1.3);
            const auto delta = camera.Drag(Area, pivot, handle.axis, from, to, parent);
            Check(delta && Distance(TransformDirection(parent, *delta), direction) < 1e-7,
                  "Parent-local drag under shear and reflection");
        }
        auto singular = parent;
        singular(0, 2) = singular(1, 2) = singular(2, 2) = 0;
        Check(!camera.Drag(Area, pivot, Axis::X, Center, handles[0].end, singular), "Singular parent accepted");
        Check(camera.HitAxis(Area, pivot, Vector2D{0, 0}) == Axis::None, "Hit outside viewport");
        camera.Zoom(2);
        const auto zoomed = camera.Handles(Area, pivot);
        Check(std::abs(Distance(zoomed[0].start, zoomed[0].end) - 70) < 1e-7 &&
              zoomed[0].length < handles[0].length, "Gizmo screen size must survive zoom");
    }
}

int main(int argc, char** argv)
try
{
    Check(argc == 2, "Expected a cooked pack");
    IO::FileView file;
    Check(file.Open(IO::Path(argv[1])).has_value(), "Cannot map viewport fixture");
    const auto pack = Assets::PackView::Open(file.Data());
    Check(pack.has_value(), "Invalid viewport fixture");
    for (bool ortho : {false, true})
    {
        Navigation(ortho);
        Picking(*pack, ortho);
        Translation(ortho);
    }
    std::cout << "Viewport camera, indexed picking and parent-local translation passed\n";
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
