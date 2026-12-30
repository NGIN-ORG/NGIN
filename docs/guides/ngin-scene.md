# Author a scene

[NGIN.Scene](../../Packages/NGIN.Scene/) owns an editable document. It has
no ECS, graphics or window dependency. Select `NGIN.Scene` version `0.1`
in a project's Uses section. The native CMake target is `NGIN::Scene`.

## Version 1

The [quad](../../Examples/Engine.Scene/content/quad.scene.json) and
[grove](../../Examples/Engine.Scene/content/grove.scene.json) reference
the same [cooked pack](ngin-assets.md). This example moves a tree half
a metre towards the viewer by changing the translation of its parent.

```json
{
  "version": 1,
  "objects": [
    { "id": 1, "local": [1,0,0,0, 0,1,0,0, 0,0,1,0.5] },
    { "id": 2, "parent": 1, "mesh": 102 }
  ]
}
```

The version and objects array are required. Keys are stable and case
sensitive. The hierarchy can be in any order. Each object has these fields.

| Field | Contract when present | Default when omitted |
| --- | --- | --- |
| `id` | Unique positive 64-bit unsigned integer scoped to the document | Required |
| `parent` | An existing object ID in the same scene | Root |
| `mesh` | Persistent mesh asset ID | Transform only |
| `tint` | Four finite RGBA multipliers in [0, 1], stored as floats with unassociated opacity | `[1, 1, 1, 1]` |
| `local` | Twelve finite numbers in row-major 3×4 order | Identity |

Follow [engine coordinates](engine-coordinates.md). World transforms compose
as parent × local. Shear, reflection and singular transforms are representable.
Tools that invert a matrix must check for singularity. Keep IDs as integers
throughout an edit, including values larger than a JavaScript safe integer.
The C++ model uses zero for absent references. Omit these keys on disk.

## Local lights

