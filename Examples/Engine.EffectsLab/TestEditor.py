"""Play the six staged effect scenes through the Windows editor and check a saved edit in the player."""
import json
import os
from pathlib import Path
import runpy
import secrets
import subprocess
import sys
import tempfile
import time


root = Path(__file__).resolve().parents[2]
tools = runpy.run_path(root / "Tools/NGIN.Editor/tests/McpTests.py")
Client, check = tools["Client"], tools["check"]
editor = root / "build/editor/app/stage/bin/NGIN.Editor.exe"
provider = root / "build/players/EffectsLab.Preview/stage/plugins/EffectsLab.Preview.dll"
stage = root / "build/players/Engine.EffectsLab/stage"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
check(api in ("d3d12", "vulkan"), api)


def frame(client, after=0):
    deadline = time.monotonic() + 15
    while True:
        data = client.call("view.diagnostics")["result"]
        if data["available"] and data["provider"] == "Effect stage" and data["frame"] > after:
            return data["frame"]
        check(time.monotonic() < deadline, data)
        time.sleep(.05)


def exercise(client, initial):
    first = frame(client)
    held = client.write("play.simulate", {"ticks": 3, "keys": ""})["result"]
    check(held["project"] and held["tick"] == "3" and f"Tick {initial + 3} " in held["status"], held)
    frame(client, first + 1)
    check(client.state()["result"]["paused"], "Host did not retain pause")
    moved = client.write("play.simulate", {"ticks": 5, "keys": "ADW"})["result"]
    check(moved["project"] and moved["eye"] != held["eye"] and moved["tick"] == "8", moved)
    client.write("play.toggle")
    state = client.state()["result"]
    check(not state["playing"] and not state["dirty"], state)
    start = frame(client)
    client.write("scene.edit.apply", {"edits": [{"id": "27", "translate": [1.1, 0, 0], "space": "local"}]})
    frame(client, start + 1)
    client.write("scene.undo")
    client.write("scene.redo")
    client.write("scene.save")
    check(not client.state()["result"]["dirty"], "Could not save edited marker")


def capture(scene, scratch):
    output = scratch / "player.ppm"
    subprocess.run([stage / "bin/Engine.EffectsLab.exe", "--backend", api, "--document", scene,
                    "--capture", output, "--validation", "--width", "416", "--height", "234"],
                   cwd=scratch, check=True, timeout=60, stdout=subprocess.DEVNULL)
    return output.read_bytes()


for name in ("weld", "seeds", "spillway", "dust", "burst", "shower"):
    with tempfile.TemporaryDirectory(prefix="NGIN effects ") as folder:
        scratch = Path(folder)
        authored = stage / f"scenes/{name}.scene.json"
        scene = scratch / "editable.scene.json"
        scene.write_bytes(authored.read_bytes())
        token = secrets.token_hex(16)
        host = subprocess.Popen([editor, "--scene", scene, "--pack", stage / "content.ngap", "--" + api,
                                 "--validation", "--preview-library", provider, "--commands-live", token,
                                 "--allow-edit", "--allow-save"], cwd=scratch, stdin=subprocess.DEVNULL,
                                env=dict(os.environ, NGIN_LOG_DIR=folder, NGIN_REPORT_DIR=folder))
        try:
            with Client(scratch, "--connect", token, "--allow-edit", "--allow-save") as client:
                exercise(client, json.loads(authored.read_bytes())["effectTick"])
        finally:
            if host.poll() is None:
                host.terminate()
            host.wait(timeout=10)
        saved = json.loads(scene.read_bytes())
        check(saved["effectStage"] == name, "Stage lost on save")
        check(capture(scene, scratch) != capture(authored, scratch), f"Player ignored saved {name} pose")
        print(api, name, "Play, camera, pause, stop, undo, redo, save and standalone replay OK")
