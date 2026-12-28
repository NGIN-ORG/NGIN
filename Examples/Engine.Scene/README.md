# Play a cooked scene

Two projects share a window loop, two camera setups and one set of
[original assets](content/). Each selects one renderer. The same
[grove document](content/grove.scene.json) also drives the
[headless replay](../Engine.Replay/README.md).

Use the [native scene editor](../../Tools/NGIN.Editor/README.md) to edit
and play either sample. Saving changes the source scene. Run the player
through the CLI again to refresh its staged copy.

| Project | View | Target dependency |
| --- | --- | --- |
| [Engine.2D](Engine.2D.nginproj) | An amber and cream checkerboard, orthographic camera | `NGIN.Renderer.2D` |
| [Engine.3D](Engine.3D.nginproj) | Three conifers under a shared transform, perspective camera | `NGIN.Renderer.3D` |

## Run from the workspace root

Use a current workspace CLI, C++23, Vulkan 1.3 and DXC. Windows also needs the
Windows SDK and a DXIL validator. See the [provider setup](../Hello.Graphics/README.md).
On Windows use an x64 Visual Studio developer shell. The commands below work
with `ngin` on PATH. The CLI from a dev build is `build/dev/Tools/NGIN.CLI/ngin`
with an `.exe` suffix on Windows.

```sh
ngin run --project Examples/Engine.Scene/Engine.2D.nginproj --configuration Release --output build/players/Engine.2D
ngin run --project Examples/Engine.Scene/Engine.3D.nginproj --configuration Release --output build/players/Engine.3D
```

Use `ngin publish` with the same project, configuration and output directory
as the player command to make a portable ZIP in `dist`. Extract it in full.
Players launched from `bin` locate their default scene and pack one directory
above the binary. Explicit `--scene` paths use the working directory.

**Keep each command's output path.** The current [Stage contract](../../docs/reference/project-manifest.md#stage-and-publish)
resolves files relative to the manifest. Each project's `Stage` selects its own
`actions/generated/content.ngap` from the directory above. Changing only
`--output` could stage an old pack or fail to find one. Both generators
read the same four source files and produce byte-identical packs.
Run from the stage directory when launching a binary directly.

Vulkan is the default. Append `-- --d3d12` on Windows to change providers.
Use `-- --vulkan --allow-software` for a software Vulkan adapter. Windowed
Linux runs need XCB and a display. For a bounded run append `-- --frames 60`.

Append `-- --inspect-scene` to print the initial world transforms, linear
RGBA multipliers and cooked asset revisions as CSV without creating a graphics device. To open
a saved copy instead of the staged scene, append `-- --scene <absolute-path>`.
Both options work together and keep the player's staged `content.ngap`.
See [editor workspace selection](../../docs/guides/ngin-editor-workspace.md)
for the comparison workflow.

| Input | Effect |
| --- | --- |
| Arrow keys | Move the root in the XY plane at one metre per second per axis |
| Space | Pause or resume fixed updates |
| Enter while paused | Step one tick with the current input |
| F1 | Toggle a pink cross at each visible mesh origin |
| Escape | Exit |

## Follow the frame

1. The host [maps the pack and validates the scene](src/main.cpp) before
   opening a window. Only meshes referenced by the document and their
   textures are uploaded.
2. [NGIN.World](../../docs/guides/ngin-world.md) advances the ECS simulation
   and extracts owned poses. The players use the current fixed pose. Moving
   object 1 in the grove moves all three child instances.
3. [Draw.hpp](src/Draw.hpp) subtracts the camera origin in double precision,
   converts to float and asks the selected [renderer](../../docs/guides/ngin-renderer.md)
   to add its passes. The host optionally adds the debug pass with color
   preservation, then transitions to present. The host owns the swapchain.
4. Zero-sized windows skip updates and presentation. A size change drains
   outstanding frame slots before the host replaces the swapchain.

## Check the players

```sh
ngin test scene --project Examples/Engine.Scene/Engine.2D.nginproj --configuration Release --output build/players/Engine.2D
ngin test scene --project Examples/Engine.Scene/Engine.3D.nginproj --configuration Release --output build/players/Engine.3D
```

These tests render the staged scenes offscreen with and without the custom
pass. They check the cross footprints, their attachment to visible objects,
unchanged pixels outside each cross and movement after 15 ticks. To exercise
a particular API, append `-- --d3d12 --validation --verify-scene` or
`-- --vulkan --validation --verify-scene` to a **run** command.
Use `--verify-window` in place of `--verify-scene` to drive native resize,
minimize or unmap, restore and 12 paired acquisitions and presents.

The native harness below builds only 2D and runs both checks. Omit
`-DNGIN_SCENE_3D=OFF` for both players or set `-DNGIN_SCENE_2D=OFF` instead
for 3D only. Add `-DCMAKE_CXX_COMPILER=clang-cl` on Windows. Use
`-DNGIN_SCENE_SOFTWARE=ON` for llvmpipe and omit `-DNGIN_SCENE_WINDOW=ON`
on a machine without a desktop.

The inspection tests check [known poses](tests/poses.scene.json) with exact
transform assertions. They also compare each player's default scene report
with its editable source, so moving a tree does not invalidate the fixture.

```sh
cmake -S Examples/Engine.Scene -B build/player-2d -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_SCENE_3D=OFF -DNGIN_SCENE_WINDOW=ON -DNGIN_SCENE_VALIDATION=ON
cmake --build build/player-2d
ctest --test-dir build/player-2d --output-on-failure --no-tests=error
```
