"""Build a second landscape from an empty scene with the public editor protocol."""

import argparse
import contextlib
import json
from pathlib import Path
import subprocess
import tempfile


@contextlib.contextmanager
def editor(args, scene):
    command = [args.editor, "--commands", "--scene", str(scene), "--pack", args.pack,
               "--allow-edit", "--allow-save"]
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True, encoding="utf-8") as process:
        sequence = 0

        def call(name, arguments=None, *, write=False, ok=True):
            nonlocal sequence
            request = {"command": name, "arguments": arguments or {}}
            if write:
                state = call("editor.state")
                sequence += 1
                request.update(document=state["document"], revision=state["revision"], requestId=f"world-{sequence}")
            process.stdin.write(json.dumps(request, separators=(",", ":")) + "\n")
            process.stdin.flush()
            reply = json.loads(process.stdout.readline())
            if reply.get("ok") != ok:
                raise RuntimeError(f"{name} returned {reply}")
            return reply

        try:
            yield call
        finally:
            process.stdin.close()
            if process.wait(timeout=10):
                raise RuntimeError("Editor did not exit cleanly")


def build(args, scene):
    with scene.open("x", encoding="utf-8") as stream:
        json.dump({"version": 1, "name": "Northwater", "meadowBasin": True, "objects": []}, stream)
    edits = [
        {"operation": "create", "id": "18446744073709551123", "base": "hills", "seed": 211, "relief": 0.6},
        {"operation": "sculpt", "mode": "flatten", "id": "1", "x": 2, "z": 2, "value": 12, "radius": 17},
        {"operation": "zone", "id": "6", "x": -16, "z": 11, "biome": "birch", "radius": 15, "falloff": 3},
        {"operation": "rules", "zone": "6", "nodes": [
            {"id": 1, "op": "density"}, {"id": 2, "op": "falloff"},
            {"id": 3, "op": "multiply", "a": 1, "b": 2},
            {"id": 4, "op": "smoothstep", "a": 3, "value": 0.15}]},
        {"operation": "zone", "id": "7", "x": 0, "z": 3, "fern": True,
         "radius": 15, "falloff": 4, "moisture": 0.8, "density": 0.75},
        {"operation": "zone", "id": "8", "x": 9, "z": 10, "biome": "meadow",
         "radius": 19, "falloff": 4, "priority": 2},
        {"operation": "route", "id": "10", "kind": "road", "points": [
            {"id": "1", "x": -30, "z": -5}, {"id": "2", "x": 0, "z": -2}, {"id": "3", "x": 30, "z": -5}]},
        {"operation": "route", "id": "12", "kind": "lake", "width": 5, "shoulder": 4,
         "points": [{"id": str(i + 1), "x": x, "z": z, "y": 8.45} for i, (x, z) in enumerate([
             (12, 17), (20, 15), (26, 18), (30, 25), (27, 35), (17, 39), (10, 35), (14, 26), (10, 21)])]},
        {"operation": "route", "id": "13", "kind": "river", "outlet": "12", "shoulder": 4, "points": [
            {"id": "1", "x": 63, "z": 9, "y": 11.4}, {"id": "2", "x": 34, "z": 15, "y": 9.0},
            {"id": "3", "x": 23, "z": 22, "y": 8.45}]},
        {"operation": "keep", "id": "9007199254740993", "cellX": -4, "cellZ": 2}
    ]
    with editor(args, scene) as call:
        call("scene.landscape.preview", {"edits": edits}, write=True)
        call("scene.landscape.commit", write=True)
        expected = call("scene.landscape.inspect")["result"]
        call("scene.undo", write=True)
        if call("scene.landscape.inspect")["result"]["enabled"]:
            raise AssertionError("Creation required multiple undo steps")
        call("scene.redo", write=True)
        call("scene.landscape.preview", {"edits": [
            {"operation": "moveAnchor", "route": "10", "anchor": "2", "x": -14, "z": 10}]}, write=True, ok=False)
        for tick, x, y, z, yaw, pitch in [(0, 3, 14, -2, 2.65, -0.04),
                                         (480, 9, 15, 10, 2.59, -0.16),
                                         (1200, 28, 48, 14, 3.70, -1.02)]:
            call("scene.camera.set", {"tick": tick, "x": x, "y": y, "z": z, "yaw": yaw,
                                      "pitch": pitch, "fov": 1.08}, write=True)
        call("scene.save", write=True)
    with editor(args, scene) as call:
        if call("scene.landscape.inspect")["result"] != expected:
            raise AssertionError("Recipe changed when reopened")
        site = call("scene.landscape.explain", {"x": -14, "z": 10})["result"]["canopy"]
        if site["cause"] != "suppressed" or site["accepted"]:
            raise AssertionError("Promoted tree doubled after reload")
    return scene.read_bytes()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", required=True)
    parser.add_argument("--pack", required=True)
    parser.add_argument("--out", type=Path, help="Optional new .scene.json file. Existing files are never replaced.")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as root:
        first = build(options, Path(root) / "first.scene.json")
        second = build(options, Path(root) / "second.scene.json")
        if first != second:
            raise AssertionError("Independent clean runs produced different bytes")
        if options.out:
            if not options.out.name.endswith(".scene.json"):
                parser.error("--out must end in .scene.json")
            with options.out.open("xb") as target:
                target.write(first)
    print(f"Northwater replayed, reopened and verified twice ({len(first)} bytes).")
