"""Measure daylight Sponza GI in matched stationary and reverse passes. Needs NumPy."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np


game = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
views = {
    "aisle": ("--at -10 3.9 1.53 80 -2", (521, 110, 843, 321)),
    "curtain": ("--shot atrium", (710, 160, 933, 251)),
    "arcade": ("--shot arcade", (382, 167, 598, 368)),
    "gallery": ("--shot gallery", (365, 155, 592, 358)),
}
modes = {
    "surface": "--indirect surface --surface-filter original",
    "spatial": "--indirect surface --surface-filter spatial",
    "stable": "--indirect surface --surface-filter stable",
    "settle": "--indirect surface --surface-filter stable --surface-accumulation settle",
    "probes": "--indirect probes",
    "hybrid": "--indirect hybrid",
    "quarter": "--indirect hybrid --gi-resolution quarter",
    "dense": "--indirect hybrid --probe-density 2",
    "denseProbes": "--indirect probes --probe-density 2",
    "detail": "--indirect hybrid --probe-density 2 --hybrid-detail 0.6",
    "moreRays": "--indirect hybrid --probe-density 2 --probe-rays 256",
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
    "ddgi4096": "--indirect ddgi --probe-budget 4096",
    "ddgi32": "--indirect ddgi --probe-rays 32",
    "ddgi128": "--indirect ddgi --probe-rays 128",
    "allCells": "--indirect ddgi --probe-budget 30720",
    "locked": "--indirect ddgi --probe-scroll off",
    "unmoved": "--indirect ddgi --probe-relocate off",
    "unclassified": "--indirect ddgi --probe-classify off",
    "fixed": "--indirect ddgi --probe-levels 1",
    "broad": "--indirect ddgi --probe-levels 1 --probe-directional off",
    "reference": "--gi reference",
    "direct": "--gi direct",
}
W, H = 960, 540
header = f"P6\n{W} {H}\n255\n".encode()


def capture(args, scratch, name, mode, slide):
    pose, (x0, y0, x1, y1) = views[name]
    flags = f"--demo sponza {pose} {modes[mode]}"
    if args.one_bounce:
        flags += " --bounces 1"
    frames = 65 if slide else 1 if mode == "reference" else 4 if mode == "direct" else args.hold
    if slide:
        flags += " --slide .35 --sequence-path reverse"
    if frames > 1:
        flags += f" --sequence {frames}"
    path = scratch / "series.ppm"
    path.unlink(missing_ok=True)
    command = [str(args.game), "--" + args.api, "--width", str(W), "--height", str(H), *flags.split()]
    run = subprocess.run([*command, "--capture", path], capture_output=True, timeout=180, text=True)
    marker = ("Split RC |" if "--indirect splitrc" in flags else
              "DDGI |" if "--indirect ddgi" in flags else
              "Hybrid GI |" if "--indirect hybrid" in flags else
              "Irradiance probes |" if "--indirect probes" in flags else
              "Reference |" if mode == "reference" else "Surface cache |")
    if run.returncode or marker not in run.stdout:
        raise RuntimeError(f"{flags}\n{run.stdout}\n{run.stderr}")
    raw = np.fromfile(path, dtype=np.uint8).reshape(frames, len(header) + 3*W*H)
    assert np.all(raw[:, :len(header)] == np.frombuffer(header, dtype=np.uint8))
    full = raw[:, len(header):].reshape(frames, H, W, 3)
    crop = full[:, y0:y1, x0:x1].astype(np.int32)
    y = (crop @ [77, 150, 29] + 128) >> 8
    if not slide:
        (args.out / f"{name}-{mode}.ppm").write_bytes(raw[-1].tobytes())
    return y, {"flags": flags, "sha256": hashlib.sha256(raw).hexdigest()}


def measure(args, scratch, name):
    report = {"crop": views[name][1], "results": {}}
    ref = direct = None
    for mode in ["reference", "direct", *args.modes]:
        held, pose = capture(args, scratch, name, mode, False)
        result = {"held": pose, "mean": float(held[-1].mean())}
        report["results"][mode] = result
        if mode == "reference":
            ref = held[-1]
            continue
        if mode == "direct":
            direct = held[-1]
            continue
        slide, result["motion"] = capture(args, scratch, name, mode, True)
        delta = abs(np.diff(held[args.warmup:], axis=0))
        pairs = abs(slide[12:30] - slide[35:53][::-1])
        diff = abs(held[-1]-ref)
        result.update(
            heldFlicker=float(delta.mean()), heldP99=float(np.percentile(delta, 99)),
            heldJumps=int((delta >= 5).sum()), matchedPoseError=float(pairs.mean()),
            matchedP99=float(np.percentile(pairs, 99)),
            jumps=int((abs(np.diff(slide[12:], axis=0)) >= 20).sum()),
            brightOutliers=int(((held[-1] > ref + 25) & (ref < 35) & (direct < 35)).sum()),
            referenceError=float(diff.mean()), referenceP95=float(np.percentile(diff, 95)),
        )
        # Block-average signed error to separate broad mottling from fine noise.
        residual = (held[-1] - ref).astype(float)
        result["bias"] = float(residual.mean())
        result["spread"] = {}
        for side in (8, 16, 32):
            rows, cols = (dim // side for dim in residual.shape)
            blocks = residual[:rows * side, :cols * side].reshape(rows, side, cols, side)
            result["spread"][str(side)] = float(blocks.mean(axis=(1, 3)).std())
        print(name, mode, "flicker, return, error, outliers, mean, reference",
              *(round(result[k], 4) for k in ("heldFlicker", "matchedPoseError", "referenceError",
                                            "brightOutliers", "mean")), round(float(ref.mean()), 3), flush=True)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--hold", type=int, default=48, help="Stationary frames per technique")
    parser.add_argument("--warmup", type=int, default=16, help="Ignore these initial frames in the flicker score")
    parser.add_argument("--game", type=Path, default=game)
    parser.add_argument("--api", choices=("d3d12", "vulkan"), default="d3d12")
    parser.add_argument("--views", nargs="+", choices=views, default=list(views))
    parser.add_argument("--modes", nargs="+", choices=list(modes)[:-2], default=["surface", "hybrid", "dense"])
    parser.add_argument("--one-bounce", action="store_true", help="Match the Split RC bounce limit in the reference")
    args = parser.parse_args()
    if args.warmup < 0 or args.hold < args.warmup + 2:
        parser.error("Leave at least two stationary frames after warmup")
    if any("--indirect splitrc" in modes[mode] for mode in args.modes) and not args.one_bounce:
        parser.error("Use --one-bounce for comparisons including Split RC")
    args.out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(prefix="NGIN hybrid ") as folder:
        results = {view: measure(args, Path(folder), view) for view in args.views}
    (args.out / "metrics.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
