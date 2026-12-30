# Engine coordinates and camera matrices

Author world positions in metres, time in seconds and angles in radians.
Use right-handed axes with +X right, +Y up and −Z forward in camera space.
The [Foundation math library](../../Dependencies/NGIN/NGIN.Base/docs/MathAndUnits.md#projection-and-visibility)
also supports other conventions. Convert imported coordinates once at the
asset boundary so the simulation, renderer and editor agree.

## Build a camera-relative frame

Multiply column vectors on the left by their transforms. Compose each
world transform as `parent * local`. Preserve the affine result when
non-uniform scale and rotation introduce shear. Use the same view origin
for bounds, objects and lights. Subtract the origin in world precision
before converting positions to floats.

```cpp
#include <NGIN/Math/Geometry.hpp>
#include <limits>

using namespace NGIN::Math;

const Vector3D eye {1e12, 2.0, -1e12};
const AffineMatrix3D world {Matrix3D::Identity(), eye + Vector3D {0.125, 0, -5}};
const AffineMatrix3F model = RelativeToOrigin<float>(world, eye);
const Matrix4F view = LookAt(Vector3F {}, Vector3F {0, 0, -1},
        Vector3F {0, 1, 0}, Handedness::Right);
constexpr auto depth = ClipDepthRange::OneToZero;
const Matrix4F projection = Perspective(1.0F, 16.0F / 9.0F, 0.1F,
        std::numeric_limits<float>::infinity(), Handedness::Right, depth);
const Matrix4F viewProjection = projection * view;
const Matrix4F objectToClip = viewProjection * ToMatrix4(model);
const Vector4F clip = objectToClip * Vector4F {0, 0, 0, 1};
```

Here the view origin is the eye, so the view matrix only rotates. The
object retains its 12.5 cm horizontal offset. For visibility use
`TryExtractFrustum(viewProjection, depth)` and test the result against
`TransformBounds(model, localBox)`. This handles mirrored instances and
shear. A negative determinant also reverses triangle winding. Take that
into account when selecting front faces.

## Depth and packing

Main views use a zero-to-one clip range and reversed depth. Clear depth to
zero and select `DepthMode::GreaterEqual`. The near plane maps to 1.
With infinite perspective, a point five metres ahead at a 10 cm near
plane has depth 0.02. The far inequality is redundant. Check
`HasFarPlane()` before using its normal. A finite orthographic camera
uses the same depth order. Shadow passes can use their own projection
with matching clear and comparison settings.

`Matrix4F::Data()` supplies 16 contiguous floats in row-major order.
Upload those 64 bytes directly to a `row_major float4x4` and multiply
with `mul(objectToClip, float4(localPosition, 1.0))`. The translation is
in elements 3, 7 and 11 of an affine 4×4 matrix, counting from zero.
[ShaderCompiler](../../Packages/NGIN.ShaderCompiler/README.md) passes
`-Zpr` to DXC. Keep this storage order independent of vector convention.

The [native camera test](../../Examples/Hello.Graphics/tests/Camera.cpp)
uploads an array of 80-byte records and reads all four components of
each shader result back. It checks finite and infinite perspective,
orthographic projection and a mirrored, sheared model at a large origin.

The [Briar](../../Packages/NGIN.Renderer.Woodland/shaders/Camera.hlsli) and
[Harbor](../../Packages/NGIN.Renderer.Harbor/shaders/Camera.hlsli) prototypes
compute the same infinite projection from explicit camera axes. Their
small scenes still supply float world coordinates to the shader.
