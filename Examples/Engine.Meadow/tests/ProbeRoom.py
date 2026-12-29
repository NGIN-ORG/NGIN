"""Compare linear indirect lighting against analytic room controls in the staged player."""
import argparse
from array import array
import math
from pathlib import Path
import re
from statistics import fmean, pstdev
import subprocess
import tempfile

GAME = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
W, H = 320, 180
PROVIDERS = ("hybrid", "ddgi", "splitrc")
RECEIVER = (110, 63, 210, 108)
FLOOR = (144, 165, 176, 176)
WALL = (58, 60, 110, 104)


def check(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def region(data, rect, bottom_up=True):
    # PFM stores the bottom scanline first. Rectangles use screen coordinates.
    x0, y0, x1, y1 = rect
    for y in range(y0, y1):
        row = H - 1 - y if bottom_up else y
        for x in range(x0, x1):
            i = 3 * (row * W + x)
            yield from data[i:i + 3]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--game", type=Path, default=GAME)
    parser.add_argument("--modes", nargs="+", choices=PROVIDERS, default=PROVIDERS)
    parser.add_argument("--traversal", choices=("hardware", "compute"))
    parser.add_argument("--switch-door", action="store_true", help="Also measure live recovery after closing the door")
    parser.add_argument("--contact-detail", choices=("filtered", "visibility", "ssilvb"))
    args = parser.parse_args()
    if args.contact_detail and args.modes != ["ddgi"]:
        parser.error("Choose --modes ddgi with --contact-detail")
    detail = ["--contact-detail", args.contact_detail] if args.contact_detail else []
    traversal = ["--traversal", args.traversal] if args.traversal else []
    with tempfile.TemporaryDirectory(prefix="NGIN probe room ") as folder:
        ppm, pfm = Path(folder) / "room.ppm", Path(folder) / "room.pfm"

        def capture(mode, room, door=None, live=False, scale=1):
            width, height = W * scale, H * scale
            ppm.unlink(missing_ok=True)
            pfm.unlink(missing_ok=True)
            slider = ["--door", str(door)] if door is not None else []
            output = ["--sequence", "48", "--switch-door"] if live else ["--capture-hdr", pfm]
            command = [args.game, "--" + args.api, "--validation", "--width", str(width), "--height", str(height),
                       "--demo", "sponza", "--probe-room", room, *slider, "--aa", "native", "--gi", "indirect",
                       "--indirect", mode, *detail, *traversal, "--capture", ppm, *output]
            run = subprocess.run(command, capture_output=True, timeout=120, text=True)
            log = run.stdout + run.stderr
            check(run.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                  f"{mode} {room} door={door}\n{log}")
            if live:
                # The player writes top-down display frames in a live sequence.
                data = ppm.read_bytes()
                header = f"P6\n{W} {H}\n255\n".encode()
                stride = len(header) + 3 * W * H
                check(len(data) == 48 * stride and all(data.startswith(header, i * stride) for i in range(48)),
                      "Incomplete live sequence")
                return [fmean(region(data[i * stride + len(header):(i + 1) * stride], FLOOR, bottom_up=False))
                        for i in range(48)]
            data = pfm.read_bytes()
            header = f"PF\n{width} {height}\n-1.0\n".encode()
            check(data.startswith(header) and len(data) == len(header) + 12 * width * height, "Invalid native PFM")
            rgb = array("f", data[len(header):])
            check(all(math.isfinite(x) and x >= 0 for x in rgb), f"{mode} {room} invalid irradiance")
            return rgb

        for mode in args.modes:
            # --gi indirect exposes incident E/pi before albedo and display processing.
            neutral = list(region(capture(mode, "uniform"), RECEIVER))
            mean, spread = fmean(neutral), pstdev(neutral)
            black = capture(mode, "sealed")
            closed = capture(mode, "divider", 0)
            opened = list(region(capture(mode, "divider", 1), FLOOR))
            dark_floor, dark_wall = (fmean(region(closed, rect)) for rect in (FLOOR, WALL))
            lit_floor = fmean(opened)
            print(f"{mode} E/pi uniform {mean:.5f} sigma {spread:.5f}, sealed mean {fmean(black):.6f} "
                  f"peak {max(black):.6f}, divider wall {dark_wall:.5f}, floor {dark_floor:.5f} -> "
                  f"{lit_floor:.5f}", flush=True)
            check(abs(mean - .4) < .05 and spread < .05, f"{mode} failed constant-light receiver")
            check(fmean(black) < .0001 and max(black) < .01, f"{mode} added light to a sealed room")
            check(lit_floor > .02 and fmean(opened[::3]) > 1.5 * fmean(opened[2::3]),
                  f"{mode} missed warm light through the opening")
            check(max(dark_floor, dark_wall) < .2 * lit_floor, f"{mode} leaked through the closed divider")
            # The central patches miss thin seams at the outer walls and
            # jambs. Include the frame edges and a different raster footprint.
            wide = capture(mode, "divider", 0, scale=2)
            for size, data in ((W, closed), (2 * W, wide)):
                peak = max(data)
                print(f"{mode} closed full frame {size}px, peak {peak:.6f}", flush=True)
                check(peak < .01, f"{mode} excess light outside closed door at width {size}")
            if args.switch_door:
                levels = capture(mode, "divider", 1, live=True)
                before, after = fmean(levels[20:24]), fmean(levels[-4:])
                stale = max((i for i, y in enumerate(levels[24:], 1) if y > .25 * before), default=0)
                print(f"{mode} live floor {before:.2f} -> {after:.2f} display codes, "
                      f"last frame over 25% after closing {stale}", flush=True)
                check(before > 10 and stale < 21, f"{mode} failed to clear old lighting after closing the door")


if __name__ == "__main__":
    main()
