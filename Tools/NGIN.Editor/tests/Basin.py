"""Exercise the staged native Meadow preview and editor over live MCP on Windows."""
import json
import math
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
    for mode in (1, 2, 3, 4, 0):
        client.write("view.overlay", {"index": mode})
        check(stream()["overlay"] == mode, "Streaming overlay did not update")
    check(client.call("view.gi")["result"]["mode"] == "ambient", "Unexpected initial GI mode")
    client.write("view.overlay", {"index": 2})
    for mode in ("surface", "indirect", "patches", "direct", "ambient"):
        changed = client.write(f"view.gi.{mode}")["result"]
        check(changed == {"mode": mode} == client.call("view.gi")["result"], changed)
        check(stream()["overlay"] == 0, "Tile overlay obscured the lighting view")
    client.write("view.nextKey")
    check(client.call("scene.camera.list")["result"]["tick"] == 720, "Next saved key was skipped")
    client.write("timeline.seek", {"tick": 0})
    check(stream()["eye"] == start["eye"], "Seek did not restore the authored camera")
    check(not client.state()["result"]["dirty"], "Inspecting the stream modified the scene")
    client.write("scene.rename", {"id": "8001", "name": "Beacon"})
    client.write("scene.undo")
    client.write("scene.redo")
    client.write("scene.camera.set", {"tick": 900, "x": 4, "y": 21, "z": 8, "yaw": 0, "pitch": 0, "fov": 1})
    client.write("scene.save")
    check(not client.state()["result"]["dirty"], "Save did not clear scene changes")


with tempfile.TemporaryDirectory(prefix="NGIN Basin ") as folder:
    scratch = Path(folder)
    source = scratch / scene.name
    source.write_bytes(scene.read_bytes())
    token = secrets.token_hex(16)
    host = subprocess.Popen([editor, "--scene", source, "--pack", pack, "--" + api,
                             "--preview-library", provider, "--commands-live", token, "--allow-edit", "--allow-save"],
                            cwd=scratch, stdin=subprocess.DEVNULL)
    try:
        with Client(scratch, "--connect", token, "--allow-edit", "--allow-save") as client:
            exercise(client)
    finally:
        if host.poll() is None:
            host.terminate()
        host.wait(timeout=10)
    saved = json.loads(source.read_text())
    check(any(o["id"] == 8001 and o["name"] == "Beacon" for o in saved["objects"]), "Prop edit lost")
    check(any(k["tick"] == 900 for k in saved["landscape"]["camera"]), "Camera edit lost")
    print(f"Alder Basin {api} streaming, teleport, pinned view, overlays, GI and saved edits passed")
