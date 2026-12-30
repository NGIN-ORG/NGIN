"""Check matched Windows player traces and print per-run and paired frame statistics."""
import argparse
import csv
import math
from pathlib import Path
import re


def read(path):
    metadata = path.with_suffix(".txt").read_text(encoding="utf-8-sig")
    match = re.search(r"working_set_bytes=(\d+) sha256=(\w+)", metadata)
    if not match:
        raise ValueError(f"{path.name} has no completed measurement")
    with path.open(newline="") as stream:
        values = {k: [] for k in next(csv.reader(stream))}
        for i, row in enumerate(csv.reader(stream)):
            if int(row[0]) != i:
                raise ValueError(f"{path.name} missing sample {i}")
            for key, x in zip(values, row, strict=True):
                values[key].append(float(x))
    n = len(values["frame"])
    if n != int(re.search(r"--benchmark (\d+)", metadata)[1]):
        raise ValueError(f"Truncated {path.name}")
    print(path.stem, n, "peak WS MiB", round(int(match[1])/2**20, 2),
          "sampled budget usage MiB", round(max(values["budget_usage"])/2**20, 2),
          "peak samples", int(max(values["cpu_samples"])), "max drops in clip",
          int(max(values["rejected"])), "events lost", int(max(values["rejected_events"])))
    for column in ("wall_ms", "sim_ms", "submit_ms", "gpu_scene_ms", "gpu_particles_ms", "gpu_display_ms"):
        data = values[column]
        if min(data) >= 0:
            report(column, data)
        else:
            print(column, "unavailable or disabled")
    for i, wall in enumerate(values["wall_ms"]):
        if wall > 33.3:
            print("  slow", i, "tick", int(values["tick"][i]), "ms", wall,
                  "submit", values["submit_ms"][i], "GPU passes",
                  *(values[k][i] for k in ("gpu_scene_ms", "gpu_particles_ms", "gpu_display_ms")))
    return values, match[2]


def report(label, data):
    ordered = sorted(data)
    print(label, *(round(ordered[math.ceil(q*len(data))-1], 5) for q in (.5, .95, .99, 1)))


def compare(paths):
    delta, cpu = [], []
    binary = None
    for path in paths:
        control, h0 = read(path)
        enabled, h1 = read(path.with_name(path.name.replace("-off.csv", "-on.csv")))
        if h0 != h1 or binary not in (None, h0) or control["tick"] != enabled["tick"]:
            raise ValueError(f"Player or tick mismatch in {path.name}")
        binary = h0
        if any(control["cpu_samples"]) or max(control["gpu_particles_ms"]) >= 0:
            raise ValueError("Disabled run submitted work")
        paired = [a-b for a, b in zip(enabled["wall_ms"], control["wall_ms"], strict=True)]
        report("paired_wall_ms", paired)
        delta.extend(paired)
        cpu.extend(a+b-c-d for a, b, c, d in zip(enabled["sim_ms"], enabled["submit_ms"],
                                                  control["sim_ms"], control["submit_ms"], strict=True))
    if delta:
        print("Matched", len(delta), binary)
        report("delta_wall_ms", delta)
        report("delta_sim_submit_ms", cpu)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", nargs="?", type=Path, default=Path("build/m10/performance"))
    root = parser.parse_args().directory
    if not any(root.glob("*.csv")):
        parser.error("No traces found")
    print("ms p50 p95 p99 worst")
    compare(sorted(root.glob("pair-*-off.csv")))
    for path in sorted(root.glob("*.csv")):
        if not path.name.startswith("pair-"):
            read(path)
