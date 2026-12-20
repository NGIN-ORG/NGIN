"""Run the four prebuilt Base trees serially, or recheck their saved evidence."""

import argparse
import csv
import hashlib
import math
import re
import subprocess
from collections import defaultdict
from pathlib import Path
from statistics import median

VERSIONS = ("original", "checkpoint", "ce18418", "candidate")
IO = ("IORuntime", "IORuntimeFile", "IORuntimeNetwork")
LIMITS = Path(__file__).resolve().parents[2] / "Dependencies/NGIN/NGIN.Base/docs/measurements/stabilization-runtime.csv"


def trials():
    for index in range(5):
        order = VERSIONS[index % 4:] + VERSIONS[:index % 4]
        for fixture in IO:
            for version in order:
                yield version, fixture, index
        for version in order:
            if version != "original":
                yield version, "AsyncRuntime", index
            if version in ("ce18418", "candidate"):
                yield version, "IORuntimeMixed", index
    for fixture in ("AsyncRuntime", "IORuntime", "IORuntimeFile"):
        yield "candidate", fixture + "Allocation", 0


def measure(root, evidence):
    with (evidence / "processes.csv").open("x", newline="") as log:
        writer = csv.writer(log)
        writer.writerow(("sample", "sha256", "exit"))
        for version, fixture, index in trials():
            binary = root / version / "build/benchmarks/benchmarks/Release" / (fixture + "Benchmarks")
            name = f"{version}-{binary.name}-{index}.txt"
            print(name, flush=True)
            with (evidence / name).open("x") as output:
                result = subprocess.run([binary], stdout=output, stderr=subprocess.STDOUT, timeout=180)
            writer.writerow((name, hashlib.sha256(binary.read_bytes()).hexdigest(), result.returncode))
            log.flush()
            result.check_returncode()


def read_samples(evidence):
    values = defaultdict(list)
    for version, fixture, index in trials():
        path = evidence / f"{version}-{fixture}Benchmarks-{index}.txt"
        if not path.stat().st_size:
            raise ValueError(f"Empty result in {path}")
        if fixture not in IO:
            continue
        mode = None
        for line in path.read_text().splitlines():
            fields = dict(re.findall(r"(\w+)=([^ ]+)", line))
            if not fields:
                continue
            key = line.split()[0].split("=")[0]
            if key == "file_backend":
                mode = fields["requested"]
            if key in ("file_backend", "file_stat", "files_idle"):
                key += f":{mode}"
            if fixture == "IORuntimeNetwork":
                key += ":" + fields["sockets"]
            if "samples" in fields and fields["samples"] != "2000":
                raise ValueError(f"Unexpected sample count in {path}")
            for metric, value in fields.items():
                values[version, f"{fixture}Benchmarks / {key}", metric].append(float(value))
    return values


def report(evidence):
    values = read_samples(evidence)
    with LIMITS.open() as source:
        limits = list(csv.DictReader(source))
    if len({(row["workload"], row["metric"]) for row in limits}) != 47 or len(limits) != 47:
        raise ValueError("Expected 47 distinct baseline comparisons")
    failures = 0
    with (evidence / "comparison.csv").open("w", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow(("workload", "metric", *VERSIONS, "min", "max", "limit_multiplier",
                         "matched_pass", "historical", "historical_pass"))
        for row in limits:
            key = row["workload"], row["metric"]
            samples = [values[(version, *key)] for version in VERSIONS]
            if any(len(s) != 5 or not all(math.isfinite(x) and x >= 0 for x in s) for s in samples):
                raise ValueError(f"Missing or invalid timing samples for {key}")
            medians = list(map(median, samples))
            factor = float(row["limit_multiplier"])
            historical = row["historical"]
            matched_pass = medians[-1] <= medians[0] * factor
            historical_pass = medians[-1] <= float(historical) * factor if historical else ""
            writer.writerow((*key, *medians, min(samples[-1]), max(samples[-1]), factor,
                             matched_pass, historical, historical_pass))
            if not matched_pass or historical_pass is False:
                failures += 1
                print(*key, f"median={medians[-1]} matched={matched_pass} historical={historical_pass}")
    print(f"{failures} of 47 comparisons missed at least one applicable limit")
    for workload in ("IORuntimeBenchmarks / network_idle", "IORuntimeBenchmarks / network_pending_idle",
                     "IORuntimeNetworkBenchmarks / idle:8", "IORuntimeNetworkBenchmarks / idle:1024"):
        before, after = (values[v, workload, "cpu_us"] for v in ("original", "candidate"))
        if len(before) != 5 or len(after) != 5 or median(before) <= 0:
            raise ValueError(f"Missing idle reference for {workload}")
        passed = median(after) <= 0.2 * median(before)
        print(workload, f"CPU reduction={1 - median(after) / median(before):.2%} pass={passed}")
        failures += not passed
    for metric in ("network_cancel_us", "network_stop_us"):
        samples = values["candidate", f"IORuntimeBenchmarks / {metric}", metric]
        if len(samples) != 5:
            raise ValueError(f"Missing measurements for {metric}")
        passed = median(samples) < 1000
        print(metric, f"median={median(samples)} pass={passed}")
        failures += not passed
    return int(failures != 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="directory containing four build trees and evidence/")
    parser.add_argument("--report-only", action="store_true", help="recalculate from existing samples")
    args = parser.parse_args()
    evidence = args.root / "evidence"
    if not args.report_only:
        measure(args.root, evidence)
    raise SystemExit(report(evidence))
