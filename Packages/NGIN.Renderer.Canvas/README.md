# NGIN.Renderer.Canvas

An optional pixel-art renderer for layered 2D worlds. Link
`NGIN::Renderer::Canvas` and include
[Canvas.hpp](include/NGIN/Renderer/Canvas.hpp). The library owns its shaders
and graphics resources. It has no editor, ECS, player or platform dependency.

Construct `Canvas::Layers` from the device, output format, cooked pack,
sprite mesh IDs, map extent and seven stacked RGBA8 planes. Width must be
a multiple of 64 pixels for upload pitch. Supply five back-to-front
color planes, a world-space normal mask encoded from −1…1 to 0…1 with
blocker coverage in alpha, then a foreground plane. The built-in look
uses fixed parallax factors, shaft and haze colors and 16-pixel grid
spacing. `Paint` replaces the planes. `Load` replaces sprite resources.

Supply a `Canvas::Scene` per frame with a logical pixel rectangle,
camera-relative sprite instances in painter order, optional foreground
marks and up to four local light records. Map and light coordinates
increase downwards, sprite transforms increase upwards. Light zero is
cool and the remaining lights are warm. Zero intensity disables a light.
The pass samples eight mask points per light for attenuation.

- `Present` records to an acquired swapchain image and prepares it for
  presentation. The caller presents the swapchain.
- `Draw` records to a host color attachment and preserves pixels outside
  the supplied rectangle. Keep the target in ColorAttachment access on
  both sides of the call. A positive scale maps the requested logical
  center to the viewport center. Zero scale fits the camera rectangle.
- `Capture` returns a synchronous readback for an RGBA8 output with
  width divisible by 64. `Drain` waits for outstanding frames.

[Mosslight](../../Examples/Engine.Woodland/README.md) supplies the art,
animation, game rules and camera policy to the same renderer in the
standalone player and editor. Its GPU checks cover atlas replacement,
ordered blending, edited terrain, occlusion and normal lighting on
Direct3D 12 and Vulkan.
