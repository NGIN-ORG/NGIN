# Render a cooked scene

The [2D player](../../Examples/Engine.Scene/Engine.2D.nginproj) and
[3D player](../../Examples/Engine.Scene/Engine.3D.nginproj) select different
renderers and cook the same [asset sources](../../Examples/Engine.Scene/content/).
Each package embeds its own offline shader bundle. Either can be omitted from a
product, and both can link into one process. A host supplies the graphics device,
camera, immutable instances and color target. The libraries have no dependency
on a scene document, ECS world, window, or platform backend.

## Select a pipeline

Add one package to the product's `Uses` section and choose a graphics provider
as described in [NGIN.Graphics](ngin-graphics.md).

```xml
<Uses>
  <Package Name="NGIN.Renderer.2D" Version="0.1" />
  <Package Name="NGIN.Graphics.Backend.Vulkan" Version="0.1" />
</Uses>
```

| Package | Header under `NGIN/Renderer/` | Factory | CMake target |
| --- | --- | --- | --- |
| [NGIN.Renderer.2D](../../Packages/NGIN.Renderer.2D/) | `TwoD.hpp` | `Create2D` | `NGIN::Renderer::TwoD` |
| [NGIN.Renderer.3D](../../Packages/NGIN.Renderer.3D/) | `ThreeD.hpp` | `Create3D` | `NGIN::Renderer::ThreeD` |

Both expose [NGIN.Renderer](../../Packages/NGIN.Renderer/include/NGIN/Renderer/Pipeline.hpp),
[NGIN.Assets](ngin-assets.md) and NGIN.RenderGraph. DXC runs on the build
machine. The providers supported here are Vulkan and Direct3D 12.

- **2D** draws textured triangles in submission order, using point sampling
  and premultiplied blending. Supply straight-alpha RGBA8 textures and an
  orthographic camera. This path allocates no depth target.
- **3D** draws depth-tested textured triangles. A transient D32Float target clears
  to zero and uses greater-or-equal depth testing. Supply a reversed-Z
  perspective camera. The v1 pack stores XYZ UV vertices. The shader derives
  flat face normals in camera-relative world space and uses fixed directional
  and hemispherical lighting.

## Record a frame

The abbreviated example uses a host `Require` helper to propagate failures
from `Graphics::Result<T>`. Open a validated `Assets::PackView` as described
in [Cook and read an asset pack](ngin-assets.md). Mesh 101 references the
checkerboard. Selecting mesh 102 with `Create3D` loads the tree and its palette.

```cpp
#include <NGIN/Renderer/TwoD.hpp>
#include <NGIN/Math/Projection.hpp>

using namespace NGIN;
const std::array meshes{Assets::AssetId{101}};
auto uploads = Require(device.Record());
auto pipeline = Require(Renderer::Create2D(device, uploads, format, pack, meshes));
Require(device.Submit(Require(uploads.Close())));

// Each frame, import the acquired or offscreen texture in its actual state.
RenderGraph::Graph graph;
Require(graph.Import(color, initial));
const auto view = Math::Orthographic(-2.f, 2.f, -2.f, 2.f, .1f, 16.f,
                                     Math::Handedness::Right, Math::ClipDepthRange::OneToZero);
const std::array instances{Renderer::Instance{1, meshes[0],
    Math::AffineMatrix3F{1, 0, 0, 0, 0, 1, 0, -.5f, 0, 0, 1, -2}}};
Require(pipeline->AddPasses(graph, {color, width, height}, view, instances));
```

The camera and model matrices are row-major and act on column vectors.
Use `Math::RelativeToOrigin<float>` to subtract a double-precision origin
before narrowing large world transforms. Use the same origin for the view.
An instance ID identifies the source object for diagnostics. Mesh IDs select
resident geometry. Adjacent runs of one mesh share an indexed instanced draw.
The renderer copies one matrix palette per run from a single frame upload.

Set `instance.material = {.95f, .6f, .25f, .5f}` to multiply the sampled
RGBA by a warm tint at half opacity. These four straight factors default to
one. Values outside [0,1] and non-finite values fail before graph recording.
Each instance packs the factors into the implicit fourth row of its affine
matrix. Changing the material alone keeps the same draw and 64-byte stride.
2D premultiplies the result for blending. 3D uses an 8×8 ordered coverage
mask on the final alpha. Discarded pixels leave depth untouched. This
approximates cutout fades and shows a stipple at fractional opacity.

