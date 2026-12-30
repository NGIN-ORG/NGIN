"""Verify the single-sheet particle blend against a sorted ray integral.

Run with python -I Examples/Engine.EffectsLab/TestGlass.py. This tests the
linear HDR algebra in double precision, using the coefficients in both shaders.
Depth and shape coverage are inputs. It does not test GPU rasterization, FP16
roundoff, edge antialiasing, refraction, multiple panes or general transparency.
Center sorting can be wrong for crossing trails. The last case quantifies that
failure even when glass composition itself is exact.
"""

from pathlib import Path
import random
import re


LAB = Path(__file__).resolve().parent
PANE_Z, HALF_WIDTH, BOTTOM, TOP = .08, 1.14, -.023, 1.74


def coefficients(path, target):
    shader = re.sub(r"\s+", "", path.read_text())
    suffix = r"\*opacity" if target == "light" else ""
    expr = target + "=" + target + r"\*float3\(([^)]+)\)\+float3\(([^)]+)\)" + suffix + ";"
    match = re.search(expr, shader)
    if not match:
        raise AssertionError(f"Review the changed {target} equation in {path}")
    return tuple(tuple(map(float, c.split(","))) for c in match.groups())


scene = LAB.parents[1] / "Packages/NGIN.Renderer.EffectStage/shaders/Scene.ps.hlsl"
particles = LAB.parents[1] / "Packages/NGIN.Renderer.Effects/shaders/Particle.ps.hlsl"
transmission, reflection = coefficients(scene, "color")
tint, offset = coefficients(particles, "light")


def reference(background, sheet_depth, fragments):
    # Front to back. Treat the glass as an ordinary event with its own RGB
    # transmittance. For ties the last particle drawn is in front, then glass.
    layers = [(depth, light, (1-alpha,)*3) for depth, light, alpha in reversed(fragments)]
    if sheet_depth is not None:
        layers.append((sheet_depth, reflection, transmission))
    total, remaining = [0.]*3, [1.]*3
    for _, light, attenuation in sorted(layers, key=lambda x: x[0]):
        for i in range(3):
            total[i] += remaining[i]*light[i]
            remaining[i] *= attenuation[i]
    return [total[i] + remaining[i]*background[i] for i in range(3)]


def render(background, sheet_depth, fragments, eye, ray, enabled):
    # Back to front. Scene shader has already shaded the opaque target.
    rgb = list(background)
    if sheet_depth is not None:
        rgb = [transmission[i]*rgb[i] + reflection[i] for i in range(3)]
    for depth, light, alpha in fragments:
        point = [eye[i] + ray[i]*depth for i in range(3)]
        if enabled and (eye[2]-PANE_Z)*(point[2]-PANE_Z) < 0:
            s = (PANE_Z-eye[2]) / (point[2]-eye[2])
            x, y = [eye[i] + s*(point[i]-eye[i]) for i in range(2)]
            if abs(x) < HALF_WIDTH and BOTTOM < y < TOP:
                light = [tint[i]*light[i] + offset[i]*alpha for i in range(3)]
        rgb = [light[i] + (1-alpha)*rgb[i] for i in range(3)]
    return rgb


def error(a, b):
    return max(abs(x-y) for x, y in zip(a, b))


def main():
    rng = random.Random(108)
    worst = naive = 0.
    rays, count, covered = 8192, 0, 0
    for n in range(rays):
        # Oblique rays through the pane and beyond its horizontal/vertical
        # extent, alternating camera sides. Include a thin opaque frame.
        ray = (rng.uniform(-.6, .6), rng.uniform(-.4, .4), (-1.)**(n % 2))
        d = rng.uniform(.4, 8)
        x = rng.uniform(-1.6, 1.6)
        y = rng.uniform(-.25, 2)
        eye = (x-ray[0]*d, y-ray[1]*d, PANE_Z-ray[2]*d)
        edge = min(HALF_WIDTH-abs(x), y-BOTTOM, TOP-y)
        enabled = n % 7 != 0
        opaque = rng.uniform(.1, 12)  # nearest wall or pole
        sheet = d if enabled and edge > 0 and d < opaque else None
        if enabled and -.022 < edge <= 0:
            opaque = min(opaque, d)
        covered += sheet is not None
        bg = tuple(rng.random() for _ in range(3))
        fragments = []
        for j in range(n % 25):
            depth = rng.choice([.2, 2.5, 6.]) if n % 3 == 0 else rng.uniform(0, 12)
            if not .02 <= depth < opaque:
                continue
            strength = rng.choice([0., 1., rng.random()]) if j % 4 == 0 else rng.random()
            light = tuple(strength*rng.uniform(0, 12) for _ in range(3))
            alpha = 0. if j % 3 == 0 else strength  # additive sparks mixed with smoke
            fragments.append((depth, light, alpha))
        count += len(fragments)
        expected = reference(bg, sheet, fragments)
        fragments.sort(key=lambda f: f[0], reverse=True)
        worst = max(worst, error(expected, render(bg, sheet, fragments, eye, ray, enabled)))
        naive = max(naive, error(expected, render(bg, sheet, fragments, eye, ray, False)))

    # Red and blue ribbons cross at this pixel. Their centers sort in the
    # opposite order to the fragments here. Both ribbons straddle the pane.
    bg = (0., 0., 0.)
    crossing = [(1., (.8, 0., 0.), .8), (3., (0., 0., .8), .8)]
    args = ((0., 1., PANE_Z-2.), (0., 0., 1.), True)
    expected = reference(bg, 2., crossing)
    worst = max(worst, error(expected, render(bg, 2., crossing[::-1], *args)))
    inverted = error(expected, render(bg, 2., crossing, *args))
    if worst > 1e-11 or naive < 1 or inverted < .1 or covered < 1000:
        raise AssertionError((worst, naive, inverted, covered))
    print(f"{rays} rays, {covered} through glass, {count} fragments, max RGB error {worst:.3g}")
    print(f"Negative controls, no particle correction {naive:.3g}, crossing centers {inverted:.3g}")


if __name__ == "__main__":
    main()
