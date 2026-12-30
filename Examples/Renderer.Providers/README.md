# Choosing a renderer in a standalone host

This application draws the same wall and floor through two engine packages.
There is no dependency on a game, an editor or a game's preview DLL.
The [manifest](Renderer.Providers.nginproj) stages both sets of shaders.

In a Windows developer shell with the CLI built, run from the repository root.

```powershell
$cli = 'build/dev/Tools/NGIN.CLI/ngin.exe'
& $cli stage --project Examples/Renderer.Providers/Renderer.Providers.nginproj --configuration Release --output build/players/Renderer.Providers
$app = 'build/players/Renderer.Providers/stage/bin/Renderer.Providers.exe'
& $app d3d12
& $app vulkan
& $app vulkan terrain
```

With no provider argument the [host](src/main.cpp) exercises all three
registrations. This is a readback test. It prints the number of pixels the
lamp brightened and exits with a nonzero code if a check fails.

| ID | Registered by | Supported indirect lighting |
| --- | --- | --- |
| `interior` | [Interior](../../Packages/NGIN.Renderer.Interior/include/NGIN/Renderer/Interior/Provider.hpp) | Off, surface cache, irradiance probes |
| `terrain` | [Terrain](../../Packages/NGIN.Renderer.Terrain/include/NGIN/Renderer/Terrain/Provider.hpp) | Off, surface cache, irradiance probes, hybrid, DDGI, Split RC |
| `small` | Application factory using Interior with a two-light shadow budget at 512 px | Off |

## Reuse the contract

1. Own a [ProviderRegistry](../../Packages/NGIN.Renderer.Lighting/include/NGIN/Renderer/Providers.hpp)
   and register the packages your product ships. Enumerate `Providers()` to
   build the choices. Register application factories the same way.
2. Choose a provider ID and pass a device, format, staged display directory
   and opaque world-space triangles to `Create`. Winding determines normals.
   These adapters give the geometry a uniform neutral material. They support
   clustered lights and omit reflection capture. The two engine registrations
   can also turn off local direct lighting.
3. For each frame, supply the target, viewport, camera and active lights to
   `Draw`. The output ends in `ColorAttachment` access. Drain outstanding
   submissions before releasing the view or its resources.

The registry rejects duplicate names, missing factories, unknown IDs and
unsupported feature combinations. Automatic traversal can use the compute
path on devices without ray queries. A forced hardware request fails there.

The checks compare each advertised indirect mode with that provider's own
direct-only image. The packages use different environment and display
defaults, so they can produce different images from the same triangles.
Use the [native package APIs](../../docs/guides/ngin-render-pipeline.md#ownership-and-extension-points)
for mapped materials, moving objects, streamed terrain and environment
effects. The common triangle adapter cannot transfer a game's simulation
or native material graph between unrelated renderers.