By default the renderer clears the color target, including for an empty
instance span. Set `Renderer::Target::preserve` to `true` to draw over a
background such as an editor grid. Supply initialized color through a prior
graph pass or a defined import. The 3D pipeline clears its own depth in a
separate pass when preserving color.

Final color access is `ColorAttachment`. Add game-specific passes to the
graph before compiling. An overlay declares `{color, Graphics::Access::ColorAttachment,
true}` and calls `BeginRendering` with `preserve = true`. For presentation,
append a live pass declaring `Access::Present`, execute and present once.
For capture, copy an offscreen target to a readback buffer, transition it to
`HostRead` and wait for completion. The [reference test](../../Packages/NGIN.Renderer/tests/Offscreen.cpp)
uses a graph-local texture and reads every pixel.

### Multiple views and frame inspection

Use `AddViews` for several cameras sharing resident geometry. Each
`Renderer::View` has its own target, view-projection matrix, instance span
and optional diagnostic name. The pipeline snapshots the complete family
before adding passes. Give any host-managed temporal history its own key
per camera. No previous-frame state is held by the pipeline.

```cpp
const std::array views{
    Renderer::View{{left, width, height}, cameraA, instances, "Left"},
    Renderer::View{{right, width, height}, cameraB, instances, "Right"}};
const Renderer::Workload work = Require(pipeline->AddViews(graph, views));
```

`work` reports views, instances, indexed draws and palette upload bytes
before graph culling. Supply `Target::format` for imported targets when
their descriptor is known. The pipeline checks graph-local format and
extent through `Graph::Describe`. The compiled `Plan::TextureLifetimes`
lists live transient descriptions, reusable physical slots and inclusive
first and last scheduled pass indices. Passes can run concurrently on
different queues. Use slot assignment to identify actual reuse. Use
`Plan::PassTimings` with the submitted queue points and drained device
timestamps for measured GPU intervals.

To supply custom 3D lighting, pass `Create3DWithFragment` an offline
`ShaderCompiler::Shader` for the active API. The factory checks its
resource bindings against the 3D pipeline. Match the
[vertex outputs](../../Packages/NGIN.Renderer.3D/shaders/ThreeD.hlsli)
and sample the albedo at t2 with the s3 sampler. The custom fragment
shader owns the material and coverage calculation.

### Lifetime and failures

- Keep the device alive until all pipelines, graphs and plans are released.
  Create the pipeline for the target color format. Resize by passing the new
  extent. Recreate the pipeline if the format changes.
- Creation copies only the selected meshes and their referenced textures.
  Shared textures and repeated mesh IDs upload once per pipeline. Release
  pack storage after creation. Submit the upload recorder on the graphics
  queue before executing the first graph. Queue ordering handles the upload,
  with no CPU wait. Discard the recorder if creation fails.
- Call `AddPasses` or `AddViews` once per pipeline per frame graph. It snapshots the
  instance data and retains GPU handles through recording. A missing resident
  mesh or non-finite transform returns an error. Discard a failed graph.
  Each plan describes one frame. Submitted command lists pin the resources
  until GPU retirement.

## Verify the reference views

From the repository root, use a C++23 toolchain, Vulkan 1.3, DXC and the
validation components for the selected APIs. On Windows run in an x64 Visual
Studio developer shell and add `-DCMAKE_CXX_COMPILER=clang-cl` to configure.
For software Vulkan testing add `-DNGIN_RENDERER_TEST_SOFTWARE=ON`.

```sh
cmake -S Packages/NGIN.Renderer -B build/renderer -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_RENDERER_TEST_VALIDATION=ON
cmake --build build/renderer
ctest --test-dir build/renderer --output-on-failure --no-tests=error
```

The harness links both pipelines and tests Vulkan plus Direct3D 12 on Windows.
Each backend renders two 128×128 RGBA8 views from one pack, both on a cleared
graph-local texture and over an imported background. The tests compare
every channel against analytic references with a tolerance of one code value.
The 2D check covers orientation, instancing, transparency and painter order.
The 3D check covers projected tree coverage, shading and occlusion of a later
draw. Both release the source mapping and pipeline before graph recording.
Two-view checks also cover per-instance tint, half opacity, zero opacity,
draw accounting and rejection of invalid second views.
