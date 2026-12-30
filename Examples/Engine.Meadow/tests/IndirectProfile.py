"""Run offscreen GI comparisons. Requires NumPy and a Release Meadow stage."""
import argparse
import csv
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from Hybrid import game

profiles = {
    "surface": "--indirect surface --surface-filter original",
    "spatial": "--indirect surface --surface-filter spatial",
    "stable": "--indirect surface --surface-filter stable",
    "settle": "--indirect surface --surface-filter stable --surface-accumulation settle",
    "hybrid": "--indirect hybrid",
    "split": "--indirect splitrc --split-rays 8",
    "short": "--indirect splitrc --split-rays 8 --split-contact on",
    "exact": "--indirect splitrc --split-rays 8 --split-merge off",
    "split16": "--indirect splitrc --split-rays 16",
    "exact16": "--indirect splitrc --split-rays 16 --split-merge off",
    "exact24": "--indirect splitrc --split-rays 24 --split-merge off",
    "ddgi": "--indirect ddgi",
    "gtao": "--indirect ddgi --probe-budget 4096 --contact-detail gtao",
    "filtered": "--indirect ddgi --probe-budget 4096 --contact-detail filtered",
    "visibility": "--indirect ddgi --probe-budget 4096 --contact-detail visibility",
    "ssilvb": "--indirect ddgi --probe-budget 4096 --contact-detail ssilvb",
    "refine": "--indirect ddgi --probe-budget 4096 --contact-detail ssilvb --probe-refine on",
    "fixed": "--indirect ddgi --probe-levels 1",
    "broad": "--indirect ddgi --probe-levels 1 --probe-directional off",
    "32": "--indirect ddgi --probe-rays 32",
    "128": "--indirect ddgi --probe-rays 128",
    "4096": "--indirect ddgi --probe-budget 4096",
}


def stats(samples):
    return dict(zip(("median", "p95", "worst"), np.percentile(samples, (50, 95, 100)).tolist()))


def measure(args, folder, mode, workload):
    width, height, frames = 2560, 1440, 48
    options = "--shot arcade"
    if workload == "comparison":
        # Match Hybrid.py's daylight crop runs, including the default AA.
        width, height = 960, 540
        options += " --bounces 1"
    elif workload != "steady":
        width, height, frames = 640, 360, 96
        options = {
            "off": "--probe-room uniform --switch-emission",
            "on": "--probe-room uniform --emission 0 --switch-emission",
            "door": "--probe-room divider --door 1 --switch-door",
            "sun": "--shot arcade --sun-sweep 4",
            "cut": "--shot arcade --sequence-path cut --slide 3",
        }[workload]
    if workload in ("off", "on", "door"):
        options += " --gi indirect"
    capture = folder / "test.ppm"
    trace = folder / "trace"
    aa = "" if workload == "comparison" else "--aa native"
    flags = (f"--{args.api} --demo sponza {options} {profiles[mode]} --sequence {frames} "
             f"--width {width} --height {height} {aa} --gpu-timings")
    proc = subprocess.run([args.game, *flags.split(), "--capture", capture, "--trace", trace],
                          text=True, capture_output=True, timeout=300)
    log = proc.stdout + proc.stderr
    if proc.returncode or "0 incomplete" not in log:
        raise RuntimeError(f"{flags}\n{log}")
    passes = {}
    with trace.with_suffix(".gpu.csv").open() as stream:
        for row in csv.DictReader(stream):
            label = row["pass"]
            if label.startswith(("GI ", "DDGI ", "Split RC ")):
                passes.setdefault(label, np.zeros(frames))[int(row["frame"])] += float(row["gpu_ms"])
    total = sum(passes.values())
    if not passes or np.min(total) <= 0:
        raise ValueError(f"Incomplete timing\n{log}")
    settled = slice(8, None)
    result = {"flags": flags, "firstMs": total[0], "totalMs": stats(total[settled]),
              "passesMs": {k: stats(v[settled]) for k, v in passes.items()},
              "events": [line for line in log.splitlines() if line.startswith(("DDGI | frame", "Split RC cells="))]}
    if workload not in ("steady", "comparison"):
        result["switchMs"] = total[frames // 2]
    if workload in ("off", "on", "door"):
        header = f"P6\n{width} {height}\n255\n".encode()
        raw = np.fromfile(capture, dtype=np.uint8).reshape(frames, -1)
        assert np.all(raw[:, :len(header)] == np.frombuffer(header, dtype=np.uint8))
        pixels = raw[:, len(header):].reshape(frames, height, width, 3)
        crop = pixels[:, 330:352, 288:352] if workload == "door" else pixels[:, 126:216, 220:420]
        signal = crop.mean(axis=(1, 2, 3))
        before, after = signal[44:48].mean(), signal[-4:].mean()
        if abs(after - before) < 10:
            raise ValueError(f"Insufficient response {before} -> {after}")
        residual = np.abs((signal[48:] - after) / (before - after))
        result["displayMeans"] = signal.round(3).tolist()
        result["recovery90"] = int(np.max(np.where(residual > .10), initial=-1)) + 2
        if result["recovery90"] > frames // 2:
            result["recovery90"] = None
    capture.unlink()
    print(mode, workload, result["totalMs"], result.get("recovery90"), flush=True)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--api", choices=("d3d12", "vulkan"), default="d3d12")
    parser.add_argument("--game", type=Path, default=game)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--modes", nargs="+", choices=profiles, default=["surface", "hybrid", "ddgi"])
    parser.add_argument("--workloads", nargs="+", choices=("steady", "comparison", "on", "off", "door", "sun", "cut"),
                        default=["steady"])
    args = parser.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    report = {}
    with tempfile.TemporaryDirectory(dir=args.out.parent) as temp:
        for mode in args.modes:
            report[mode] = {}
            for workload in args.workloads:
                report[mode][workload] = measure(args, Path(temp), mode, workload)
                args.out.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
