"""Reproduce the two fixed-camera M10.11 diffuse comparisons (standard library only)."""

import argparse
import json
from math import isfinite, sqrt
from statistics import fmean
from pathlib import Path
import shutil
import struct
import subprocess
import zlib

WIDTH, HEIGHT = 320, 180
LEFT, TOP, W, H = 96, 50, 128, 80
DOCUMENTS = Path(__file__).resolve().parents[1] / "content"
CORNER = dict(x=2.1, y=1.95, z=-5.43, yaw=2.26, pitch=0.1, fov=0.83)
BATCHES = (1, 8, 64)
SEEDS = (28971, 8380117)


def capture(directory, options, scene):
    player = options.stage / "bin/Engine.AfterHours.exe"
    for count in (0, *BATCHES):
        # The first complete estimate is available on frame one.
        frames = 1 + max(0, count - 1) * options.surface_slices
        args = [player, "--backend", "d3d12", "--scene", scene,
                "--width", str(WIDTH), "--height", str(HEIGHT),
                "--aa", "off", "--no-fog", "--no-gtao", "--no-reflections", "--no-glass",
                "--frames", str(frames), "--indirect", "surface" if count else "off",
                "--linear", directory / f"gpu-{count}.f16"]
        if count:
            args += ["--surface-batches", str(count), "--surface-slices", str(options.surface_slices),
                     "--surface-limit", str(options.surface_limit)]
        subprocess.run(args, check=True)
    # Same control as the last capture, with indirect transport truncated
    # after one diffuse reflection. Separate file keeps both estimates.
    args[args.index("--linear") + 1] = directory / "first.f16"
    subprocess.run(args + ["--bounces", "1"], check=True)


def fields(path, layout, count):
    data = path.read_bytes()
    if len(data) != count * struct.calcsize(layout):
        raise ValueError(f"{path} does not match the capture dimensions")
    result = list(struct.iter_unpack(layout, data))
    if not all(isfinite(channel) for sample in result for channel in sample):
        raise ValueError(f"Nonfinite sample in {path}")
    return result


def gpu_crop(path):
    frame = fields(path, "<4e", WIDTH * HEIGHT)
    return [frame[y * WIDTH + x][:3] for y in range(TOP, TOP + H) for x in range(LEFT, LEFT + W)]


def subtract(a, b):
    return [tuple(x - y for x, y in zip(left, right)) for left, right in zip(a, b)]


def luma(colors):
    return [0.2126*r + 0.7152*g + 0.0722*b for r, g, b in colors]


