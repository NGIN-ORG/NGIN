"""Check DDGI level selection, live scheduling and relighting with the staged player."""
import argparse
from array import array
import math
from pathlib import Path
import re
import subprocess
import tempfile

from ProbeRoom import GAME, H, RECEIVER, W, check, region


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--traversal", choices=("hardware", "compute"))
    parser.add_argument("--game", type=Path, default=GAME)
    args = parser.parse_args()
    traversal = ["--traversal", args.traversal] if args.traversal else []
    with tempfile.TemporaryDirectory(prefix="NGIN DDGI ") as folder:
        image, hdr = Path(folder) / "room.ppm", Path(folder) / "room.pfm"

        def capture(extra, frames=1, room="sealed"):
            image.unlink(missing_ok=True)
            hdr.unlink(missing_ok=True)
            output = ["--capture-hdr", hdr] if frames == 1 else ["--sequence", str(frames)]
            command = [args.game, "--" + args.api, "--validation", "--width", str(W), "--height", str(H),
                       "--demo", "sponza", "--probe-room", room, "--gi", "indirect", "--aa", "native",
                       "--indirect", "ddgi", "--probe-rays", "32", *traversal, *extra.split(), "--capture", image, *output]
            run = subprocess.run(command, capture_output=True, timeout=120, text=True)
            log = run.stdout + run.stderr
            check(run.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                  f"{extra}\n{log}")
            if frames == 1:
                data = hdr.read_bytes()
                header = f"PF\n{W} {H}\n-1.0\n".encode()
                check(data.startswith(header) and len(data) == len(header) + 12 * W * H, "Invalid native PFM")
                rgb = array("f", data[len(header):])
                check(all(math.isfinite(x) and x >= 0 for x in rgb), "Invalid DDGI diagnostic value")
                return rgb
            data = image.read_bytes()
            header = f"P6\n{W} {H}\n255\n".encode()
            stride = len(header) + 3 * W * H
            check(len(data) == frames * stride and all(data.startswith(header, i * stride) for i in range(frames)),
                  "Invalid live DDGI sequence")
            return log, [data[i * stride + len(header):(i + 1) * stride] for i in range(frames)]

        # A fixed room grid covers the whole receiver. The 0.5 m grid reaches
        # the rear wall, while the 0.25 m grid only touches the nearby floor.
        for levels in range(1, 4):
            rgb = capture(f"--gi-debug levels --probe-levels {levels}")
            blue = green = amber = 0
            for r, g, b in zip(rgb[0::3], rgb[1::3], rgb[2::3]):
                blue += b > 1.5 * max(r, g)
                green += g > 1.5 * max(r, b)
                amber += r > 1.5 * max(g, b)
            print(f"{levels} level(s), coarse / middle / fine pixels {blue} / {green} / {amber}", flush=True)
            check((blue if levels == 1 else green) > W * H * .5, "Incorrect covering level")
            check(amber > .01 * W * H if levels == 3 else amber == 0, "Incorrect fine level")

        for scroll in ("off", "on"):
            log, _ = capture(f"--probe-budget 1024 --probe-levels 3 --probe-scroll {scroll} "
                             "--slide -1 --sequence-path reverse", 9)
            check(re.search(r"DDGI \| frame 1, levels 3, .*scheduled 1024, pending 29696,", log), log)
            check(re.search(r"DDGI \| frame 8, .*scheduled 1024, .*path ceiling 32768, scroll " +
                            ("1" if scroll == "on" else "0"), log), log)

        # With one level, even a bounded live update has time to revisit all
        # visible receivers after the only light in the sealed room turns off.
        _, frames = capture("--probe-levels 1 --probe-budget 2048 --switch-emission "
                            "--probe-relocate off --probe-classify off --probe-directional off", 32, room="uniform")
        before, after = [list(region(frames[i], RECEIVER, bottom_up=False)) for i in (15, 31)]
        print(f"Live relight receiver peak {max(before)} -> {max(after)}")
        check(min(before) > 20 and max(after) < 3, "Stale energy after live relight")

        # A constant emitter gives broad support. Opting into extra rays
        # for sparse lobes must leave this sequence and relight unchanged.
        options = "--probe-levels 1 --probe-budget 12288 --switch-emission"
        _, fixed = capture(options, 20, room="uniform")
        _, refined = capture(options + " --probe-refine on", 20, room="uniform")
        check(fixed == refined, "Refinement changed a uniform room or retained old light")


if __name__ == "__main__":
    main()
