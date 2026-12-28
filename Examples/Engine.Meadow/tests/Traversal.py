"""Reproduce the Windows M8 and M8.5 flights or audit existing --trace CSVs.

Run with an empty output directory to time a staged player. --audit only
reads previously recorded traces. Leave the benchmark window unoccluded.
"""
import argparse
import csv
import math
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[3]
GAME = ROOT / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"

# Arguments, frame count. Time consecutive presentations, excluding warm-up.
CASES = {
    **{f"native{i}": ("--d3d12", 10000) for i in range(1, 6)},
    "mesh": ("--d3d12 --mesh", 2000),
    "vk": ("--vulkan", 2000),
    "vkmesh": ("--vulkan --mesh", 2000),
    "reverse": ("--d3d12 --budget 128 --reverse --laps 2 --cold", 2900),
    "cuts": ("--d3d12 --budget 64 --drops --cold", 1000),
    "sector": ("--d3d12 --world sector", 2000),
    "dense": ("--d3d12 --world stress", 2000),
    "cluster": ("--d3d12 --crowns cluster", 2000),
    "impostor": ("--d3d12 --crowns impostor", 2000),
    "voxel": ("--d3d12 --crowns voxel", 2000),
    "raw": ("--d3d12 --no-temporal", 2000),
}
SURFACES = {
    "scalable": ("--d3d12 --profile scalable", 2000),
    "high": ("--d3d12 --profile high", 2000),
    "ultra": ("--d3d12 --profile ultra", 2000),
    "bare": ("--d3d12 --grass 0", 2000),
}
CASES.update(SURFACES)


def audit(name, path):
    options, length = CASES[name]
    words = options.split()
    budget = {"scalable": 448, "ultra": 1536}.get(name, 768)
    if "--budget" in words:
        budget = int(words[words.index("--budget") + 1])
    with path.open(newline="") as stream:
        samples = list(csv.DictReader(stream))
    if len(samples) != length:
        raise ValueError(f"{name} expected {length} frames, found {len(samples)}")
    fields = {k: [float(row[k]) for row in samples] for k in samples[0]}
    if not all(math.isfinite(x) for column in fields.values() for x in column):
        raise ValueError(f"{name} invalid sample")
    if min(fields["ms"]) <= 0 or fields["frame"] != list(range(length)):
        raise ValueError(f"{name} invalid time or frame index")
    if min(fields["visible"]) <= 0 or min(fields["bytes"]) <= 0 or max(fields["bytes"]) > budget * 2**20:
        raise ValueError(f"{name} empty view or exceeded resident geometry budget")
    if not 0 <= min(fields["pending"]) <= max(fields["pending"]) <= 12:
        raise ValueError(f"{name} page queue out of range")
    if name in SURFACES or "surface_bytes" in fields:
        cap = 48 if name == "scalable" else 164
        if len(set(fields["surface_bytes"])) != 1 or not 0 < fields["surface_bytes"][0] <= cap * 2**20:
            raise ValueError(f"{name} surface payload exceeded its budget or changed during flight")
        blades = fields["grass_triangles"]
        if min(blades) < 0 or (name == "bare" and max(blades) != 0):
            raise ValueError(f"{name} invalid grass workload")
        if name not in ("bare", "cuts", "reverse") and max(blades) <= 0:
            raise ValueError(f"{name} no grass rendered")
    if not max(fields["blends"]) or max(fields["evictions"]) == 0:
        raise ValueError(f"{name} never exercised transitions or eviction")
    for metric in ("loads", "evictions", "stale", "denied", "uploaded"):
        column = fields[metric]
        if any(b < a for a, b in zip(column, column[1:])):
            raise ValueError(f"{name} cumulative {metric} went backwards")
    if name == "reverse":
        if fields["progress"][0] != 1 or fields["progress"][-1] != 1 or min(fields["progress"]) > .001:
            raise ValueError("Did not reach both ends of the route")
    elif name == "cuts":
        if len(set(fields["progress"])) != 9:
            raise ValueError("Missing teleport destination")
    elif fields["progress"][0] != 0 or fields["progress"][-1] != 1:
        raise ValueError(f"{name} incomplete flight")
    ordered = sorted(fields["ms"])

    def quantile(q):
        return ordered[math.ceil(q * length) - 1]

    late = [i for i, t in enumerate(fields["ms"]) if t > 33.3]
    print(f"{name}: {length} frames, {1000 * length / sum(ordered):.2f} fps, "
          f"p50 {quantile(.5):.3f}, p95 {quantile(.95):.3f}, p99 {quantile(.99):.3f}, "
          f"max {ordered[-1]:.3f} ms, over 33.3 {late}, "
          f"peak {max(fields['bytes']) / 2**20:.1f} MiB, "
          f"fallback frames {sum(n > 0 for n in fields['fallback'])}, denied {int(max(fields['denied']))}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--audit", action="store_true", help="Only inspect the recorded CSVs")
    parser.add_argument("--case", choices=CASES, action="append", help="Limit to specific runs")
    args = parser.parse_args()
    if not args.audit:
        args.directory.mkdir(parents=True, exist_ok=True)
    names = args.case or CASES
    if args.audit and not args.case and not any((args.directory / (key + ".csv")).exists() for key in SURFACES):
        names = [name for name in CASES if name not in SURFACES]
    for name in names:
        options, length = CASES[name]
        output = args.directory / (name + ".csv")
        if not args.audit:
            if output.exists():
                raise FileExistsError(output)
            flags = options.split()
            if "--world" not in flags:
                flags += ["--world", "reach"]
            command = [GAME, "--shot", "flight", "--width", "2560", "--height", "1440",
                       "--benchmark", str(length), "--trace", output, *flags]
            with output.with_suffix(".log").open("x") as log:
                subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, timeout=600, check=True)
        audit(name, output)


if __name__ == "__main__":
    main()
