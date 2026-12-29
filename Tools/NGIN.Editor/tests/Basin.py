"""Exercise the staged native Meadow preview and editor over live MCP on Windows."""
import json
import math
import os
import shutil
from pathlib import Path
import runpy
import re
import secrets
import subprocess
import sys
import tempfile
import time


root = Path(__file__).resolve().parents[3]
tools = runpy.run_path(root / "Tools/NGIN.Editor/tests/McpTests.py")
Client, check = tools["Client"], tools["check"]
stage = root / "build/players"
editor = root / "build/editor/app/stage/bin/NGIN.Editor.exe"
provider = stage / "Meadow.Preview/stage/plugins/Meadow.Preview.dll"
scene = root / "Examples/Engine.Meadow/content/kit/basin.scene.json"
pack = stage / "Engine.Meadow/stage/content.ngap"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
check(api in ("d3d12", "vulkan"), "Expected d3d12 or vulkan")


def exercise(client):
    deadline = time.monotonic() + 20
    while True:
        sample = client.rpc("tools/call", {"name": "view.stream", "arguments": {}})["structuredContent"]
        if sample["ok"] and sample["result"]["pages"]:
            break
        check(time.monotonic() < deadline, sample)
        time.sleep(0.05)

    def stream():
        return client.call("view.stream")["result"]

    start = sample["result"]
    check(start["residentBytes"] and len(start["levels"]) == 6, start)
    check(math.dist(start["eye"], [0, 19.6285, 16]) < .01, start)
    check(not client.state()["result"]["projectPlay"], "Alder Reach play leaked into Basin")
    client.write("view.pin")
    client.write("view.teleport", {"x": -72, "z": 88})
    far = stream()
    check(far["pinnedEye"] == start["eye"] and math.dist(far["eye"], [-72, 42.9573, 88]) < .1, far)
    client.write("view.teleport", {"x": 2000, "z": 0}, fail=True)
    client.write("view.swap")
    swapped = stream()
    check(swapped["eye"] == start["eye"] and swapped["pinnedEye"] == far["eye"], swapped)
    client.write("view.unpin")
    client.write("view.swap", fail=True)
    check(stream()["pinnedEye"] is None, "Pinned camera was retained")
    for mode in (1, 2, 3, 4, 5, 6, 0):
        client.write("view.overlay", {"index": mode})
        check(stream()["overlay"] == mode, "Streaming overlay did not update")
    check(client.call("view.gi")["result"]["mode"] == "ambient", "Unexpected initial GI mode")
    client.write("view.overlay", {"index": 7}, fail=True)
    client.write("view.overlay", {"index": 5})
    for mode in ("surface", "indirect", "patches", "direct", "ambient"):
        changed = client.write(f"view.gi.{mode}")["result"]
        check(changed == {"mode": mode} == client.call("view.gi")["result"], changed)
        check(stream()["overlay"] == 0, "Tile overlay obscured the lighting view")
    client.write("view.nextKey")
    check(client.call("scene.camera.list")["result"]["tick"] == 720, "Next saved key was skipped")
    client.write("timeline.seek", {"tick": 0})
    check(stream()["eye"] == start["eye"], "Seek did not restore the authored camera")
    check(not client.state()["result"]["dirty"], "Inspecting the stream modified the scene")
    def stats():
        return client.call("view.diagnostics")["result"]

    def wait_for(predicate):
        deadline = time.monotonic() + 10
        while True:
            result = stats()
            if predicate(result):
                return result
            check(time.monotonic() < deadline, result)

    info = wait_for(lambda s: s["available"] and (not s["gpuTimers"] or s["gpuAge"] is not None))
    check(info["provider"] == "Alder Basin" and info["draws"] and info["triangles"] and info["cpuMs"] > 0, info)
    if info["gpuTimers"]:
        check(info["passes"] and math.isclose(sum(p["us"] for p in info["passes"]), info["gpuUs"], abs_tol=.001), info)
    print("Provider sample", json.dumps(info))
    preview = client.call("view.exposure")["result"]
    check(preview == {"available": True, "frozen": False, "mode": "none"}, preview)
    client.write("inspector.postProcessing")
    original = client.call("scene.postProcessing")["result"]
    before_post = stats()
    client.write("scene.setPostProcessing", {"tone": "agx", "automatic": True, "bloom": .05})
    client.write("inspector.postAdvanced")
    updated = wait_for(lambda s: s["frame"] > before_post["frame"] + 2)
    check(updated["revision"] == before_post["revision"], "Grading rebuilt the streamed terrain")
    check(client.call("scene.postProcessing")["result"]["tone"] == "agx", "Preview grade missing")
    client.write("view.freezeExposure", {"frozen": True})
    for mode in ("histogram", "falseColor", "calibration", "none"):
        client.write("view.postDebug", {"mode": mode})
        check(client.call("view.exposure")["result"] == {**preview, "mode": mode, "frozen": True}, mode)
    client.write("view.freezeExposure", {"frozen": False})
    client.write("scene.undo")
    check(client.call("scene.postProcessing")["result"] == original, "Post settings did not undo")
    check(not client.state()["result"]["dirty"], "Preview state was persisted")
    caps = client.call("scene.landscape.list")["result"]["capabilities"]
    check(caps["paintAndTrees"] and caps["streamHalfExtent"] == [1536,2560] and caps["treeMaxExclusive"] == 512, caps)
    client.write("scene.landscape.paint", {"strokes": [{"x":1600,"z":0,"radius":8,"raise":4}]}, fail=True)
    client.write("scene.tree.set", {"id":"9821","x":512,"z":0,"species":"maple"}, fail=True)

    def surface(x, z):
        client.write("view.teleport", {"x": x, "z": z})
        return stream()["eye"][1] - 1.62

    for z in (16, 10):
        base = surface(0, z)
        client.write("scene.landscape.paint", {"strokes":[{"x":0, "z":z, "radius":8, "raise":4}]})
        client.write("scene.tree.set", {"id":"9821","x":0,"z":z,"species":"maple"})
        raised = surface(0, z)
        client.write("scene.undo")
        client.write("scene.undo")
        restored = surface(0, z)
        print(f"Ground Z={z} before/after/undo", base, raised, restored)
        check(abs(raised-base-4)<.001 and abs(restored-base)<.001, "Ground parity failed")
    before = surface(0,0)
    stamp = {"strokes":[{"x":0,"z":0,"radius":8,"raise":4}]}
    revision = stats()["revision"]
    latencies, present = [], []
    for i in range(20):
        start_edit = time.perf_counter()
        client.write("scene.landscape.paint" if not i else "scene.redo", stamp if not i else {})
        changed = wait_for(lambda s: s["revision"] > revision)
        revision = changed["revision"]
        present.append(round(changed["editPresentMs"], 2))
        latencies.append(round((time.perf_counter() - start_edit)*1000, 2))
        check(abs(surface(0,0) - before - 4) < .001, "Ground missed raise")
        if i < 19:
            client.write("scene.undo")
            revision = wait_for(lambda s: s["revision"] > revision)["revision"]
            check(abs(surface(0,0) - before) < .001, "Undo missed ground")
    print("Resident edit round-trip ms including MCP and revision query", latencies)
    print("Edit acceptance to Present ms", present, "p95", sorted(present)[18])
    slope = surface(2.5, 1.75)
    prop = client.write("scene.create", {"name":"Post","mesh":"112","x":2.5,"z":1.75})["result"]["selected"]
    pose = client.call("scene.inspect", {"id":prop})["result"]["world"]
    check(abs(pose[7] - slope) < .001, pose)
    client.write("scene.undo")
    client.write("scene.tree.set", {"id":"9821","x":.25,"z":.25,"species":"maple"})
    wait_for(lambda s:s["revision"] > revision)
    client.write("scene.undo")
    client.write("scene.undo")
    empty = client.call("scene.landscape.list")["result"]
    check(not empty["trees"] and not empty["strokes"], empty)
    client.write("scene.redo")
    client.write("scene.redo")
    client.write("timeline.seek", {"tick": 0})
    events = client.call("view.events", {"subsystem":"asset"})["result"]["events"]
    check(events and "112" in events[-1]["message"], events)
    client.write("view.report")
    client.write("scene.rename", {"id": "8001", "name": "Beacon"})
    client.write("scene.undo")
    client.write("scene.redo")
    client.write("scene.camera.set", {"tick": 900, "x": 4, "y": 21, "z": 8, "yaw": 0, "pitch": 0, "fov": 1})
    client.write("scene.setPostProcessing", {"tone": "agx", "ev": .5})
    client.write("scene.save")
    check(not client.state()["result"]["dirty"], "Save did not clear scene changes")


