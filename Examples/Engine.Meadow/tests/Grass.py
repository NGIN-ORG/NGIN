"""Measure how much of the lit image changes when the grass pass is disabled.

Use the same steep downward camera line, resolution and clock at every height.
This measures visible changes including grass shadows. The visible terrain
also changes with elevation, so the numbers cannot prove a smooth handoff.
"""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
GAME = ROOT / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
HEADER = b"P6\n1280 720\n255\n"
PIXELS = 1280 * 720


def measure(api, folder, height, density):
    image = folder / f"{height}-{density}.ppm"
    result = subprocess.run([GAME, "--" + api, "--world", "reach", "--validation",
                             "--width", "1280", "--height", "720", "--at", "0", "16",
                             str(height), "0", "-75", "--grass", str(density),
                             "--capture", image], text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=90)
    report = re.search(r"grass triangles (\d+)", result.stdout)
    if result.returncode or not report or re.search(r"validation error|\bERROR:", result.stdout, re.I):
        raise RuntimeError(result.stdout)
    raw = image.read_bytes()
    if not raw.startswith(HEADER) or len(raw) != len(HEADER) + 3 * PIXELS:
        raise RuntimeError(f"Bad capture at {height} m")
    return raw[len(HEADER):], int(report.group(1))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    api = parser.parse_args().api
    print("height_m,submitted_grass_triangles,changed_pixels,mean_absolute_channel_change")
    with tempfile.TemporaryDirectory(prefix="NGIN grass ") as scratch:
        for height in (1.55, 10, 18, 22, 30, 45, 65, 80, 105, 135, 165, 210):
            on, triangles = measure(api, Path(scratch), height, 1)
            off, disabled = measure(api, Path(scratch), height, 0)
            changed = sum(on[i:i+3] != off[i:i+3] for i in range(0, len(on), 3))
            delta = sum(abs(a-b) for a, b in zip(on, off)) / len(on)
            print(f"{height},{triangles},{changed},{delta:.6f}", flush=True)
            if disabled or (height <= 65 and (not triangles or not changed)):
                raise RuntimeError(f"Missing field response at {height} m")
            if height == 210 and changed:
                raise RuntimeError("Unexpected grass contribution at the high control camera")


if __name__ == "__main__":
    main()
