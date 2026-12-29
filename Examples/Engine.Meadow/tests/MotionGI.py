"""Measure out-and-back camera turns. Optionally encode lossless ungraded crops with Pillow."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np

from Hybrid import game, modes


def turn(args, mode, scratch):
    width, height, frames = 640, 360, 65
    flags = (f"--{args.api} --validation --demo sponza --shot arcade --width {width} --height {height} "
             f"--sequence {frames} --turn 18 --sequence-path reverse --traversal {args.traversal} {modes[mode]}")
    path = scratch / f"{mode}.ppm"
    run = subprocess.run([args.game, *flags.split(), "--capture", path], capture_output=True, timeout=180, text=True)
    log = run.stdout + run.stderr
    if run.returncode or re.search(r"validation error|\bERROR:|VUID-", log, re.I):
        raise RuntimeError(f"{flags}\n{log}")
    header = f"P6\n{width} {height}\n255\n".encode()
    raw = np.fromfile(path, dtype=np.uint8).reshape(frames, len(header) + 3*width*height)
    assert np.all(raw[:, :len(header)] == np.frombuffer(header, dtype=np.uint8))
    # Retain the same static screen rectangle for all modes. The end wall
    # crosses this region and the nearest curtain occludes it during the turn.
    crop = (168, 102, 392, 246)
    x0, y0, x1, y1 = crop
    pixels = raw[:, len(header):].reshape(frames, height, width, 3)[:, y0:y1, x0:x1]
    y = (pixels.astype(np.int32) @ [77, 150, 29] + 128) >> 8
    difference = abs(y[12:30] - y[35:53][::-1])
    if args.clips:
        from PIL import Image
        clip = args.out / f"turn-{mode}.png"
        images = [Image.fromarray(frame) for frame in pixels[::2]]
        images[0].save(clip, save_all=True, append_images=images[1:], loop=0, duration=83, blend=0)
        with Image.open(clip) as check:
            assert check.n_frames == len(images)
            for i, original in enumerate(images):
                check.seek(i)
                assert check.tobytes() == original.tobytes()
    print(mode, "return", difference.mean(), "p99", np.percentile(difference, 99), flush=True)
    return {"flags": flags, "crop": crop, "sha256": hashlib.sha256(raw).hexdigest(),
            "return": float(difference.mean()), "p99": float(np.percentile(difference, 99))}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--api", choices=("d3d12", "vulkan"), default="d3d12")
    parser.add_argument("--traversal", choices=("hardware", "compute"), default="hardware")
    parser.add_argument("--game", type=Path, default=game)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--clips", action="store_true")
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(prefix="NGIN turn ") as folder:
        results = {m: turn(args, m, Path(folder)) for m in
                   ("surface", "stable", "ddgi4096", "gtao", "filtered", "visibility", "ssilvb")}
    (args.out / "turn.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    if args.traversal == "hardware" and results["stable"]["return"] >= results["surface"]["return"]:
        raise RuntimeError("Extended warmup did not improve the arcade turn")
