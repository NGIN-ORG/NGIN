"""Replay the closed and open-door paths, then verify saved prop and light edits in Pier 07."""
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
provider = root / "build/players/Quay.Preview/stage/plugins/Quay.Preview.dll"
stage = root / "build/players/Engine.Quay/stage"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
check(api in ("d3d12", "vulkan"), api)


def frame(client, revision=0):
    deadline = time.monotonic() + 15
    while True:
        data = client.call("view.diagnostics")["result"]
        if data["available"] and data["provider"] == "Pier 07" and data["revision"] > revision:
            return data["revision"]
        check(time.monotonic() < deadline, data)
        time.sleep(.05)


def exercise(client, scene):
    frame(client)
    closed = client.write("play.simulate", {"ticks": 120, "keys": "W"})["result"]
    check(closed["project"] and .35 < closed["eye"][2] < .4 and "E open" in closed["status"], closed)
    check(client.state()["result"]["paused"], "Host did not retain pause")
    client.write("play.toggle")
    near = client.write("play.simulate", {"ticks": 75, "keys": "W"})["result"]
    check(near["tick"] == "75" and 2 < near["eye"][2] < 2.05, near)
    inside = client.write("play.simulate", {"ticks": 104, "keys": "WE"})["result"]
    check(inside["project"] and inside["eye"][2] < -1.8, inside)
    client.write("play.toggle")
    state = client.state()["result"]
    check(not state["playing"] and not state["dirty"], state)
    revision = frame(client)
    client.write("scene.edit.apply", {"edits": [{"id": "16", "translate": [1.1, 0, 0], "space": "local"}]})
    revision = frame(client, revision)
    client.write("scene.undo")
    client.write("scene.redo")
    client.write("scene.save")
    moved = scene.read_bytes()
    client.write("scene.setLight", {"id": 2, "enabled": False})
    frame(client, revision)
    client.write("scene.save")
    check(not client.state()["result"]["dirty"], "Could not save edited pier")
    return moved


def capture(scene, scratch):
    output = scratch / "player.ppm"
    subprocess.run([stage / "bin/Engine.Quay.exe", "--" + api, "--scene", scene, "--shot", "door",
                    "--capture", output, "--validation", "--width", "416", "--height", "234"],
                   cwd=scratch, check=True, timeout=60, stdout=subprocess.DEVNULL)
    return output.read_bytes()


with tempfile.TemporaryDirectory(prefix="NGIN pier ") as folder:
    scratch = Path(folder)
    authored = stage / "quay.scene.json"
    scene = scratch / "editable.scene.json"
    scene.write_bytes(authored.read_bytes())
    token = secrets.token_hex(16)
    host = subprocess.Popen([editor, "--scene", scene, "--pack", stage / "content.ngap", "--" + api,
                             "--validation", "--preview-library", provider, "--commands-live", token,
                             "--allow-edit", "--allow-save"], cwd=scratch, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, NGIN_LOG_DIR=folder, NGIN_REPORT_DIR=folder))
    try:
        with Client(scratch, "--connect", token, "--allow-edit", "--allow-save") as client:
            moved = scratch / "moved.scene.json"
            moved.write_bytes(exercise(client, scene))
    finally:
        if host.poll() is None:
            host.terminate()
        host.wait(timeout=10)
    saved = json.loads(scene.read_bytes())
    check(len(saved["objects"]) == 10 and len(saved["lights"]) == 3, "Incomplete scene on save")
    moved_view = capture(moved, scratch)
    check(moved_view != capture(authored, scratch), "Player ignored saved loading stack edit")
    check(moved_view != capture(scene, scratch), "Player ignored disabled porch lamp")
    print(api, "Pier 07 door collision, interaction, pause, stop, undo, redo, save and standalone replay OK")
