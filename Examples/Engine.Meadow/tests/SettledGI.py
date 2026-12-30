"""Check how much of the surface stability gain remains after the initial updates."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from Hybrid import game, modes, views, W, H, header


def capture(args, mode, temp):
    path = temp / "series.ppm"
    flags = (f"--{args.api} --demo sponza --shot arcade --width {W} --height {H} "
             f"--sequence 192 {modes[mode]}")
    path.unlink(missing_ok=True)
    subprocess.run([args.game, *flags.split(), "--capture", path], check=True, timeout=240, stdout=subprocess.DEVNULL)
    raw = np.memmap(path, dtype=np.uint8, mode="r", shape=(192, len(header) + W*H*3))
    assert np.all(raw[:, :len(header)] == np.frombuffer(header, dtype=np.uint8))
    x0, y0, x1, y1 = views["arcade"][1]
    rgb = raw[:, len(header):].reshape(192, H, W, 3)[:, y0:y1, x0:x1].astype(np.int32)
    y = (rgb @ [77, 150, 29] + 128) >> 8
    flicker = [float(abs(np.diff(y[i:i+48], axis=0)).mean()) for i in range(0, 192, 48)]
    print(mode, flicker, flush=True)
    return {"flags": flags, "sha256": hashlib.sha256(raw).hexdigest(), "heldFlicker": flicker}


def reset(args, temp, change):
    """The first post-cut or relit frame must match ordinary live sampling."""
    w, h, count = 640, 360, 96
    header = f"P6\n{w} {h}\n255\n".encode()
    path = temp / "change.ppm"
    outputs = []
    for mode in ("live", "settle"):
        command = [args.game, "--" + args.api, "--demo", "sponza", "--shot", "emission", "--gi", "indirect",
                   "--surface-accumulation", mode, "--width", str(w), "--height", str(h),
                   "--sequence", str(count), "--capture", path, *change.split()]
        subprocess.run(command, check=True, timeout=120, stdout=subprocess.DEVNULL)
        stride = len(header) + w*h*3
        with path.open("rb") as stream:
            stream.seek(stride * (count//2-1))
            samples = np.frombuffer(stream.read(4*stride), dtype=np.uint8).reshape(4, stride)
            outputs.append(samples[:, len(header):].astype(np.int16))
    live, settle = outputs
    if np.array_equal(settle[0], live[0]) or abs(settle[1]-settle[0]).mean() < 1:
        raise RuntimeError(f"No observable stationary integration or change for {change}")
    if not np.array_equal(settle[1:], live[1:]):
        raise RuntimeError(f"Stale indirect light after {change}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--api", choices=("d3d12", "vulkan"), default="d3d12")
    parser.add_argument("--game", type=Path, default=game)
    args = parser.parse_args()
    args.out.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=args.out.parent) as temp:
        results = {m: capture(args, m, Path(temp)) for m in ("surface", "stable", "settle", "ddgi4096", "ssilvb")}
        reset(args, Path(temp), "--switch-emission")
        reset(args, Path(temp), "--slide 0.6 --sequence-path cut")
    args.out.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    if results["stable"]["heldFlicker"][-1] >= results["surface"]["heldFlicker"][-1]:
        raise RuntimeError("The converged surface filter did not reduce held-frame changes")
    if results["settle"]["heldFlicker"][-1] >= results["stable"]["heldFlicker"][-1]:
        raise RuntimeError("Stationary integration did not further reduce held-frame changes")
