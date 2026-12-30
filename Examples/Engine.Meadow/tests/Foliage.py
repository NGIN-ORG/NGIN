"""Exercise Alder Basin's live crown lighting and shadow receivers. Requires NumPy."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np


GAME = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
WIDTH, HEIGHT = 1024, 640
CROWN = "--at -72 87 2.75 -24 6 --rise 4.4 --sequence-path reverse"


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def capture(args, flags, frames, select):
    # Read one frame at a time. An 81-frame pass is about 152 MiB.
    with tempfile.TemporaryDirectory(prefix="NGIN crown ") as folder:
        path = Path(folder) / "live.ppm"
        cmd = [args.game, "--" + args.api, "--validation", "--world", "reach",
               "--width", str(WIDTH), "--height", str(HEIGHT), "--sequence", str(frames),
               *args.trace, *flags.split(), "--capture", path]
        run = subprocess.run(cmd, capture_output=True, timeout=180, text=True)
        log = run.stdout + run.stderr
        require(run.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                f"{flags}\n{log}")
        if args.traversal and "--gi indirect" in flags:
            require(f"| {args.traversal} |" in log, log)
        header = f"P6\n{WIDTH} {HEIGHT}\n255\n".encode()
        with path.open("rb") as stream:
            for i in range(frames):
                require(stream.read(len(header)) == header, f"Bad header at frame {i}")
                rgb = np.fromfile(stream, np.uint8, WIDTH * HEIGHT * 3).reshape(HEIGHT, WIDTH, 3)
                if i in select:
                    yield i, rgb
            require(not stream.read(1), "Unexpected extra frame data")


def crown(args, mode):
    # Follow the horizontal spray on the right, masking out black sky.
    # A sign reversal changes blue minus red sharply even at similar luma.
    signal = f"--indirect {mode} --gi indirect"
    values = []
    for i, image in capture(args, CROWN + " " + signal, 81, range(29, 52)):
        y = 280 + 15 * (min(i, 80 - i) - 31)
        patch = image[y-30:y+30, 723:918].astype(float)
        leaves = patch[:, :, 1] > 56
        require(leaves.mean() > .55, f"Lost the branch at frame {i}")
        values.append((patch[:, :, 2] - patch[:, :, 0])[leaves].mean())
    span = np.ptp(values)
    step = np.abs(np.diff(values)).max()
    print(f"{mode} blue-red span {span:.2f}, peak step {step:.2f}", flush=True)
    require(span < 12 and step < 3, f"{mode} crown changed hemispheres")
    require(abs(values[2] - values[-3]) < 3, f"{mode} failed to return to the same colour")

    # The underside must still see different illumination from the top.
    sides = []
    for fraction in (0, 1):
        flags = f"--at -72 87 6.16 -24 6 {signal} --leaf-transmission {fraction}"
        for _, image in capture(args, flags, 9, [8]):
            sides.append(image[250:310, 723:918].mean())
    require(sides[0] - sides[1] > 30, f"{mode} transmission control lost contrast {sides}")


def shadows(args):
    # The same interior of a broad leaf is sunlit, partially occluded,
    # then mostly in shade. An all-white visibility buffer must fail too.
    pose = "--at -72.7 85.3 4.21 -18 3 --gi surface --shadow-view visibility"
    cases = ((119, 46, 248, 255, 1), (160, 60, 195, 247, 4), (137, 18, 5, 65, 4))
    for angle, elevation, low, high, limit in cases:
        flags = f"{pose} --azimuth {angle} --elevation {elevation}"
        for _, image in capture(args, flags, 8, [7]):
            patch = image[258:338, 708:843, 0].astype(float)
            step = np.abs(np.diff(patch, axis=1)).mean()
            print(f"Sun {angle}/{elevation} visibility {patch.mean():.2f}, horizontal step {step:.2f}", flush=True)
            require(low <= patch.mean() <= high and step < limit, "Incorrect leaf occlusion or striped receiver")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--game", type=Path, default=GAME)
    parser.add_argument("--traversal", choices=("hardware", "compute"))
    args = parser.parse_args()
    args.trace = ["--traversal", args.traversal] if args.traversal else []
    for mode in ("surface", "probes"):
        crown(args, mode)
    shadows(args)
    for flags in ("--rise 1", "--leaf-transmission -0.1", "--leaf-transmission 1.1"):
        run = subprocess.run([args.game, "--" + args.api, "--world", "reach", "--frames", "1",
                              *flags.split()], capture_output=True, timeout=30)
        require(run.returncode != 0, f"Accepted {flags}")


if __name__ == "__main__":
    main()
