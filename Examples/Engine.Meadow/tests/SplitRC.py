"""Check Split RC against matched unsplit rays and an analytic emitter enclosure."""
import argparse
from array import array
import math
from pathlib import Path
import re
from statistics import fmean
import subprocess
import tempfile

from ProbeRoom import GAME, H, RECEIVER, W, check, region


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--game", type=Path, default=GAME)
    parser.add_argument("--traversal", choices=("hardware", "compute"))
    parser.add_argument("--rays", type=int, default=8)
    args = parser.parse_args()
    traversal = ["--traversal", args.traversal] if args.traversal else []
    header = f"PF\n{W} {H}\n-1.0\n".encode()

    with tempfile.TemporaryDirectory(prefix="NGIN split RC ") as folder:
        ppm, pfm = Path(folder) / "room.ppm", Path(folder) / "room.pfm"
        accounting = {}

        def capture(view):
            ppm.unlink(missing_ok=True)
            pfm.unlink(missing_ok=True)
            diagnostic = [] if view == "merged" else ["--gi-debug", view]
            if view == "adaptive":
                diagnostic = ["--split-contact", "on"]
            command = [args.game, "--" + args.api, "--validation", "--width", str(W), "--height", str(H),
                       "--demo", "sponza", "--probe-room", "uniform", "--aa", "native", "--gi", "indirect",
                       "--indirect", "splitrc", "--split-rays", str(args.rays), *traversal, *diagnostic,
                       "--capture", ppm, "--capture-hdr", pfm]
            run = subprocess.run(command, capture_output=True, timeout=120, text=True)
            log = run.stdout + run.stderr
            check(run.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                  f"{view}\n{log}")
            counts = re.search(r"Split RC cells=(\d+)/\d+,(\d+)/\d+,(\d+)/\d+ "
                               r"rejectedSamples=0,0,0 fallbackCells=0 intervalSamples=(\d+),(\d+),(\d+)", log)
            check(counts, f"{view} missing counters or unexpected overflow in small room\n{log}")
            fine, mid, far, first, second, third = map(int, counts.groups())
            if view == "exact":
                check(mid == far == 0 and "depositBytes=0" in log, "Unsplit control built interval data")
            else:
                check(fine > mid > far > 0, f"{view} unexpected occupancy {counts.groups()}")
            check(first == fine * args.rays and first > second > third > 0,
                  f"{view} inconsistent path accounting {counts.groups()}")
            if view == "adaptive":
                counts = re.search(r"shortRays=(\d+) shortHits=(\d+)", log)
                check(counts, "Missing adaptive counters")
                extra, hits = map(int, counts.groups())
                check(0 <= hits <= extra <= first, "Invalid adaptive sample accounting")
                if args.rays >= 8:
                    check(extra > 0, "No short rays in the uniform test room")
            accounting[view] = (first, second, third)
            data = pfm.read_bytes()
            check(data.startswith(header) and len(data) == len(header) + 12 * W * H, "Invalid native PFM")
            rgb = array("f", data[len(header):])
            check(all(math.isfinite(x) and x >= 0 for x in rgb), f"{view} non-finite or negative result")
            return rgb

        merged = capture("merged")
        check(merged == capture("merged"), "Identical stills changed with dispatch order")
        refined = capture("adaptive")
        check(accounting["merged"] == accounting["adaptive"], "Refinement changed the long rays")
        check(abs(fmean(region(refined, RECEIVER)) - .4) < .002, "Refinement biased uniform light")
        exact = capture("exact")
        check(accounting["merged"] == accounting["exact"], "Direct integration used a different ray budget")
        near, mid, far = (capture(name) for name in ("near", "mid", "far"))
        coverage = capture("coverage")
        transmission = capture("transmittance")

        # Use the central receiver to exclude emitters and grazing edges.
        control = list(region(merged, RECEIVER))
        reference = list(region(exact, RECEIVER))
        error = fmean(abs(a - b) for a, b in zip(control, reference))
        check(abs(fmean(reference) - .4) < .01 and error < .005, "Constant radiance changed after splitting")
        check(fmean(list(region(coverage, RECEIVER))[1::3]) > .99, "Incomplete central receiver coverage")

        # Include the back wall edges here so all intervals see real hits.
        # With constant incident radiance 0.4, the contribution per interval
        # is 0.4 times the decrease in transmitted energy across its endpoints.
        energy = [0., 0., 0.]
        worst = 0.
        for i in range(0, len(coverage), 3):
            if coverage[i+1] < .99:
                continue
            t0, t1, sky = transmission[i:i+3]
            check(1 >= t0 >= t1 >= sky == 0, "Invalid transmittance or sky leak in the enclosed room")
            parts = (near[i], mid[i], far[i])
            expected = (.4 * (1 - t0), .4 * (t0 - t1), .4 * t1)
            energy = [a + b for a, b in zip(energy, parts)]
            worst = max(worst, abs(sum(parts) - merged[i]), *(abs(a-b) for a, b in zip(parts, expected)))
        check(min(energy) > 0, "An interval never contributed")
        check(worst < .002, "Broken interval composition or blocker transmission")
        print(f"Split RC E/pi {fmean(control):.6f}, matched-ray MAE {error:.6f}, "
              f"worst interval error {worst:.6f}")


if __name__ == "__main__":
    main()
