"""Track the same Sponza masonry during live camera moves. Requires NumPy."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from ProbeRoom import GAME, check


def wall_samples(frame, x, z, yaw, cx, cy, span, count):
    # The unbroken side wall is at Z = -6.4431. Project a fixed square into
    # every frame, then bilinearly sample at pixel centres. --at uses 1.08 rad.
    height, width = frame.shape[:2]
    u = np.linspace(-span / 2, span / 2, count)
    dx, dy = np.meshgrid(cx + u - x, 1.62 - cy + u)
    distance = z + 6.4431
    depth = dx * np.sin(yaw) + distance * np.cos(yaw)
    scale = height / (2 * np.tan(.54) * depth)
    px = (width - 1) / 2 + scale * (dx * np.cos(yaw) - distance * np.sin(yaw))
    py = (height - 1) / 2 + scale * dy
    check(px.min() >= 0 and py.min() >= 0 and px.max() < width - 1 and py.max() < height - 1,
          "Wall crop left the viewport")
    ix, iy = px.astype(int), py.astype(int)
    fx, fy = (px - ix)[..., None], (py - iy)[..., None]
    top = frame[iy, ix] * (1 - fx) + frame[iy, ix + 1] * fx
    bottom = frame[iy + 1, ix] * (1 - fx) + frame[iy + 1, ix + 1] * fx
    return (top * (1 - fy) + bottom * fy) @ [.2126, .7152, .0722]


def sequence(args, name, flags, camera, crop, frames, slide, height=360, reverse=False, save=()):
    width = height * 16 // 9
    x, z, degrees = camera
    yaw = np.deg2rad(degrees)
    with tempfile.TemporaryDirectory(dir=args.out) as folder:
        path = Path(folder) / "frames.ppm"
        command = [args.game, "--" + args.api, "--demo", "sponza", "--aa", "native",
                   "--width", str(width), "--height", str(height), "--at", str(x), str(z), "1.62", str(degrees), "0",
                   *flags.split(), "--slide", str(slide), "--sequence", str(frames),
                   "--sequence-path", "reverse" if reverse else "linear", "--capture", path]
        run = subprocess.run(command, capture_output=True, timeout=180, text=True)
        check(run.returncode == 0, run.stdout + run.stderr)
        header = f"P6\n{width} {height}\n255\n".encode()
        samples = []
        with path.open("rb") as stream:
            for i in range(frames):
                check(stream.read(len(header)) == header, f"Bad PPM header at frame {i}")
                image = np.fromfile(stream, np.uint8, width * height * 3).reshape(height, width, 3)
                t = i / (frames - 1)
                shift = slide * (1 - abs(2 * t - 1) if reverse else t)
                samples.append(wall_samples(image, x + shift * np.cos(yaw), z + shift * np.sin(yaw), yaw, *crop))
                if args.captures and i in save:
                    from PIL import Image
                    Image.fromarray(image).save(args.out / f"{name}-{i}.png")
            check(not stream.read(1), "Unexpected extra frame")
    return np.array(samples)


def crossing(args):
    # Frame 48 crosses the Z = -3.75 fine-grid boundary. The receiver
    # stays on the same flat wall throughout, away from contact edges.
    flags = "--indirect ddgi --probe-budget 4096 --contact-detail ssilvb"
    path = ((-3.59, -3.615, -20), (-4.25, 1.62, .92, 80), 97, .8)
    steps = {}
    for mode in ("indirect", "surface"):
        values = sequence(args, "cross-" + mode, "--gi " + mode + " " + flags, *path, save=(47, 48))
        change = np.abs(np.diff(values, axis=0)).mean((1, 2))
        check(values[30:].mean() > 5, "Dark or missing receiver")
        steps[mode] = dict(crossing=float(change[47]), median=float(np.median(np.delete(change[30:], 17))),
                           peak=float(change[30:].max()))
    if args.captures:
        sequence(args, "cross-ev4", "--gi indirect --ev 4 " + flags, *path, save=(47, 48))
    return steps


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--api", choices=("d3d12", "vulkan"), default="d3d12")
    parser.add_argument("--game", type=Path, default=GAME)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--captures", action="store_true", help="Save PNG pairs with Pillow, including +4 EV diagnostics")
    parser.add_argument("--measure", action="store_true", help="Collect a baseline without applying regression limits")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    results = {"ddgi": crossing(args)}
    report = json.dumps(results, indent=2, allow_nan=False)
    print(report)
    (args.out / "walls.json").write_text(report + "\n", encoding="utf-8")
    if args.measure:
        return
    for mode, step in results["ddgi"].items():
        check(step["crossing"] < 2 * step["median"], f"DDGI {mode} popped on a grid crossing")


if __name__ == "__main__":
    main()
