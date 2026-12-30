# Selecting local lights from a large world

Use [LightStream](include/NGIN/Renderer/LightStream.hpp) when the application
has more authored light sources than a single view can afford. The existing
scene document and the clustered shader both retain their 512-light limit.
An application can gather records across loaded cells, then give each camera
or other region its own selection. The index is opt-in. No loading policy,
editor format or automatic scene conversion is implied.

## Integration

1. Give each source a unique, persistent nonzero 64-bit key. For example,
   place a stable 32-bit cell ID in the high word and the light's local ID
   in the low word. Every source must pass `Scene::Light::Valid()`. Local
   IDs may repeat across cells. Disabled and zero-energy sources stay out
   of the index.
2. Build the immutable BVH once per changed source snapshot. It owns its
   copies. Build a replacement away from rendering and swap it between
   queries after changes in membership, position, intensity or switches.
3. Reuse an `ActiveLights` instance for each independent view. Pass the
   selected lights to the regular [lighting pass](README.md#recording).
   Keep the same set for other consumers of that view. Read `Keys()[i]`
   for the world identity of `Lights()[i]`.

```cpp
using namespace NGIN::Renderer;

// On loading or changing the set of world cells
LightStream stream(worldLights);
ActiveLights mainView;

// Each frame, before recording this view
const auto status = stream.Camera(mainView, view, 96.f);
auto bindings = lighting.Prepare(cmd, mainView.Lights(), view, frameSlot, shadowBudget);
```

The example radius covers receivers within 96 m of the eye. A light center
outside the region can contribute when its range intersects the region.
`Camera` also tests the forward half-space and four perspective side planes.
`Region` uses a sphere around an arbitrary center, including radius zero for
point queries. Both treat spotlights conservatively as spheres. Supply the
same selection to transparent and opaque passes that share a view. Downstream
renderers determine occlusion, cone falloff and per-cluster membership.

## Selection and limits

Nodes bound light centers, maximum range and maximum emitted channel.
Traversal visits promising nodes first. Each intersecting source scores
`max(rgb) × intensity × range² / (range² + distance²)`. A continuing light
receives a configurable multiplier, default 1.2. Ties use the smaller world
key. The output is sorted by world key. Incumbents keep their local render
IDs across reordering and index replacements. A newcomer cannot take an ID
held by the previous set. IDs may eventually wrap. Persist only world keys.

The default `LightStreamBudget` allows 4,096 node tests, 4,096 individual
light tests and 512 selected sources. Lower `capacity` to reserve a smaller
working set. The separate shadow budget passed to `Prepare` affects only
shadow selection. Reusing the selection also reuses traversal storage.

* `overflow` counts tested, eligible sources omitted for lack of capacity.
* `unvisited` counts indexed sources left unresolved by traversal budgets.
  These may include lights outside the region. When this count is nonzero
  the selection is approximate and an incumbent may be missed. Increase
  the corresponding budget or split densely overlapping content.
* `indexed`, `nodeTests`, `lightTests`, `eligible` and `retained` report
  coverage and turnover. A completed query has `unvisited == 0`.

## Windows CPU evidence

Two Release runs on a shared Core i7-13700KF with clang-cl. Each timed 240
queries after 30 warmups using an orbit with a 96 m query radius. Values are
the range across those runs. The grid has 6 m spacing and 5–11 m light
ranges. The dense case places all 100,000 sources at the same point.

| Sources | Build ms | Query median µs | Query p95 µs | Mean lights tested | Mean selected | Overflow | Unvisited |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 10,000 grid | 1.77–2.86 | 24.60–35.50 | 26.20–39.40 | 428.7 | 316.3 | 0 | 0 |
| 100,000 grid | 26.12–26.23 | 23.60–34.20 | 36.90–38.10 | 432.3 | 315.8 | 0 | 0 |
| 100,000 coincident | 11.56–18.21 | 93.00–95.85 | 149.10–165.80 | 4,096 | 512 | 3,584 | 95,904 |

These are CPU query measurements. They exclude loading, cluster construction,
shadow rendering, shading and presentation. Shared machine activity makes
the timings indicative. The deterministic work counts are the regression
checks. The [test](tests/LightStreamTests.cpp) also compares 21 moving regions
against a full scan, checks frustum edges and ID rollover, and feeds the
resulting 512 lights to the actual cluster builder.

```powershell
cmake -S Packages/NGIN.Renderer.Lighting -B build/m1011-lightstream -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_LIGHTING_BUILD_TESTS=ON
cmake --build build/m1011-lightstream --target NGINLightStreamTests
ctest --test-dir build/m1011-lightstream -R Lighting.Stream --output-on-failure
./build/m1011-lightstream/NGINLightStreamTests.exe --measure
```
