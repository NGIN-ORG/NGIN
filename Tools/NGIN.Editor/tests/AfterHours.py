"""Verify the staged After Hours preview using a temporary scene and a live Windows command host."""
import json
import os
from pathlib import Path
import runpy
import secrets
import subprocess
import sys
import tempfile
import time


root = Path(__file__).resolve().parents[3]
tools = runpy.run_path(root / "Tools/NGIN.Editor/tests/McpTests.py")
Client, check = tools["Client"], tools["check"]
editor = root / "build/editor/app/stage/bin/NGIN.Editor.exe"
provider = root / "build/players/AfterHours.Preview/stage/plugins/AfterHours.Preview.dll"
pack = root / "build/players/Engine.AfterHours/stage/content.ngap"
scene = root / "Examples/Engine.AfterHours/content/after-hours.scene.json"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
check(api in ("d3d12", "vulkan"), "Expected d3d12 or vulkan")


def exercise(client):
    def frame(after=0):
        deadline = time.monotonic() + 20
        while True:
            data = client.call("view.diagnostics")["result"]
            if data["available"] and data["provider"] == "After Hours" and data["frame"] > after:
                return data
            check(time.monotonic() < deadline, data)
            time.sleep(.05)

    start = frame()
    check(start["draws"] and start["triangles"] and start["residentBytes"], start)
    client.write("inspector.lights")
    client.write("inspector.selectLight", {"id": 5})
    for mode in ("direct", "surface"):
        client.write("view.gi." + mode)
        check(client.call("view.gi")["result"]["mode"] == mode, "GI comparison failed")
    client.write("view.gi.patches", fail=True)
    for gi, aa in (("surface", "quality"), ("probes", "off"), ("surface", "spatial"), ("probes", "spatial")):
        previous = frame()["frame"]
        start_change = time.monotonic()
        client.write("view.indirect." + gi)
        client.write("view.aa." + aa)
        state = client.call("view.rendering")["result"]
        check(state == {"indirect": gi, "aa": aa}, state)
        frame(previous + 1)
        print(api, "Workshop", gi, aa, "command to preview", round(time.monotonic() - start_change, 3), "s")
    check(not client.state()["result"]["dirty"], "Preview commands changed the scene")

    client.write("view.shadow.budget", {"lights": 513}, fail=True)
    client.write("view.shadow.budget", {"lights": 2})
    client.write("view.shadow.resolution")
    client.write("view.shadow.512")
    expected = {"policy": "resolution", "size": 512, "budget": 2}
    check(client.call("view.shadows")["result"] == expected, "Shadow preview ignored settings")
    client.write("view.indirect.surface")
    client.write("view.aa.off")
    check(client.call("view.surface")["result"] == {"model": "atlas", "batches": 8, "slices": 8},
          "Unexpected atlas defaults")
    client.write("view.surface.stable", fail=True)
    client.write("view.surface.batches.4")
    client.write("view.surface.slices.1")
    check(not client.state()["result"]["dirty"], "Temporary settings leaked into scene")
    client.write("scene.applyRendering")
    check(client.state()["result"]["dirty"], "Rendering profile was not recorded")

    def lamps():
        return {light["id"]: light for light in client.call("scene.lights", {"limit": 100})["result"]["lights"]}

    initial = lamps()
    check({1, 2, 3, 4, 5} <= {lamp["circuit"] for lamp in initial.values()}, "Missing power circuits")
    check(initial[5]["spot"] and initial[5]["shadow"], "Inspection lamp lost authored settings")
    client.write("scene.setLight", {"id": 5, "intensity": -1}, fail=True)
    client.write("scene.setLight", {"id": 5, "intensity": 0})
    check(lamps()[5] == {**initial[5], "intensity": 0}, "Partial light edit lost data")
    client.write("scene.undo")
    check(lamps() == initial, "Light undo failed")
    client.write("scene.setCircuit", {"circuit": 1, "enabled": False})
    changed = lamps()
    for key, light in initial.items():
        expected = {**light, "enabled": False} if light["circuit"] == 1 else light
        check(changed[key] == expected, "Circuit edit changed unrelated lamp fields")
    client.write("scene.undo")
    check(lamps() == initial, "Circuit undo failed")
    client.write("scene.redo")
    check(lamps() == changed, "Circuit redo failed")
    door = client.write("scene.toggleDoor")["result"]
    check(door["id"] == "9001" and door["height"] > 2, door)
    client.write("scene.save")
    check(not client.state()["result"]["dirty"], "Save did not clear scene changes")
    end = frame(start["frame"] + 1)
    print("After Hours preview", api, end["triangles"], "triangles", end["draws"], "draws")


