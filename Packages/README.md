# Packages

`Packages/` contains package manifests and locally owned package projects. A
wrapper tells the NGIN resolver what a dependency provides and how its source or
installed artifacts join a build.

## Main NGIN packages

| Package | Purpose |
| --- | --- |
| `NGIN.Base` | Foundational first-party library wrapper |
| `NGIN.Log` | Structured logging wrapper |
| `NGIN.Core` | Optional hosted application runtime |
| `NGIN.Reflection` | Reflection runtime wrapper |
| `NGIN.Reflection.MetaGen` | Reflection generator tool |
| `NGIN.ECS` | Entity-component-system wrapper |
| [NGIN.Platform](NGIN.Platform/README.md) | Native desktop windows, input and replayable action state |
| [NGIN.Engine](NGIN.Engine/README.md) | Fixed-step simulation and optional physics and particle plugins |
| [NGIN.Graphics](../docs/guides/ngin-graphics.md) | GPU resource, command, queue and swapchain contracts |
| [NGIN.Graphics.Backend.OpenGL](NGIN.Graphics.Backend.OpenGL) | OpenGL 4.6 provider for Linux X11 and WSLg |
| [NGIN.Graphics.Backend.Vulkan](NGIN.Graphics.Backend.Vulkan) | Native Vulkan 1.3 provider for Windows and Linux |
| [NGIN.Graphics.Backend.D3D12](NGIN.Graphics.Backend.D3D12) | Native Direct3D 12 provider for Windows |
| [NGIN.RenderGraph](../docs/guides/ngin-graphics.md#plan-a-frame) | Pass scheduling, barriers and transient texture reuse |
| [NGIN.ShaderCompiler](NGIN.ShaderCompiler) | Offline DXC compilation and reflected shader bundles |
| [NGIN.UI.Renderer.Graphics](NGIN.UI.Renderer.Graphics) | UI packets rendered into an engine-owned GPU target |
| `NGIN.UI` | Backend-neutral UI toolkit |
| `NGIN.UI.Backend.SDL3` | SDL3 platform and renderer backend |
| `NGIN.UI.Accessibility.Windows` | Windows UI Automation provider |
| `NGIN.UI.Hosting` | `NGIN.Core` integration for UI applications |
| `NGIN.Tooling.ClangTidy` | Clang-Tidy action and driver |
| `NGIN.Tooling.ClangFormat` | Clang-Format action and driver |

Wrappers for third-party libraries describe integration; their upstream source
remains under `Dependencies/ThirdParty/`.

## What a wrapper owns

A `.nginpkg` can declare:

- identity, version, and compatibility;
- CMake integration mode and options;
- package dependencies;
- exported library targets, binaries, headers, or tools;
- optional features;
- generators, runtime files, and tool actions.

Source-backed CMake packages use `AddSubdirectory`. Installed packages use
`FindPackage`. `Manual` is available for wrappers that own a different
integration path.

Workspace `Discover/Packages` rules locate package manifests. Each manifest directory supplies its package root. This
keeps exposure and build policy in `Packages/` while implementation stays in
its owning source tree.

See [Using packages](../docs/guides/packages.md), the
[package manifest reference](../docs/reference/package-manifest.md), and the
existing `.nginpkg` files in this directory.
