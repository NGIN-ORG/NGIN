"""Exercise the Meadow preview variants through a live Windows command session."""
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
provider = root / "build/players/Meadow.Preview/stage/plugins/Meadow.Preview.dll"
stage = root / "build/players/Engine.Meadow/stage"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
check(api in ("d3d12", "vulkan"), "Expected d3d12 or vulkan")
defaults = {"model": "patches", "filter": "stable", "rays": 4, "history": 96, "accumulation": "live"}
custom = {**defaults, "filter": "spatial", "rays": 8, "history": 64, "accumulation": "settle"}


def exercise(client, name):
    def frame(after=0):
        deadline = time.monotonic() + 30
        while True:
            data = client.call("view.diagnostics")["result"]
            if data["available"] and data["frame"] > after:
                check(data["provider"] == name and data["triangles"] > 0, data)
                return data["frame"]
            check(time.monotonic() < deadline, data)
            time.sleep(.05)

    frame()
    if name != "Alder Basin":
        check(client.call("view.surface")["result"] == defaults, "Indoor Surface should default to Stable")
        client.write("view.surface.batches.4", fail=True)
        client.write("view.surface.controls")
        client.write("view.surface.controls")
        client.write("view.surface.original")
        check(client.call("view.surface")["result"]["filter"] == "original", "Original unavailable")
        client.write("view.surface.stable")
    else:
        client.write("view.surface.stable", fail=True)
    client.write("view.gi.direct")
    check(client.call("view.gi")["result"]["mode"] == "direct", "Missing direct view")
    for mode, aa in (("probes", "quality"), ("surface", "off"), ("probes", "spatial")):
        previous = frame()
        start_change = time.monotonic()
        client.write("view.indirect." + mode)
        client.write("view.aa." + aa)
        state = client.call("view.rendering")["result"]
        check(state == {"indirect": mode, "aa": aa}, state)
        check(client.call("view.gi")["result"]["mode"] == "surface", "Stuck in direct view")
        frame(previous + 1)
        print(api, name, mode, aa, "command to preview", round(time.monotonic() - start_change, 3), "s")
    check(not client.state()["result"]["dirty"], "Preview changed the scene")
    if name == "Sponza":
        for method in ("hybrid", "ddgi", "splitrc", "probes"):
            previous = frame()
            client.write("view.indirect." + method)
            frame(previous + 1)
    def expect(method):
        end = time.monotonic() + 10
        while client.call("view.rendering")["result"]["indirect"] != method:
            check(time.monotonic() < end, "Profile failed to restore " + method)
            time.sleep(.05)
    client.write("scene.applyRendering")
    check(client.state()["result"]["dirty"], "Profile did not dirty scene")
    client.write("scene.undo")
    expect("surface")
    client.write("scene.redo")
    expect("probes")
    client.write("scene.resetRendering")
    expect("surface")
    client.write("scene.undo")
    expect("probes")
    client.write("scene.save")
    if name != "Alder Basin":
        client.write("view.indirect.surface")
        for choice in ("spatial", "rays.8", "history.64", "settle"):
            client.write("view.surface." + choice)
        check(client.call("view.surface")["result"] == custom, "Incomplete patch configuration")
        check(not client.state()["result"]["dirty"], "Preview quality dirtied the document")
        client.write("scene.applyRendering")
        client.write("scene.undo")
        expect("probes")
        client.write("scene.redo")
        expect("surface")
        check(client.call("view.surface")["result"] == custom, "Quality settings lost during redo")
        def lights():
            return client.call("scene.lights", {"limit": 100})["result"]["lights"]
        object_id = "211" if name == "Sponza" else "10003"
        geometry = client.call("view.diagnostics")["result"]["revision"]

        def check_geometry(expected):
            frame(frame() + 1)
            stats = client.call("view.diagnostics")["result"]
            check(stats["revision"] == expected, (expected, stats))

        camera = client.call("view.camera")["result"]
        client.write("view.setCamera", {"x": camera["x"] + .1})
        check_geometry(geometry)
        initial = lights()
        check(initial and initial[0]["intensity"] > 0, initial)
        client.write("scene.setLight", {"id": initial[0]["id"], "intensity": 0})
        check(lights()[0]["intensity"] == 0, "Failed to edit lamp")
        client.write("scene.undo")
        check(lights() == initial, "Failed to restore lamp")
        client.write("scene.setLight", {"id": initial[0]["id"], "intensity": 0})
        check_geometry(geometry)
        client.write("scene.edit.apply", {"edits": [{"id": object_id, "translate": [0, 0, -.5], "space": "local"}]})
        check_geometry(geometry + 1)
        client.write("scene.undo")
        check_geometry(geometry + 2)
        client.write("scene.redo")
        check_geometry(geometry + 3)
        client.write("scene.save")
        simulation = client.write("play.simulate", {"ticks": 2, "keys": "W"})["result"]
        check(simulation["project"] and simulation["tick"] == "2", simulation)
        check("spatial / settle" in simulation["status"], simulation)
        toggled = client.write("play.simulate", {"ticks": 1, "keys": "B"})["result"]
        check("stable / settle" in toggled["status"], toggled)
        check_geometry(geometry + 3)
        client.write("play.toggle")
        check_geometry(geometry + 3)
        check(client.call("view.surface")["result"] == custom, "Play changed the filter")
        check(not client.state()["result"]["dirty"], "Play changed saved architecture")
    print(api, name, "preview passed", flush=True)


