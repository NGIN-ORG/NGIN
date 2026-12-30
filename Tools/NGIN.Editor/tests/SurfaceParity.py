"""Compare matching live frames in the native editor and Meadow player."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


root = Path(__file__).resolve().parents[3]
editor = root / "build/editor/app/stage/bin/NGIN.Editor.exe"
preview = root / "build/players/Meadow.Preview/stage/plugins/Meadow.Preview.dll"
stage = root / "build/players/Engine.Meadow/stage"
player = stage / "bin/Engine.Meadow.exe"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
if api not in ("d3d12", "vulkan"):
    raise ValueError("Expected d3d12 or vulkan")


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def read_image(path, frame=1):
    with path.open("rb") as stream:
        check(stream.readline() == b"P6\n", "Expected a binary PPM")
        w, h = map(int, stream.readline().split())
        check(stream.readline() == b"255\n", "Expected 8 bit RGB")
        stream.seek((frame - 1) * (stream.tell() + w*h*3), 1)
        pixels = stream.read(w*h*3)
        check(len(pixels) == w*h*3, "Incomplete capture")
        return w, h, pixels


def capture(exe, *args):
    result = subprocess.run([exe, "--" + api, *args], cwd=scratch, capture_output=True, text=True,
                            timeout=120, env=dict(os.environ, NGIN_LOG_DIR=folder, NGIN_REPORT_DIR=folder))
    check(result.returncode == 0, result.stdout + result.stderr)
    return result.stdout


def compare(name, quality=None):
    doc = json.loads((root / "Examples/Engine.Meadow/content/sponza.scene.json").read_text())
    if quality:
        doc["renderProfile"] = {"indirect": "surface", "aa": "spatial", "surface": quality}
    scene = scratch / "sponza.scene.json"
    scene.write_text(json.dumps(doc))
    frame = 48
    view, film = scratch / "editor.ppm", scratch / "player.ppm"
    log = capture(editor, "--scene", scene, "--preview-library", preview, "--pack", stage / "content.ngap",
                  "--lights-panel", "--capture", view, "--capture-frame", str(frame))
    x, y, w, h = map(int, re.search(r"Preview pixels (\d+) (\d+) (\d+) (\d+)", log).groups())
    width, height, image = read_image(view)
    check(w > 200 and h > 200 and x+w <= width and y+h <= height, "Invalid viewport")
    crop = b"".join(image[(j*width+x)*3:(j*width+x+w)*3] for j in range(y, y+h))
    # A single player --capture uses the offline estimator. Use a sequence
    # to exercise the same live sampling and history as the editor.
    report = capture(player, "--scene", scene, "--sequence", str(frame), "--width", str(w), "--height", str(h),
                     "--capture", film)
    check("surface filter " + (quality or {}).get("filter", "stable") in report, report)
    fw, fh, pixels = read_image(film, frame)
    check((fw, fh) == (w, h) and max(crop) - min(crop) > 100, "Invalid image")
    diff = [abs(a-b) for a, b in zip(crop, pixels)]
    # Allow output conversion rounding and a few raster-edge differences.
    mean = sum(diff) / len(diff)
    outliers = sum(v > 4 for v in diff) / len(diff)
    print(f"{api} {name} frame {frame}, mean RGB error {mean:.4f}, >4 levels {outliers:.3%}", flush=True)
    check(mean < .60 and outliers < .004, "Editor and player lighting disagree")
    return crop


with tempfile.TemporaryDirectory(prefix="NGIN Surface Parity ") as folder:
    scratch = Path(folder)
    default = compare("default")
    stable = compare("stable", dict(model="patches", filter="stable", rays=4, history=96, accumulation="live"))
    check(default == stable, "The editor default differs from explicit Stable")
    custom = compare("custom", dict(model="patches", filter="original", rays=2, history=32, accumulation="settle"))
    check(sum(abs(a-b) > 4 for a, b in zip(default, custom)) > len(default)//500,
          "Changing the surface profile had no visible effect")
