"""Record or recheck native Briar review runs. Uses only Python's standard library."""

import argparse
import csv
import hashlib
import json
import math
import statistics
import subprocess
from pathlib import Path


def scenarios():
    # The tour is 5,401 samples including tick zero and 30 warm-up frames.
    yield "cold", 600, ["--expedition"]
    yield "warm", 600, ["--expedition"]
    for index in range(1, 6):
        yield f"steady-{index}", 10000, ["--expedition"]
    yield "tour", 5371, ["--camera-route", "--scene", "review.scene.json"]
    yield "paced", 600, ["--expedition", "--paced"]
    yield "indexed", 1200, ["--expedition"]
    yield "unculled", 1200, ["--expedition", "--no-cull"]
    yield "mesh", 1200, ["--expedition", "--mesh"]
    # Same complete camera path in both runs. The extreme flight can exceed
    # a single worker's throughput, which would spoil an equal-content test.
    yield "serial-tour", 5371, ["--camera-route", "--scene", "review.scene.json", "--serial-stream"]
    yield "live", 1200, ["--stationary"]
    yield "frozen", 1200, ["--stationary", "--freeze-stream"]


def distribution(values):
    ordered = sorted(values)
    if not ordered or any(not math.isfinite(x) or x < 0 for x in ordered):
        raise ValueError("Invalid trace interval")
    return {f"p{p}": ordered[(len(ordered) * p - 1) // 100] for p in (50, 95, 99)} | {"worst": ordered[-1]}


def analyze(trace, expected):
    delivery, cpu, graphics, outliers = [], [], [], []
    for sample, row in enumerate(trace, 1):
        if int(row["sample"]) != sample:
            raise ValueError("Missing or reordered frame")
        costs = [int(row[k]) for k in ("pollAcquireNs", "updateSubmitNs", "presentNs", "graphicsSpanNs")]
        if min(costs) < 0:
            raise ValueError("Negative duration")
        elapsed = sum(costs[:3]) / 1e6
        delivery.append(elapsed)
        cpu.append(costs[1] / 1e6)
        graphics.append(costs[3] / 1e6)
        if elapsed > 33.3:
            dominant = ("poll/acquire", "update/submit", "present")[costs.index(max(costs[:3]))]
            outliers.append({"frame": sample, "ms": elapsed, "largestHostInterval": dominant, **row})
    if len(delivery) != expected:
        raise ValueError(f"Expected {expected} frames, found {len(delivery)}")
    return dict(delivery=distribution(delivery), cpu=distribution(cpu), graphics=distribution(graphics),
                outliers=outliers)


def check(path, api, name, count, flags):
    record = json.loads(path.read_text(encoding="utf-8"))
    with path.with_suffix(".json.csv").open(newline="", encoding="utf-8") as file:
        stats = analyze(csv.DictReader(file), count)
    if record["api"].lower() != api or record["samples"] != count or record["warmup"] != 30:
        raise ValueError(f"{name} has a different API, frame count or warm-up")
    if (record["software"] or record["validation"] or record["assertions"]
            or record["configuration"] not in (None, "Release")):
        raise ValueError("Expected a native, validation-off release player")
    if (record["width"], record["height"], record["shadowSize"]) != (2560, 1440, 2048):
        raise ValueError("Reference extent or shadows changed")
    if (not record["temporalBytes"] or not record["probeBytes"] or not record["wind"] or record["dusk"]
            or record["world"] != "forest" or record["pyramidBytes"] or record["scRgb"]):
        raise ValueError("Reference lighting or reconstruction changed")
    if (record["geometry"] != ("mesh" if "--mesh" in flags else "indexed")
            or record["culling"] != ("--no-cull" not in flags)
            or record["frozenStream"] != ("--freeze-stream" in flags)
            or record["vsyncRequested"] != ("--paced" in flags)
            or record["streamWorkers"] != (1 if "--serial-stream" in flags else 6)):
        raise ValueError(f"{name} did not use the requested comparison path")
    route = "Stationary" if "--stationary" in flags else "Camera" if "--camera-route" in flags else "Expedition"
    if record["benchmark"] != f"Engine.Forest.{route}" or not all(flag in record["command"] for flag in flags):
        raise ValueError(f"{name} route mismatch")
    for p in ("p50", "p95", "p99", "worst"):
        if abs(stats["delivery"][p] - record[p + "Ms"]) > 0.000001:
            raise ValueError("Frame trace disagrees with player record")
    if abs(stats["graphics"]["p95"] - record["graphicsSpanP95Ms"]) > .000001:
        raise ValueError("Queue trace disagrees with player record")
    grove = [cost for cost in record["gpuTimings"] if cost["pass"] == "Grove"]
    if len(grove) != 1 or grove[0]["samples"] != count:
        raise ValueError("Incomplete GPU coverage")
    stream = record["wilderness"]
    misses = stream["innerCellMisses"]
    issues = []
    if misses:
        issues.append(f"{misses} missing cells")
    if stream["coldCuts"] or stream["preparedCuts"] != int(route == "Camera"):
        issues.append("unexpected camera cut or missing preload")
    if record["peakPending"] > 24 or stream["peakUpdateBytes"] > 8100000:
        issues.append("streaming limits")
    if name.startswith("steady-"):
        if stats["delivery"]["p95"] > 16.67 or stats["delivery"]["p99"] > 20:
            issues.append("delivery")
        if stats["cpu"]["p95"] > 8:
            issues.append("CPU")
        if stats["graphics"]["p95"] > 14.5:
            issues.append("graphics")
        if stats["outliers"]:
            issues.append("review frames above 33.3 ms")
        if not record["peakWorkingSetBytes"] or record["peakWorkingSetBytes"] > (6 << 30):
            issues.append("working set")
        if (not record["peakLocalUsageBytes"] or not record["minimumBudgetBytes"] or
                record["peakLocalUsageBytes"] > min(6 << 30, record["minimumBudgetBytes"] * .8)):
            issues.append("device memory")
    return dict(name=name, samples=count, fps=record["fps"], problems=issues, **stats,
                firstPresentMs=record["firstPresentNs"] / 1e6, peakWorkingSet=record["peakWorkingSetBytes"],
                peakLocalUsage=record["peakLocalUsageBytes"], minimumBudget=record["minimumBudgetBytes"],
                maxRequestFrames=record["maxRequestFrames"], passes=record["gpuTimings"], stream=stream)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def analyze_soak(samples, seconds=1800):
    rows = list(samples)
    if not rows or rows[-1]["drained"] != "1" or int(rows[-1]["pending"]):
        raise ValueError("Missing or incomplete drain")
    previous, frames = 0, 0
    for index, row in enumerate(rows):
        elapsed = float(row["seconds"])
        if not math.isfinite(elapsed) or elapsed < previous or elapsed - previous > 3:
            raise ValueError("Incomplete memory sampling")
        previous = elapsed
        if index + 1 < len(rows) and (row["drained"] != "0" or int(row["frames"]) <= frames):
            raise ValueError("Soak stopped presenting")
        frames = int(row["frames"])
        if not (0 < int(row["workingSet"]) <= 6 << 30 and
                0 < int(row["gpuUsage"]) <= int(row["limit"]) < 6 << 30 and
                int(row["limit"]) <= int(row["gpuBudget"]) * .8):
            raise ValueError("Missing or excessive memory measurement")
        if (int(row["missed"]) or not 0 < int(row["active"]) <= 169 or
                not 0 <= int(row["pending"]) <= 24 or not 0 <= int(row["peakUpload"]) <= 8100000):
            raise ValueError("Streaming exceeded its bounds")
    if previous < seconds:
        raise ValueError("Soak ended early")
    result = dict(seconds=previous, samples=len(rows), frames=frames, reversals=frames // 48)
    for name in ("gpuUsage", "workingSet", "pending", "peakUpload"):
        values = [int(row[name]) for row in rows]
        result[name] = dict(peak=max(values), firstMinuteMedian=statistics.median(values[:60]),
                            lastMinuteMedian=statistics.median(values[-60:]), drained=values[-1])
    return result


def measure(args):
    output = args.output.resolve()
    if args.player:
        player = args.player.resolve(strict=True)
        root = player.parent.parent
        source = args.checkout.resolve(strict=True)

        def git(*options):
            return subprocess.check_output(["git", *options], cwd=source, text=True).strip()

        if git("status", "--porcelain", "--untracked-files=no"):
            raise ValueError("Use the clean checkout that produced the player")
        inputs = [player, root / "briar.scene.json", root / "review.scene.json"]
        for scene in inputs[1:]:
            if digest(scene) != digest(source / "Examples" / "Engine.Forest" / "content" / scene.name):
                raise ValueError(f"Scene does not match the recorded checkout: {scene.name}")
        metadata = dict(revision=git("rev-parse", "HEAD"), submodules=git("submodule", "status").splitlines(),
                        sha256={path.name: digest(path) for path in inputs}, api=args.api)
        output.mkdir(parents=True, exist_ok=False)
        (output / "source.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    elif json.loads((output / "source.json").read_text(encoding="utf-8"))["api"] != args.api:
        raise ValueError("Mismatched API")
    results, failed = [], []
    for name, count, flags in scenarios():
        path = output / (name + ".json")
        if args.player:
            command = [str(player), "--" + args.api, "--taa", "--width", "2560", "--height", "1440",
                       "--benchmark", str(count), "--trace", "--gpu-timings", "--record", str(path), *flags]
            with (output / (name + ".log")).open("w", encoding="utf-8") as log:
                process = subprocess.run(command, cwd=root, stdout=log, stderr=subprocess.STDOUT, timeout=600)
            (output / (name + ".exit")).write_text(str(process.returncode), encoding="utf-8")
        try:
            status = int((output / (name + ".exit")).read_text(encoding="utf-8"))
            if status:
                raise ValueError(f"player exited with {status}")
            result = check(path, args.api, name, count, flags)
        except (ValueError, KeyError, TypeError, OSError) as exc:
            failed.append({"name": name, "reason": str(exc)})
            print(f"{name} failed: {exc}", flush=True)
            continue
        results.append(result)
        print(name, round(result["fps"], 1), result["delivery"], result["problems"], flush=True)
    steady = [r for r in results if r["name"].startswith("steady-")]
    rates = [r["fps"] for r in steady]
    summary = dict(api=args.api, failures=failed, runs=results)
    if len(rates) == 5:
        summary.update(meanFps=statistics.mean(rates), stddevFps=statistics.pstdev(rates))
    (output / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return int(bool(failed) or any(result["problems"] for result in results))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--api", choices=("d3d12", "vulkan"))
    mode.add_argument("--soak", action="store_true", help="Check a Windows soak CSV instead of benchmark traces")
    parser.add_argument("--player", type=Path, help="Omit to recheck an existing directory")
    parser.add_argument("--checkout", type=Path, default=Path.cwd())
    args = parser.parse_args()
    if args.soak:
        with args.output.open(newline="", encoding="utf-8") as file:
            print(json.dumps(analyze_soak(csv.DictReader(file)), indent=2))
    else:
        raise SystemExit(measure(args))
