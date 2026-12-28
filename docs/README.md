# NGIN documentation

Start with the path that matches what you are trying to do.

## Evaluate or learn NGIN

1. [Install and build the CLI](getting-started/installation.md).
2. [Create your first project](getting-started/first-project.md).
3. Run [Hello.Native](../Examples/Hello.Native) and then choose another
   [example](../Examples/README.md).

## Use the project system

- [Projects](guides/projects.md)
- [Profiles](guides/profiles.md)
- [Packages](guides/packages.md)
- [Workspaces](guides/workspaces.md)
- [Generators](guides/generators.md)
- [Reflection metadata generation](guides/reflection-metagen.md)
- [Staging and launch](guides/staging-and-launch.md)
- [Publishing](guides/publishing.md)
- [Tooling and quality checks](guides/tooling.md)

## Look up an exact contract

- [Manifest authoring model](reference/manifest-authoring-model.md)
- [CMake integration extension](reference/cmake-integration.md)
- [Project manifest](reference/project-manifest.md)
- [Package manifest](reference/package-manifest.md)
- [Workspace manifest](reference/workspace-manifest.md)
- [CLI](reference/cli.md)
- [Variables](reference/variables.md)
- [Composition Graph JSON](reference/composition-graph.md)

The CLI is the executable source of truth for commands and manifest schema:

```bash
ngin
ngin schema --format json
```

## Use an NGIN library

See the [libraries index](libraries/README.md) for `NGIN.Base`, `NGIN.Core`,
`NGIN.Log`, `NGIN.Reflection`, `NGIN.ECS`, and `NGIN.UI`.

Play [Briar](../Examples/Engine.Forest/README.md) to try the forest and voxel worlds,
[NGIN.Platform](../Packages/NGIN.Platform/README.md) input and
[NGIN.Engine](../Packages/NGIN.Engine/README.md) simulation plugins.
See [engine coordinates](guides/engine-coordinates.md) for cameras,
transforms and depth. [Cook an asset pack](guides/ngin-assets.md)
and [author a scene](guides/ngin-scene.md) with a textured quad and tree.
[NGIN.World](guides/ngin-world.md) runs a scene at 60 Hz. The
[headless replay](../Examples/Engine.Replay/README.md) compares two worlds
on every tick. Use the [2D and 3D players](../Examples/Engine.Scene/README.md)
to try the [renderer packages](guides/ngin-renderer.md) independently.
Play [Mosslight](../Examples/Engine.Woodland/README.md) to paint and test a
2D platforming level. [Mosslight Island](../Examples/Engine.Mixed/README.md)
shows both pipelines together in two views of the same scene.

Open the [native scene editor](../Tools/NGIN.Editor/README.md) to arrange
panels, place objects, adjust materials, paint a landscape and preview a
camera route. See the [editing commands](guides/ngin-editor-commands.md),
[editor workspace](guides/ngin-editor-workspace.md), [design research](guides/ngin-editor-design.md)
and [M4 test record](plans/measurements/m4-review.md).

For native rendering, see [NGIN.Graphics](guides/ngin-graphics.md), the
[graphics checks](../Examples/Hello.Graphics/README.md) and the
[Porto Lume demo](../Examples/Graphics.Harbor/README.md).

For async work, see the [NGIN.Base async contract](../Dependencies/NGIN/NGIN.Base/docs/Async.md)
and the [Hello.IO example](../Examples/Hello.IO/README.md).

## Work on NGIN itself

- [Architecture overview](architecture/overview.md)
- [Architecture decisions](architecture/decisions/README.md)
- [Build the repository](contributing/building-ngin.md)
- [Run tests](contributing/testing.md)
- [Documentation style](contributing/documentation.md)

Active repository implementation plans live under [`docs/plans`](plans/). Git
history preserves superseded designs. Release and migration material is kept
when it defines a supported or in-progress repository transition.

- [Engine roadmap and milestones](plans/ngin-engine-forest.md)
  - [Illustrated development journal](journal/README.md)
  - [Editor commands, MCP, authoring and networking](plans/ngin-authoring.md)
  - [Realistic landscapes and rendering research](plans/ngin-rendering-research.md)
  - [Engine foundations and M0–M5 record](plans/ngin-engine-foundations.md)
- [Native graphics architecture proposal](plans/ngin-graphics-proposal.md)
- [NGIN.Base stabilization and completion plan](plans/ngin-base-stabilization.md)
- [Async coroutine API and propagation redesign (draft)](plans/async-coroutine-redesign.md)