The optional top-level `lights` array holds up to 512 world-space point or
spot lights. Light IDs are independent of object IDs. A transform edit does
not move a light. The renderer chooses how to evaluate lights and allocate
shadow maps. See the [After Hours scene](../../Examples/Engine.AfterHours/content/after-hours.scene.json)
and [editor commands](ngin-editor-commands.md#lights-and-circuits).

```json
{
  "version": 1,
  "objects": [],
  "lights": [
    {"id": 1, "position": [0,2,1], "color": [0.1,0.5,1], "intensity": 2, "circuit": 3},
    {"id": 2, "spot": true, "position": [2,3,1], "direction": [-1,-2,0],
     "inner": 16, "outer": 22, "range": 6, "radius": 0.1, "shadow": true}
  ]
}
```

| Field | Default | Contract |
| --- | --- | --- |
| `id` | Required | Unique integer from 1 through 65535 |
| `circuit` | 0 | Integer group from 0 through 65535 |
| `enabled`, `spot`, `shadow` | true, false, false | Individual switch, spotlight mode and shadow request |
| `position` | `[0,0,0]` | XYZ metres, each within ±1,000,000 |
| `color` | `[1,1,1]` | Linear RGB, each channel from 0 through 16 |
| `intensity` | 1 | Linear multiplier from 0 through 65504 |
| `range`, `radius` | 5, 0.05 | Cutoff distance from 0.001 through 65504 metres and emitter radius from zero through range |
| `direction` | `[0,-1,0]` | Axis pointing away from the source, length above 0.000001, each component within ±1,000,000 |
| `inner`, `outer` | 20, 30 | Cone half angles in degrees, `0 ≤ inner < outer < 90` |

All numbers must be finite. The loader rejects unknown light fields.
Switching a light to point mode preserves the direction and angles,
which must remain valid. Saving omits an empty light list.

## Optional render profile

The `renderProfile` annotation records a provider's indirect lighting and
anti-aliasing choices. The two technique IDs use 1–64 ASCII letters, digits,
dots, underscores or hyphens. The supporting renderer validates the methods.
The optional shadow fields must appear together. The policy is `coverage`
or `resolution`, face size is 512, 1024 or 2048 pixels and the light budget
is an integer from 0 to 512. Omitting all three selects coverage, 1024 px
and 512 lights. Omitting the profile leaves the project defaults intact.

```json
{
  "version": 1,
  "objects": [],
  "renderProfile": {
    "indirect": "surface", "aa": "spatial",
      "surface": {"model":"patches", "filter":"stable", "rays":4, "history":96, "accumulation":"live"},
    "shadowPolicy": "resolution", "shadowSize": 1024, "shadowBudget": 16
  }
}
```

Only `"indirect":"surface"` accepts the optional `surface` object. Omit
it to inherit provider defaults, including for previously saved profiles.
When present, supply all fields for one of the following models.

| Model | Required fields in addition to `model` |
| --- | --- |
| `patches` | `filter` is `original`, `spatial` or `stable`. `rays` is an integer from 1 to 64 and `history` from 8 to 96. `accumulation` is `live` or `settle`. |
| `atlas` | `batches` is an integer from 1 to 256. `slices` is 1, 2, 4, 8, 16 or 32. |

For example, the After Hours Surface defaults are
`"surface":{"model":"atlas","batches":8,"slices":8}`. A renderer rejects a
model incompatible with its input geometry. Only the settings are saved.
The next session rebuilds the lighting history.

See [view configuration](ngin-render-pipeline.md#editor-and-persistence)
for supported methods, editor commands and standalone overrides.

## Optional post processing

A top-level `postProcessing` object stores a scene-wide grade and exposure
policy. See [field defaults and limits](ngin-editor-commands.md#scene-post-processing)
and [player controls](ngin-post-processing.md). An empty object is valid.
Saving omits the block when all settings match the defaults. The document
contains no exposure history, editor debug view or freeze state.

## Optional landscape edits and camera

The root `landscape` member stores procedural overrides independently of object
IDs. Omit it for an unchanged surface, wind multiplier 1 and no camera track.
Consumers choose which of these settings to apply. The generic player can
still load the objects without a terrain generator.

```json
{
  "wind": 0.75,
  "strokes": [{"x":3, "z":2, "radius":4, "raise":0.2, "cover":1.2, "exclude":false, "biome":"birch"}],
  "trees": [{"id":1, "x":12, "z":3, "species":"maple", "scale":1.3}],
  "camera": [{"tick":0, "x":1, "y":1.6, "z":10, "yaw":0, "pitch":0, "fov":1.05}]
}
```

Each member is optional. Records contain the shown fields, with `biome` optional.
Wind and cover range from 0 to 2. `Landscape::Sample(x,z)` applies world-space
disks in order. The smooth falloff uses squared distance. Height accumulates
within ±8 m, non-neutral cover blends toward the target and a hard exclusion
disk suppresses procedural scatter. Authored objects are independent. Radius
ranges from 0.05 to 4096 metres. Each list is limited to 4096 entries.

The last non-neutral biome at a point chooses `meadow`, `spruce`, `birch` or
`autumn`. Overlapping strokes of the same biome retain the strongest weight.
Omitting `biome` or specifying `natural` leaves the previous choice intact.
Tree placements have their own distinct nonzero IDs, species `spruce`, `birch`
or `maple`, and scale 0.25–2.5. In version 1 both coordinates are in
[−512, 512) metres.
At most eight placements occupy each 16 × 16 m cell on the grid aligned to
the origin. Procedural exclusions leave individual placements intact.

`CameraAt(tick)` clamps to the track and interpolates positions and angles,
taking the shorter yaw arc. Keys increase strictly at 60 ticks per second
through at most 5,184,000 ticks. Y is up. Positive yaw turns from −Z toward
+X. Pitch is limited to ±1.52 radians, vertical FOV to 0.1–3 radians. All
positions and yaw are finite with magnitude at most one million.

## Version 2 directed worlds

Version 2 requires a `landscape.world` recipe. Version 1 rejects it.
The serializer chooses version 2 when `landscape.world.id` is nonzero.
An unchanged v1 scene stays v1. The object hierarchy, lighting, post
processing, strokes and camera keys keep their previous meaning.

This road passes south of a protected maple. Try changing the middle
anchor's Z to 0 to see a clearance error, or to 9 to move the bend through
the fern patch. The road clears procedural vegetation along its shoulders.

```json
{
  "version": 2,
  "objects": [],
  "landscape": {
    "trees": [{"id":9821,"species":"maple","x":0.25,"z":0.25,"scale":1}],
    "world": {
      "id": 42, "seed": 19, "base": "hills", "relief": 0.83,
      "routes": [{"id":120, "kind":"road", "points":[
        {"id":1,"x":-32,"z":-13}, {"id":2,"x":-14,"z":-8},
        {"id":3,"x":0,"z":-9}, {"id":4,"x":14,"z":-7}, {"id":5,"x":32,"z":-13}
      ]}],
      "zones": [{"id":22,"x":7,"z":11,"radius":12,"falloff":3,
                 "moisture":0.8,"density":0.75,"fern":true}],
      "protections": [{"id":9821,"x":0.25,"z":0.25,"radius":1.5}]
    }
  }
}
```

The recipe stores decisions in world metres. Use a nonzero unsigned 64-bit
world ID. `seed` is unsigned 32-bit and defaults to 0. `base` selects
`basin` (default), `hills` or `level`. `relief` ranges from 0 to 8 and
defaults to 1. Layer and anchor IDs are unique within each list. Unknown
recipe fields are errors. X and Z can reach ±1536 and ±2560 respectively.
For planted trees the positive endpoints are excluded. The 16 m cell quota
still applies. Each tree can store a 32-bit unsigned `appearance` seed.

### Terrain, paths and water

`Landscape::Sample(x, z, baseHeight, smoothHeight)` applies legacy strokes,
ordered sculpts, habitats, routes and protections. It returns height change
relative to the supplied base, surface weights, exclusion and the winning
layer IDs. A caller sampling only occupancy may omit both heights.

- `sculpts` holds up to 1024 disks. Each requires `id`, `x`, `z` and
  `mode`. Radius defaults to 8 m and ranges from 0.05 to 4096 m. Strength
  defaults to 1 and ranges from 0 to 1. `raise` adds a signed `value` in
  metres, `flatten` targets an absolute height. `smooth` blends toward
  the supplied neighbourhood height and `erode` lowers terrain above it
  by the excess over the absolute value. Both skip when that height is
  unavailable. `value` defaults to 1 and is bounded to ±4096. `soil`,
  `rock` and `grass` blend the three material weights.
- `routes` holds up to 128 profiles. Each requires `id` and ordered
  `points` with `id`, `x`, `z` and optional `y` (default 0, ±4096 m).
  Use 2–128 points per route, at least 3 for lakes, and at most 1024
  points in total. Keep successive points at least 0.05 m apart.
  `width` is 0.25–256 m (default 4) and `shoulder` 0–128 m (default 1).
- `kind` defaults to `road`. Roads follow terrain unless `conform` is false,
  in which case anchor heights set the profile. `grade` limits rise per
  horizontal metre between anchors to 0–2 (default 0.15). `crossfall`
  specifies drop per lateral metre, from −0.5 to 0.5 (default 0).
  `Route::VisitSegments` walks the same subdivided centreline as the
  terrain sampler. On bends, profile height follows progress along the
  anchor chord to preserve the grade limit.
  Roads need `crossing: true` to intersect a watercourse. Water establishes
  its bed first. A conforming crossing forms a ford 10 cm below the water
  surface at its centre. An explicit crossing keeps the road profile.
- A `river` follows a nonascending polyline. A `lake` closes the last
  point to the first at constant Y without self-intersections.
  Width controls bank extent and bed
  depth. Optional `outlet` identifies another water route at or below
  the last point. Disconnected outlets and drainage cycles are rejected.

### Habitats and overrides

Each of up to 128 `zones` requires `id`, `x` and `z`. The higher `priority`
(−4096 to 4096, default 0) wins. Later entries win ties. A `fern: true`
zone controls understory independently of the forest zone.

| Field | Default | Range and meaning |
| --- | --- | --- |
| `biome` | `natural` | Also `meadow`, `spruce`, `birch` or `autumn` |
| `radius`, `falloff` | 12, 0 | Radius 0.05–4096 m, fade width 0 through radius |
| `density`, `moisture` | 1, 1 | Each 0–1, multiplied by the fade weight by default |
| `age` | 1 | 0.25–2.5, scales mature trees |
| `spacing` | 0 | 0–3 m, compares eligible neighbours by stable priority |

Optional `rules` replace the default score with the last result of at
most 32 nodes. The only supported `ruleVersion` is 1, also the default.
Each node has a unique positive unsigned 32-bit `id` and an
`op`. Sources are `density`, `moisture`, `falloff` and `constant`.
`multiply`, `minimum` and `maximum` read earlier node IDs `a` and `b`.
`invert`, `threshold` and `smoothstep` read only `a`. Constants and thresholds
use `value` from 0 to 1. The reusable `smoothstep` operation starts a
cubic ramp at `value` (0 inclusive to 1 exclusive) and reaches 1 at
input 1. For example, a threshold of 0.5 maps 75% moisture to a score
of 0.5 with a gradual transition into drier patches.

```json
{
  "id": 27, "x": 12, "z": 4, "moisture": 0.75, "ruleVersion": 1,
  "rules": [
    {"id": 1, "op": "moisture"},
    {"id": 2, "op": "smoothstep", "a": 1, "value": 0.5}
  ]
}
```

Use `Zone::Evaluate` with a 32-float scratch array
to inspect each result in order.

`protections` holds up to 256 disks. Each has a planted tree ID and its
matching XZ, or `fixed: true` and a scene object ID with explicit pad XZ.
The default radius is 1.5 m. Both exclude procedural plants and reject
overlapping routes. Fixed pads also preserve base height.

`suppressions` holds up to 4096 signed 4 m canopy cell addresses
(`x`, `z`, optional unsigned `slot`, default 0). A promotion adds the
replacement tree's ID as `tree` and keeps its appearance on the placement.
Use `Scene::EvaluateSite` from `<NGIN/Scene/Placement.hpp>` to inspect a
canopy candidate and the reason it was accepted or rejected.

`Scene::ParseWorld` and `Scene::SerializeWorld` operate on the inner
recipe alone. Validate the containing scene to check the referenced trees
and objects before saving or publishing.

## Load, validate and save

Include `<NGIN/Scene/Document.hpp>`. `NGIN::Scene::Parse(bytes)` returns
an owning document or a diagnostic. JSON must pass Base's strict UTF-8,
duplicate key and resource checks. The reader rejects unknown versions,
cycles, dangling parents and the reserved `requires` key at scene or object
scope. A change that needs new runtime behavior must use a supported
version. Other new keys are optional authoring data. The reader retains
their original JSON with the containing object through copies and reordering.

`Document::Name()` and `Object::Name()` expose a read-only UTF-8 view of
the optional `name` string for display. Missing and non-string names give
an empty view. The view borrows its owner. Saving preserves the original
JSON spelling, including escapes, until the name changes. Use
`Object::SetName(name)` to add or replace a name with validated UTF-8.
Other authoring members keep their original spelling. Use IDs for
selection and references.

`Object::Annotation(key)` borrows the raw JSON for an optional authoring
member, or returns an empty view if absent. Use `SetAnnotation(key, json)`
to replace one such member with a single JSON value. An empty view removes
it. Object fields, `name` and `requires` are reserved. These edits preserve
the other members and their spelling. For a root member use
`document.authoring.Annotation(key)`. The generic loader preserves these
members without interpreting them. A project can use them to select
behavior, as the [Meadow preview](ngin-editor-workspace.md#explore-alder-basin)
does with `meadowBasin`.

Run `Scene::Validate(document, &pack)` to check every mesh against a
validated `Assets::PackView` before creating render resources. A headless
consumer can omit the pack and validate the hierarchy alone. Asset revisions
live in the pack. File paths and transient entity or GPU handles have no
role in the document.

`Scene::Serialize(document)` checks the edited hierarchy and produces
UTF-8 bytes with round-trip double precision. It preserves object order
and writes explicit local matrices. It performs no file I/O. Only publish
a successful result, using an atomic file replacement for saved work.

## Run the checks

```sh
cmake -S Packages/NGIN.Scene -B build/scene -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/scene
ctest --test-dir build/scene --output-on-failure --no-tests=error
```

On Windows use an x64 Visual Studio developer shell and add
`-DCMAKE_CXX_COMPILER=clang-cl` when configuring.
