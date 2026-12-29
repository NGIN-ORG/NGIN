"""Probe lighting, refresh and provider selection in the staged Windows Meadow player."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

GAME = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
WIDTH, HEIGHT = 320, 180
HEADER = f"P6\n{WIDTH} {HEIGHT}\n255\n".encode()
STRIDE = len(HEADER) + 3 * WIDTH * HEIGHT
PROBES = "--indirect probes --probe-rays 32"


def check(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def difference(a, b):
    return sum(abs(x - y) for x, y in zip(a, b, strict=True)) / len(a)


def mean(rgb):
    return sum(rgb) / len(rgb)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--game", type=Path, default=GAME)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="NGIN probes ") as folder:
        path = Path(folder) / "probe.ppm"

        def run(options, frames=1, reject=None):
            sequence = ["--sequence", str(frames)] if frames > 1 else []
            path.unlink(missing_ok=True)
            result = subprocess.run([args.game, "--" + args.api, "--validation", "--width", str(WIDTH),
                                     "--height", str(HEIGHT), *options.split(), *sequence, "--capture", path],
                                    text=True, capture_output=True, timeout=120)
            log = result.stdout + result.stderr
            if reject:
                check(result.returncode != 0 and reject in log and not path.exists(), f"{options}\n{log}")
                return
            check(result.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                  f"{options}\n{log}")
            check(("Irradiance probes |" in log) == ("--indirect probes" in options), f"{options}\n{log}")
            check(("Hybrid GI |" in log) == ("--indirect hybrid" in options), f"{options}\n{log}")
            if "--traversal" in options:
                mode = options.split("--traversal ")[1].split()[0]
                source = "Surface cache" if "--indirect hybrid" in options else "Irradiance probes"
                check(f"{source} | {mode}" in log, log)
            data = path.read_bytes()
            check(len(data) == frames * STRIDE and all(data.startswith(HEADER, i * STRIDE) for i in range(frames)),
                  f"Incomplete frame sequence for {options}")
            return [data[i * STRIDE + len(HEADER):(i + 1) * STRIDE] for i in range(frames)]

        for flags, error in (("--indirect invalid", "Choose --indirect"),
                             ("--indirect off --gi indirect", "Indirect inspection"),
                             ("--indirect probes --gi patches", "require --indirect surface"),
                             ("--indirect probes --gi-repair on", "require --indirect surface"),
                             ("--indirect hybrid --gi reference", "Use hybrid GI"),
                             ("--indirect hybrid --gi-repair on", "Use hybrid GI"),
                             ("--indirect surface --hybrid-detail 0", "--hybrid-detail requires"),
                             ("--indirect hybrid --hybrid-detail 1.1", "Invalid numeric option"),
                             ("--indirect surface --probe-density 2", "--probe-density 2 requires"),
                             ("--indirect ddgi --probe-levels 0", "Invalid numeric option"),
                             ("--indirect ddgi --probe-budget 30721", "Invalid numeric option"),
                             ("--indirect surface --probe-scroll on", "Cascade probe options require"),
                             ("--indirect ddgi --gi-debug mix", "Choose a --gi-debug"),
                             ("--indirect splitrc --bounces 2", "Split RC supports one bounce"),
                             ("--indirect splitrc --split-merge off --gi-debug far", "Interval views require"),
                             ("--indirect splitrc --split-rays 65", "Invalid numeric option"),
                             ("--indirect hybrid --split-rays 1", "Split options require"),
                             ("--indirect probes --probe-rays 513", "Invalid numeric option")):
            run("--demo sponza " + flags, reject=error)

        # The same direct lighting remains when we bypass both forms of diffuse GI.
        arcade = "--demo sponza --shot arcade"
        direct, = run(f"{arcade} --indirect off --local traced")
        lit, = run(f"{arcade} {PROBES}")
        bounce = mean(lit) - mean(direct)
        print(f"Arcade probe contribution {bounce:.3f} display codes", flush=True)
        check(bounce > 1, "The probe field contributed no diffuse light")

        indirect = f"{arcade} {PROBES} --gi indirect"
        hw, = run(f"{indirect} --traversal hardware")
        sw, = run(f"{indirect} --traversal compute")
        error = difference(hw, sw)
        print(f"Hardware/compute indirect MAE {error:.4f} display codes", flush=True)
        check(mean(hw) > 1 and error < 1, "Probe ray traversal mismatch")

        # Detail zero must reproduce the probe estimate even on later frames.
        # Fix both traversal paths to eight patch rays. The default still
        # budgets differ on hardware and compute (32 and 8 respectively).
        mix = f"{arcade} --indirect hybrid --probe-rays 32 --rays 8 --gi indirect"
        a, b = run(f"{mix} --hybrid-detail 0", frames=2)
        check(difference(a, hw) < .02 and a == b, "Hybrid double counted GI or fed patches back into probes")
        mixed, = run(f"{mix} --traversal hardware")
        software, = run(f"{mix} --traversal compute")
        surface, = run(f"{arcade} --indirect surface --rays 8 --gi indirect")
        print(f"Hybrid hardware/compute MAE {difference(mixed, software):.4f}", flush=True)
        check(difference(mixed, hw) > .1 and difference(mixed, surface) > .1, "Missing hybrid contribution")
        check(difference(mixed, software) < 1, "Hybrid traversal mismatch")

        # Isolate indirect light, so the glowing meshes or direct illumination
        # alone cannot satisfy the refresh check. Static halves must be stable.
        emitters = "--demo sponza --shot emission"
        on, steady, off, settled = run(f"{emitters} {PROBES} --gi indirect --switch-emission", frames=4)
        print(f"Globe indirect change {mean(on) - mean(off):.3f} display codes", flush=True)
        check(steady == on and settled == off, "Stationary probes changed between identical frames")
        check(mean(on) > mean(off) + .25, "Emissive light change failed to refresh the probes")
        # Include the local-light resolve, as well as a forced field refresh.
        hybrid = "--indirect hybrid --probe-density 2 --probe-rays 32"
        lit, _, dark, _ = run(f"{emitters} {hybrid} --local traced --switch-emission", frames=4)
        check(mean(lit) > mean(dark) + .25, "Hybrid local-light switch had no effect")
        _, before, _, after = run(f"{emitters} {hybrid} --hybrid-detail 0 --gi indirect --switch-emission", frames=4)
        check(mean(before) > mean(after) + .25, "Hybrid probes failed to refresh after emission change")
        local, = run(f"{emitters} --indirect off --local traced")
        control, = run(f"{emitters} --indirect surface --gi direct --local traced")
        check(difference(local, control) < .1, "Bypassing GI changed traced local lighting")

        # --verify moves the doors, restores the exact frame, then changes
        # the sun. An indirect-only view also checks the architecture refit.
        chapel, = run(f"--demo chapel --shot door --door 0 --azimuth 10 --elevation 24 --cloud .1 "
                      f"{PROBES} --gi indirect --verify")
        check(mean(chapel) > 1, "Empty chapel probe field")
        interior, = run(f"--demo chapel --shot door --door 0 --azimuth 10 --elevation 24 --cloud .1 "
                        f"{hybrid} --gi indirect --verify")
        check(mean(interior) > 1, "Empty chapel hybrid result")
        land, = run(f"--world reach --shot trail --wind 0 {PROBES} --gi indirect")
        check(mean(land) > 1, "Empty terrain probe field")
        print(f"Chapel and terrain indirect means {mean(chapel):.2f}, {mean(land):.2f}", flush=True)
        print("Probe field checks passed", args.api)


if __name__ == "__main__":
    main()