def report(directory, name):
    def reference(seed):
        rows = fields(directory / f"ref-{seed}.f32", "<12f", W * H)
        first = [row[3:6] for row in rows]
        second = [row[6:9] for row in rows]
        total = [tuple(x+y for x, y in zip(a, b)) for a, b in zip(first, second)]
        return first, second, total, [r[9:] for r in rows]

    a, b = map(reference, SEEDS)
    mean = [tuple((x+y)*0.5 for x, y in zip(left, right)) for left, right in zip(a[2], b[2])]
    reference_y = luma(mean)
    print(f"\n{name}  mean first, second, total, CPU first limited to 4")
    print("CPU ", *(f"{0.5*(fmean(luma(x))+fmean(luma(y))):.7g}" for x, y in zip(a, b)))
    direct = gpu_crop(directory / "gpu-0.f16")
    one = luma(subtract(gpu_crop(directory / "first.f16"), direct))
    panels = [subtract(gpu_crop(directory / f"gpu-{n}.f16"), direct) for n in BATCHES]
    total = luma(panels[-1])
    print("GPU ", *(f"{x:.7g}" for x in [fmean(one), fmean(total)-fmean(one), fmean(total)]))
    print("Pass, mean Y, Y MAE, Y RMSE, 8x8 block Y MAE, p99 absolute error, max positive error")
    for label, estimate in zip([*BATCHES, "half-seed-difference"], [*panels, a[2]]):
        values = luma(estimate)
        errors = [x-y for x, y in zip(values, reference_y)]
        blocks = [fmean(errors[(j+y)*W+i+x] for y in range(8) for x in range(8))
                  for j in range(0, H, 8) for i in range(0, W, 8)]
        metrics = (fmean(values), fmean(map(abs, errors)), sqrt(fmean(e*e for e in errors)),
                   fmean(map(abs, blocks)), sorted(map(abs, errors))[len(errors)*99//100], max(errors))
        print(label, *(f"{x:.7g}" for x in metrics))
    diagnostic(directory / f"{name}.png", [*panels, mean], 1400 if name == "corner" else 1.7)


def diagnostic(path, buffers, gain):
    """Plot linear diffuse RGB arrays as a four-panel diagnostic at 2x nearest."""
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag+data))

    w = 2*W*len(buffers) + 4*(len(buffers)-1)
    rows = bytearray()
    for y in range(H):
        row = bytearray([0])
        for i, samples in enumerate(buffers):
            if i:
                row += bytes(4*3)
            for color in samples[y*W:(y+1)*W]:
                pixel = bytes(round(255*min(1, max(0, c*gain))**(1/2.2)) for c in color)
                row += pixel*2
        rows += row*2
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", w, H*2, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, default=Path("build/players/Engine.AfterHours/stage"))
    parser.add_argument("--output", type=Path, default=Path("build/m1011-results"))
    parser.add_argument("--solver", type=Path,
                        default=Path("build/m1011-reference/stage/bin/AfterHours.Reference.exe"))
    parser.add_argument("--samples", type=int, default=2048, help="paths per estimate, repeated twice")
    parser.add_argument("--view", choices=["corner", "lab"], help="restrict to one view")
    parser.add_argument("--surface-limit", type=float, default=4.0, help="GPU per-channel contribution limit")
    parser.add_argument("--surface-slices", type=int, default=1, choices=[1, 2, 4, 8, 16, 32],
                        help="frames per GPU refinement")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--gpu-only", action="store_true")
    mode.add_argument("--report-only", action="store_true")
    mode.add_argument("--reuse-solver", type=Path, help="reuse CPU buffers from an identical scene and asset set")
    args = parser.parse_args()
    if not 1 <= args.surface_limit <= 1024 or not 1 <= args.samples <= 65536:
        parser.error("Expected a limit between 1 and 1024 and samples between 1 and 65536.")
    if args.reuse_solver and args.reuse_solver.resolve() == args.output.resolve():
        parser.error("Choose a separate output directory to keep the reference run intact.")
    for name, source in [("corner", "after-hours"), ("lab", "bleed")]:
        if args.view and args.view != name:
            continue
        directory = args.output / name
        if args.report_only:
            report(directory, name)
            continue
        directory.mkdir(parents=True, exist_ok=True)
        document = json.loads((DOCUMENTS / f"{source}.scene.json").read_text(encoding="utf-8"))
        if name == "corner":
            document["landscape"]["camera"][0].update(CORNER)
        scene = directory / "input.scene.json"
        scene.write_text(json.dumps(document), encoding="utf-8")
        if args.reuse_solver:
            source_dir = args.reuse_solver / name
            if (source_dir / "input.scene.json").read_bytes() != scene.read_bytes():
                raise ValueError(f"{name} document changed; regenerate the CPU reference")
            for seed in SEEDS:
                shutil.copyfile(source_dir / f"ref-{seed}.f32", directory / f"ref-{seed}.f32")
        capture(directory, args, scene)
        if args.gpu_only:
            continue
        if not args.reuse_solver:
            for seed in SEEDS:
                subprocess.run([args.solver, args.stage, scene, directory / f"ref-{seed}.f32",
                                *map(str, [WIDTH, HEIGHT, LEFT, TOP, W, H, args.samples, seed])], check=True)
        report(directory, name)


if __name__ == "__main__":
    main()
