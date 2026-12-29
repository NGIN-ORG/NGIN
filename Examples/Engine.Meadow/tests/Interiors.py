"""Dark indoor GI regression checks on the live Windows player.

Run Lighting.py and Shadows.py alongside this for emission switches, sun
movement and the door reveal. This test isolates a held and a moving camera.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile

GAME = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
WIDTH, HEIGHT = 960, 540
HEADER = f"P6\n{WIDTH} {HEIGHT}\n255\n".encode()

# Same poses and half-open crops as the M8.8.1 investigation. Neither Sponza
# view spawns the coloured globes. The chapel keeps its default lanterns.
# Counts are pooled across 52 transitions. Real moving edges count as well,
# so each crop has its own jump count and matched-pose error control.
# The curtain is a supplemental view with no jump reduction target.
VIEWS = {
    "aisle": ("--demo sponza --at -10 3.9 1.53 80 -2", (521, 110, 843, 321), 10549, .515960, 95),
    "vault": ("--demo chapel --shot sanctuary", (340, 48, 580, 134), 6356, 1.123493, 70),
    "curtain": ("--demo sponza --shot atrium", (710, 160, 933, 251), 2689, .381418, None),
}


def luma(data):
    return bytes((77*r + 150*g + 29*b + 128) >> 8 for r, g, b in zip(data[::3], data[1::3], data[2::3]))


def capture(args, folder, name, label, flags, frames):
    pose, box, *_ = VIEWS[name]
    x0, y0, x1, y1 = box
    options = f"{pose} --gi {flags}"
    path = folder / (f"{name}-{label}.ppm" if args.captures else "frame.ppm")
    sequence = ["--sequence", str(frames)] if frames > 1 else []
    path.unlink(missing_ok=True)
    run = subprocess.run([args.game, "--" + args.api, "--validation", "--width", str(WIDTH), "--height", str(HEIGHT),
                          *options.split(), *sequence, "--capture", path], capture_output=True, timeout=120, text=True)
    log = run.stdout + run.stderr
    if run.returncode or re.search(r"validation error|\bERROR:|VUID-|vkAllocateDescriptorSets", log, re.I):
        raise RuntimeError(f"{options}\n{log}")
    size = 3 * WIDTH * HEIGHT
    if path.stat().st_size != frames * (len(HEADER) + size):
        raise RuntimeError(f"Incomplete PPM sequence in {path}")
    result = []
    with path.open("rb") as stream:
        for i in range(frames):
            if stream.read(len(HEADER)) != HEADER:
                raise RuntimeError(f"Bad header at frame {i} in {path}")
            if label == "slide" or i == frames-1:
                rgb = stream.read(size)
                result.append(b"".join(rgb[3*(y*WIDTH+x0):3*(y*WIDTH+x1)] for y in range(y0, y1)))
            else:
                stream.seek(size, 1)
    return result


def difference(a, b):
    return sum(abs(x - y) for x, y in zip(a, b, strict=True)) / len(a)


def measure(surface, reference, direct, slide):
    # Compare identical camera positions on the outward and return legs.
    # Exclude warm-up and the near-stationary frames around the turnaround.
    replay = sum(difference(slide[i], slide[64-i]) for i in range(12, 30)) / 18
    jumps = sum(abs(x - y) >= 20 for a, b in zip(slide[12:], slide[13:]) for x, y in zip(a, b))
    # A missing reconstruction at a thin corner used to substitute sky
    # irradiance. Exclude pixels where either control sees a bright surface.
    bright = sum(s > r + 25 and r < 35 and d < 35 for s, r, d in zip(surface, reference, direct))
    return {
        "jumps": jumps,
        "matchedPoseError": replay,
        "brightOutliers": bright,
        "referenceError": difference(surface, reference),
        "surfaceMean": sum(surface) / len(surface),
        "referenceMean": sum(reference) / len(reference),
        "directMean": sum(direct) / len(direct),
    }


def check_view(args, folder, name):
    pose, box, baseline, replay, goal = VIEWS[name]

    def run(label, flags, frames):
        return [luma(frame) for frame in capture(args, folder, name, label, flags, frames)]

    # Single frame surface captures get extra paths, so the static comparison
    # also uses the live budget. Only the reference uses the 128-ray still.
    result = measure(run("surface", "surface", 48)[-1],
                     run("reference", "reference", 1)[0],
                     run("direct", "direct", 4)[-1],
                     run("slide", "surface --slide .35 --sequence-path reverse", 65))
    reduction = 100 * (baseline - result["jumps"]) / baseline
    replay_reduction = 100 * (1 - result["matchedPoseError"] / replay)
    result.update(pose=pose, crop=box, baselineJumps=baseline, reductionPercent=reduction, goalPercent=goal,
                  baselineMatchedPoseError=replay, matchedPoseReductionPercent=replay_reduction)
    if name == "vault":
        result.update(matchedPoseGoalPercent=70, matchedPoseGoalMet=replay_reduction >= 70)
        print(f"Vault matched pose reduction goal 70% {'met' if replay_reduction >= 70 else 'missed'}", flush=True)
    print(f"{name} jumps {result['jumps']} vs {baseline} ({reduction:.2f}% reduction), "
          f"matched pose error {result['matchedPoseError']:.3f} ({replay_reduction:.2f}% reduction), "
          f"bright outliers {result['brightOutliers']}, "
          f"mean luma surface {result['surfaceMean']:.2f}, direct {result['directMean']:.2f}, "
          f"reference {result['referenceMean']:.2f}, error {result['referenceError']:.3f}", flush=True)

    issues = []
    if goal is not None and reduction < goal:
        issues.append(f"{name} missed {goal}% reduction in large brightness changes")
    if name == "aisle" and result["brightOutliers"]:
        issues.append("Bright pixels in the dark Sponza aisle")
    # Reject hiding instability by turning off bounced light, darkening the
    # entire view or filling the shadows indiscriminately.
    expected = result["referenceMean"] - result["directMean"]
    actual = result["surfaceMean"] - result["directMean"]
    if expected < 1 or not .5 * expected < actual < 1.5 * expected:
        issues.append(f"{name} lost indirect light or excessive fill")
    return result, issues


def check_debug(args, folder):
    def channels(mode):
        image = capture(args, folder, "aisle", mode, mode, 4)[0]
        return image[::3], image[1::3], image[2::3]

    r, g, b = channels("confidence")
    if not (r == g == b and min(r) < max(r)):
        raise RuntimeError("Expected variable grayscale GI confidence")
    r, g, b = channels("rejection")
    if not (any(r) and any(g) and r != g):
        raise RuntimeError("Missing depth or geometric rejection signal")
    r, g, b = channels("bias")
    if r == b or (min(r) == max(r) and min(b) == max(b)):
        raise RuntimeError("Expected variable GI ray origin offsets")
    r, g, b = channels("missing")
    if any(b) or not (any(r) or any(g)):
        raise RuntimeError("Expected missing and recovered samples in red and green")
    counts = {"unresolved": sum(v > 0 for v in r), "recovered": sum(v > 0 for v in g)}
    repair = capture(args, folder, "aisle", "repair", "missing --gi-repair on", 4)[0]
    traced = sum(v > 0 for v in repair[2::3])
    if not traced or repair[1::3] != g or any(max(a, b) != m for a, b, m in
                                               zip(repair[::3], repair[2::3], r, strict=True)):
        raise RuntimeError("Extra rays must repair unsupported receivers only")
    counts["tracedWithRepair"] = traced
    print(f"Aisle coverage {counts}")
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--game", type=Path, default=GAME, help="Override the staged Windows player")
    parser.add_argument("--atrium", action="store_true", help="Also measure the Sponza atrium curtain")
    parser.add_argument("--debug", action="store_true", help="Check GI inspection views in the dark aisle")
    parser.add_argument("--diagnose", action="store_true", help="Report missed quality goals without failing")
    parser.add_argument("--captures", type=Path, help="Keep raw PPM sequences in this directory")
    parser.add_argument("--json", type=Path, help="Save measurements and any missed goals")
    args = parser.parse_args()
    report = {"api": args.api, "width": WIDTH, "height": HEIGHT, "views": {}, "issues": []}
    with tempfile.TemporaryDirectory(prefix="NGIN interiors ") as temp:
        folder = args.captures or Path(temp)
        folder.mkdir(parents=True, exist_ok=True)
        for name in VIEWS:
            if name == "curtain" and not args.atrium:
                continue
            result, issues = check_view(args, folder, name)
            report["views"][name] = result
            report["issues"].extend(issues)
        if args.debug:
            report["aisleCoverage"] = check_debug(args, folder)
    if args.json:
        args.json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    if report["issues"]:
        message = "\n".join(report["issues"])
        if not args.diagnose:
            raise RuntimeError(message)
        print(message)
    else:
        print(f"Indoor lighting checks passed on {args.api}")


if __name__ == "__main__":
    main()