with tempfile.TemporaryDirectory(prefix="NGIN After Hours ") as folder:
    scratch = Path(folder)
    source = scratch / "test.scene.json"
    source.write_bytes(scene.read_bytes())
    token = secrets.token_hex(16)
    args = [editor, "--scene", source, "--pack", pack, "--" + api, "--preview-library", provider]
    env = dict(os.environ, NGIN_LOG_DIR=folder, NGIN_REPORT_DIR=folder)
    host = subprocess.Popen([*args, "--commands-live", token, "--allow-edit", "--allow-save"],
                            cwd=scratch, stdin=subprocess.DEVNULL, env=env)
    try:
        with Client(scratch, "--connect", token, "--allow-edit", "--allow-save") as client:
            exercise(client)
    finally:
        if host.poll() is None:
            host.terminate()
        host.wait(timeout=10)
    saved = json.loads(source.read_text())
    shutter = next(obj for obj in saved["objects"] if obj["id"] == 9001)
    check(abs(shutter["local"][7] - shutter["doorLift"]) < .0001, "Shutter motion lost")
    check(all(not light["enabled"] for light in saved["lights"] if light["circuit"] == 1),
          "Circuit changes lost")

    check(saved["renderProfile"] == {"indirect": "surface", "aa": "off", "shadowPolicy": "resolution",
                                      "shadowSize": 512, "shadowBudget": 2,
                                      "surface": {"model": "atlas", "batches": 4, "slices": 1}}, "Missing view settings")
    player = pack.parent / "bin/Engine.AfterHours.exe"

    def report(*flags):
        return subprocess.run([player, "--scene", source, "--backend", api, "--width", "416", "--height", "234",
                               "--capture", scratch / "player.ppm", *flags], cwd=scratch, check=True, text=True,
                              capture_output=True, timeout=90).stdout

    active = report()
    check("| surface | AA OFF" in active and "2 shadowed," in active, active)
    override = report("--indirect", "probes", "--aa", "spatial", "--shadow-budget", "0")
    check("| probes | AA SPATIAL" in override and "0 shadowed," in override, override)
    check(json.loads(source.read_text()) == saved,
          "Overrides mutated the saved document")

    # Compare a fixed crop of the 3D viewport, excluding the lights inspector.
    def reopen():
        path = scratch / "preview.ppm"
        subprocess.run([*args, "--lights-panel", "--capture", path], cwd=scratch, env=env,
                       check=True, timeout=90)
        _, dimensions, _, pixels = path.read_bytes().split(b"\n", 3)
        w, h = map(int, dimensions.split())
        check(len(pixels) == w*h*3, "Incomplete offscreen capture")
        return b"".join(pixels[(y*w+w//3)*3:(y*w+2*w//3)*3] for y in range(h//4, h*3//4))

    off = reopen()
    for light in saved["lights"]:
        if light["circuit"] == 1:
            light["enabled"] = True
    source.write_text(json.dumps(saved))
    on = reopen()
    check(sum(abs(a-b) > 5 for a, b in zip(off, on)) > len(off)//100,
          "Reopened preview ignored scene lights")
    print("Live light, circuit, shutter, GI, history and reopen checks passed")