with tempfile.TemporaryDirectory(prefix="NGIN Basin ") as folder:
    scratch = Path(folder)
    source = scratch / "renamed.scene.json"
    original = json.loads(scene.read_text())
    original["name"] = "Seam test"
    source.write_text(json.dumps(original))
    token = secrets.token_hex(16)
    host = subprocess.Popen([editor, "--scene", source, "--pack", pack, "--" + api,
                             "--preview-library", provider, "--commands-live", token, "--allow-edit", "--allow-save"],
                            cwd=scratch, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, NGIN_LOG_DIR=str(scratch), NGIN_REPORT_DIR=str(scratch)))
    try:
        with Client(scratch, "--connect", token, "--allow-edit", "--allow-save") as client:
            exercise(client)
    finally:
        if host.poll() is None:
            host.terminate()
        host.wait(timeout=10)
    raw = next(scratch.glob("ngin-issue-*.json")).read_text()
    report = json.loads(raw)
    check(report["frames"] and report["driver"] and report["scene"] != "unknown" and report["build"] != "unknown", report.keys())
    check(token not in raw and str(scratch) not in raw and token not in (scratch/"ngin.log").read_text(), "Report privacy")
    saved = json.loads(source.read_text())
    check(saved["meadowBasin"] and saved["landscape"]["trees"][0]["id"] == 9821, "Planted tree or provider lost")
    if target := os.getenv("NGIN_BASIN_TEST_OUTPUT"):
        shutil.copyfile(source, Path(target) / "edited.scene.json")
        shutil.copyfile(next(scratch.glob("ngin-issue-*.json")), Path(target) / "editor-report.json")
    check(any(o["id"] == 8001 and o["name"] == "Beacon" for o in saved["objects"]), "Prop edit lost")
    check(any(k["tick"] == 900 for k in saved["landscape"]["camera"]), "Camera edit lost")
    # Reload both documents through the actual provider, with the same filename
    # and display name. Compare the middle of the viewport, excluding UI text.
    def reopen():
        out = scratch / "reopened.ppm"
        subprocess.run([editor, "--scene", source, "--pack", pack, "--" + api,
                        "--preview-library", provider, "--capture", out], check=True, timeout=60, cwd=scratch)
        data = out.read_bytes().split(b"\n", 3)
        w, h = map(int, data[1].split())
        check(len(data[3]) == w*h*3, "Unexpected PPM")
        return b"".join(data[3][(y*w+w//3)*3:(y*w+2*w//3)*3] for y in range(h//4, h*3//4))

    def render_player():
        out = scratch / "player.ppm"
        player = stage / "Engine.Meadow/stage/bin/Engine.Meadow.exe"
        result = subprocess.run([player, "--"+api, "--scene", source, "--pack", pack, "--world", "reach",
                                 "--shot", "lookout", "--width", "800", "--height", "450", "--capture", out],
                                capture_output=True, text=True, timeout=60, cwd=scratch)
        check(result.returncode == 0, result.stderr)
        count = re.search(r"logical stems (\d+)", result.stdout)
        check(count, result.stdout)
        return int(count.group(1)), out.read_bytes()

    check(saved["postProcessing"]["tone"] == "agx" and saved["postProcessing"]["ev"] == .5, "Post settings lost")
    after = reopen()
    planted_count, planted_pixels = render_player()
    if target:
        shutil.copyfile(scratch/"reopened.ppm", Path(target)/"edited.ppm")
    saved["landscape"]["trees"] = []
    saved["landscape"]["strokes"] = []
    source.write_text(json.dumps(saved))
    clean = reopen()
    clean_count, clean_pixels = render_player()
    check(planted_count == clean_count + 1 and planted_pixels != clean_pixels, "Saved maple missing in player")
    check(sum(abs(a-b)>8 for a,b in zip(after, clean)) > len(clean)//50, "Reopened provider ignored edits")
    if target:
        shutil.copyfile(scratch/"reopened.ppm", Path(target)/"base.ppm")
        shutil.copyfile(source, Path(target)/"base.scene.json")
    del saved["postProcessing"]
    source.write_text(json.dumps(saved))
    check(sum(abs(a-b)>5 for a,b in zip(reopen(), clean)) > len(clean)//10, "Reopened provider ignored grade")
    check(render_player()[1] != clean_pixels, "Player ignored grade")
    print(f"Alder Basin {api} streaming, teleport, pinned view, overlays, GI, save and reload passed")
