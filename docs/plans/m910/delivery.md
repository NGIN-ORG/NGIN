# Getting an extension into an unchanged editor

M9.10.0 · Source audit at `4e6187f` and proposed delivery decisions

The [plugin delivery test](../../../Tools/NGIN.CLI/tests/test_plugin_delivery.py)
now covers the named export gap identified here. The following trace
preserves the original M9.9 evidence.

## What worked at M9.9

One [Meadow preview product](../../../Examples/Engine.Meadow/Meadow.Preview.nginproj)
is a `Library Kind="Plugin"`. The [stage planner](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/DeploymentPlans.cpp#L160)
places that product in `plugins/`. The [editor launcher](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/Open-Editor.ps1#L89)
stages the provider separately and [passes a specific library](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/Open-Editor.ps1#L123)
to the application. This is a useful **delivery precedent**. Its
[private v11 preview table](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Editor/include/NGIN/Editor/Preview.hpp#L43)
serves the scene viewport, picking and play. The [loader](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/ScenePreview.cpp#L10)
opens the native library before it can query the version. An ABI check
therefore cannot establish trust.

The [optional Core registrar](../../../Packages/NGIN.Core/docs/Architecture.md#modules)
serves applications that select Core. Keep that choice independent.
An editor extension needs an editor host, a headless command provider
needs the document services it uses, and a player needs neither.

## A discrepancy to resolve

The [package reference](../../reference/package-manifest.md#typed-exports) says
selecting a Plugin stages its artifact and contributions. The CLI source
shows a gap between selecting the export and locating its binary.

1. The [grammar](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/ManifestSpec.cpp#L405) accepts
   `Product` on a Plugin. The [semantic export](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/PackageModel.hpp#L140)
   and [parser](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/PackageModel.cpp#L835) omit that
   product mapping. [CPS input](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/PackageModel.cpp#L430)
   has a separate path for component locations.
2. The [resolver](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/SemanticResolver.cpp#L962)
   records a graph plugin. The [CLI staging call](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/ManifestCli.cpp#L1591)
   supplies product paths. The [plugin plan](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/DeploymentPlans.cpp#L281)
   needs a separate binding by plugin identity and otherwise records a
   symbolic source. [Execution](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/DeploymentPlans.cpp#L925)
   rejects unresolved sources. The [unit fixture](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/tests/DeploymentPlanTests.cpp#L175)
   supplies that binding itself.
3. [Linked project dependencies](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/ManifestCli.cpp#L832)
   explicitly exclude Plugin libraries. [Context resolution](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/SemanticResolver.cpp#L170)
   only forces Tool and Action exports into the host context. An editor
   plugin selected as part of a cross-compiled player could target the
   wrong machine.

This is a static trace. No failing launch or change to the package
reference is claimed. Reproduce the binding inventory in PowerShell.

```powershell
rg -n 'pluginArtifacts' Tools/NGIN.CLI
```

At the audited revision the three matches cover a declaration, a read
and a test initializer.

## Recommended sequence

1. **Start with a separately staged native product.** Use the existing
   Composition Graph for each physical product. Build the editor and its
   extension for the developer's platform, resolve the game separately
   for its target, and stage declared resources and notices alongside
   the appropriate product. Use an explicit trusted launch selection.
   Keep the preview provider and extension entry points independent.
2. **Prove the package path in its own CLI change.** Create a real package
   consumer with two exports and activate one. Exercise both a local
   authored product and a concrete CPS module. If the trace holds, retain
   the existing product identity through resolution and bind the selected
   artifact in the derived stage plan. Diagnose missing, ambiguous,
   incompatible and colliding paths before replacing the previous stage.
   Test the resulting files and actual host launch. Require zero artifacts
   from the unselected export and zero editor artifacts in the player.
   Run the CLI tests and the native example as controls. Keep the existing
   grammar unless a separate review identifies a missing requirement.
3. **Keep activation application-owned.** A staged file is available.
   A trusted editor or worker selects what runs. Prefer explicit lists
   from a local launch configuration referencing the staged products.
   Never discover native code by walking a project tree. The application
   owns UI registration, grants and shutdown. Avoid a second package
   resolver in the editor.

This follows [ADR 0002](../../architecture/decisions/0002-tooling-runtime-separation.md),
[ADR 0003](../../architecture/decisions/0003-one-product-per-project.md)
and [ADR 0005](../../architecture/decisions/0005-package-instance-export-activation.md).

## Trust and failure cases

The [workspace grant](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/ManifestSpec.cpp#L593)
covers Actions. The [local provider](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.CLI/src/ManifestCli.cpp#L565)
fingerprints manifest text. Neither operation authorizes running a DLL.
[ADR 0008](../../architecture/decisions/0008-reproducibility-identities.md)
separates the identities involved.

- Before loading, show the selected provider, build, source, paths,
  requested services and notices. Require operator approval outside
  project-controlled settings. Tie it to the actual staged binary,
  private code dependencies and compatibility information. Validate
  canonical paths, platform, architecture, toolset, configuration and
  SDK build against trusted launch data. Restrict dependency lookup to
  the approved immutable stage and system locations. Changed or missing
  files invalidate approval. Verify the loaded registration agrees.
- In-process code has the user's privileges. Command grants constrain
  calls through the host. A native plugin can bypass them or crash.
  Offer a clean launch without optional code and identify the last
  attempted load. Keep untrusted native code disabled. A future restricted
  worker would need an explicit isolation and IPC design.
- Exercise substitution of a private DLL, a redirected path, mismatched
  SDK, revoked approval, stale cache and a workspace requesting its own
  activation. Verify rejection before any plugin entry point runs.
  Closing a project or receiving an MCP request cannot confer trust.
