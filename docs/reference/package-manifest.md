# Package manifest reference

A `.nginpkg` describes package semantics that are not already supplied by a
published NGIN product or portable CPS metadata. Typed exports are direct
children of `Package`; there is no Exports wrapper.

```xml
<Package Name="Example.Security" Version="3.2.1" CompatibleSince="3.0.0">
  <Library Name="Crypto" Default="true">
    <Provides Name="NGIN.Crypto" Version="1" />
  </Library>
  <Library Name="TLS">
    <Uses><Library Name="Crypto" Public="true" /></Uses>
    <Provides Name="NGIN.Net.TLS" Version="1" />
    <RuntimeFiles><File From="bin/tls-runtime.*" To="bin/" /></RuntimeFiles>
  </Library>
</Package>
```

## Development project navigation

A source-workspace package wrapper may point to its explicitly discovered
development project:

```xml
<Package Name="NGIN.Base" Version="0.1.0">
  <Development Project="../../Dependencies/NGIN/NGIN.Base" />
  <Library Name="NGIN.Base" />
</Package>
```

`Development` is non-semantic navigation metadata. It does not change package
coordinates, resolution, fingerprints, lockfiles, exports, or Composition
identity. The referenced checkout may be absent when an installed or cached
package is consumed. Editor commands are enabled only when the path resolves
to a project explicitly discovered by the owning workspace.

The workspace editor snapshot also reports direct consuming project IDs and
the package's authored semantic export names. Editors use those facts for Open
Development Project, Show Consuming Projects, and Show Exported Targets without
guessing from CMake target names.

## Typed exports

Direct exports are Library, Tool, Plugin, Generator, Analyzer, Formatter,
Validator, Action, and Asset. One export is implicitly the default; packages
with several exports mark their default set explicitly. Local export
requirements are typed children of Uses and public propagation is explicit.

Tool is a consumption role backed by an executable product or component.
Plugin is a deployable role backed by a Plugin library or CPS module. Selecting
a Plugin stages its artifact and associated contributions. The application
decides whether to load it.

### Plugin delivery

The [source fixture](../../Tools/NGIN.CLI/tests/fixtures/plugin-delivery/NGIN.ngin)
discovers a [native Plugin product](../../Tools/NGIN.CLI/tests/fixtures/plugin-delivery/Bounds/Studio.Bounds.nginproj)
and a [package](../../Tools/NGIN.CLI/tests/fixtures/plugin-delivery/Extensions/Extensions.nginpkg)
that exposes it under a shorter export name.

```xml
<Package Name="Extensions" Version="1.0.0">
  <Plugin Name="Bounds" Product="Studio.Bounds">
    <RuntimeFiles><File From="bounds.txt" To="data" /></RuntimeFiles>
    <Notices><Notice From="NOTICE.txt" To="licenses" /></Notices>
  </Plugin>
  <Plugin Name="Unused" Product="Studio.Unused" />
</Package>
```

In the [consumer](../../Tools/NGIN.CLI/tests/fixtures/plugin-delivery/Host/Host.nginproj),
select just the desired export.

```xml
<Uses>
  <Package Name="Extensions" Exact="1.0.0">
    <Plugin Name="Bounds" />
  </Package>
</Uses>
```

`Product` names exactly one workspace-discovered `Library Kind="Plugin"`.
NGIN resolves it only for an active export and builds it as a dependency
without linking it into the consumer. Its own stage files, the selected
export's runtime files and notices accompany the binary in the stage.
The binary goes under `plugins/` with its native filename. Normal destination
collision rules apply. Direct linked `Project` references still reject
Plugin libraries.

For installed packages, import a CPS `module` with a concrete `location`
and select its component name as the Plugin. Publishing the fixture above
creates `Studio.Bounds.nginpkg` and `Studio.Bounds.cps` with a
`Studio.Bounds` component. A new consumer selects
`<Package Name="Studio.Bounds"><Plugin Name="Studio.Bounds" /></Package>`.
Stage any additional package resources explicitly in the installed overlay.

Plugins use the selected consumer target. Build an editor and its plugins
separately from a cross-compiled player. The native Windows CLI checks
DLL headers and machine type for x86, x64 and arm64 Windows selections.
Staging never loads the binary. The host owns trust, SDK compatibility,
registration and lifetime.

From a developer shell at the repository root, exercise a local launch,
publication and independent CPS launch with the
[delivery test](../../Tools/NGIN.CLI/tests/test_plugin_delivery.py).

```powershell
python Tools/NGIN.CLI/tests/test_plugin_delivery.py build/dev/Tools/NGIN.CLI/ngin.exe
```

## Capabilities and options

Exports provide versioned semantic capabilities with `Provides`. Package and
project Uses may require `Capability`; exactly one compatible implementation
must remain after provider constraints and workspace preferences.

Boolean and Enum options are declared under Options. Options affect artifact
identity by default; use `Artifact="false"` only for a semantic choice that does
not change the acquired or built artifact. Additive conditional package facts
use the same shallow typed When vocabulary as projects.

## Actions

Generator, Analyzer, Formatter, and Validator are meaningful authored action
roles that lower to the generic normalized action model. An action names its
backing Tool and declares typed Inputs and Outputs. Definitions are inert until
a project selects the corresponding verb.

## CPS overlays

CPS is the preferred contract for portable compiled components and usage
requirements:

```xml
<Package Name="OpenSSL" Version="3.5.2">
  <Import Cps="OpenSSL.cps" />
  <Capabilities>
    <Provide Name="NGIN.Crypto" Version="1" Component="OpenSSL:Crypto" />
    <Provide Name="NGIN.Net.TLS" Version="1" Component="OpenSSL:SSL" />
  </Capabilities>
</Package>
```

NGIN imports CPS executable, archive, dynamic-library, interface, and module
components. The supported compiled metadata is `location`, `includes`,
language-keyed `definitions` and `compile_flags`, `link_flags`, default
components, and component/package requirements. `@prefix@`, `cps_path`, and
non-relocatable `prefix` follow the [CPS schema](https://cps-org.github.io/cps/schema.html).
The overlay owns NGIN-specific capabilities, actions, assets, notices, and
staging semantics; it does not duplicate those imported CPS fields.

See the checked-in [Portable CPS overlay](../examples/project-model/Portable.nginpkg).

## Adapters

Backend-specific bindings live under Adapters using a strongly validated XML
namespace, for example `cmake:AddSubdirectory`. Adapter fields lower to an
immutable sidecar keyed by semantic identities and do not enter Composition
Graph identity. Prefer CPS when portable metadata exists.

Runtime application registration, dependency injection, plugin loading, and
module lifecycle never belong in package manifests.