for scene, label in (("sponza", "Sponza"), ("chapel", "Woodland chapel"), ("basin", "Alder Basin")):
    with tempfile.TemporaryDirectory(prefix="NGIN Rendering ") as folder:
        scratch = Path(folder)
        source = scratch / "test.scene.json"
        source.write_bytes((stage / (scene + ".scene.json")).read_bytes())
        token = secrets.token_hex(16)
        host = subprocess.Popen([editor, "--scene", source, "--pack", stage / "content.ngap",
                                 "--" + api, "--preview-library", provider, "--lights-panel",
                                 "--commands-live", token, "--allow-edit", "--allow-save"],
                                cwd=scratch, stdin=subprocess.DEVNULL,
                                env=dict(os.environ, NGIN_LOG_DIR=folder, NGIN_REPORT_DIR=folder))
        try:
            with Client(scratch, "--connect", token, "--allow-edit", "--allow-save") as client:
                exercise(client, label)
        finally:
            if host.poll() is None:
                host.terminate()
            host.wait(timeout=10)
        saved = json.loads(source.read_text())
        expected = {"indirect": "probes", "aa": "spatial"} if scene == "basin" else {
            "indirect": "surface", "aa": "spatial", "surface": custom}
        check(saved["renderProfile"] == expected, saved.get("renderProfile"))
        if scene != "basin":
            check(saved["meadow" + scene.capitalize()] and saved["lights"][0]["intensity"] == 0,
                  "Save lost the interior selector or lamp edit")
            key, part = ("sponzaGroup", 211) if scene == "sponza" else ("chapelPart", 3)
            original = json.loads((stage / (scene + ".scene.json")).read_text())

            def location(doc):
                return next(obj["local"][11] for obj in doc["objects"] if obj.get(key) == part)

            check(abs(location(saved) - location(original) + .5) < 1e-5, "Part movement was not saved")
            def report(*flags):
                return subprocess.run([stage / "bin/Engine.Meadow.exe", "--" + api, "--scene", source,
                                       "--width", "640", "--height", "360", "--sequence", "4",
                                       "--capture", scratch / "saved.ppm", *flags],
                                      cwd=scratch, check=True, capture_output=True, text=True, timeout=90).stdout

            active = report()
            check("rays 8, surface filter spatial, accumulation settle" in active and "history 64" in active, active)
            override = report("--surface-filter", "original", "--surface-accumulation", "live", "--history", "32")
            check("surface filter original, accumulation live" in override and "history 32" in override, override)
            check(json.loads(source.read_text()) == saved, "Player modified the scene")
