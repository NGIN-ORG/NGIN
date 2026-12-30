"""Exercise the split view and verify a saved bridge edit with the standalone player."""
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
provider = root / "build/players/Mixed.Preview/stage/plugins/Mixed.Preview.dll"
stage = root / "build/players/Engine.Mixed/stage"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
check(api in ("d3d12", "vulkan"), api)


def frame(client, after=0):
    deadline = time.monotonic() + 15
    while True:
        data = client.call("view.diagnostics")["result"]
        if data["available"] and data["provider"] == "Mosslight Island" and data["frame"] > after:
            return data["frame"]
        check(time.monotonic() < deadline, data)
        time.sleep(.05)


def exercise(client):
    current = frame(client)
    for keys, label in [("", "Normals"), ("M", "Meshlets"), ("D", "Overdraw"), ("N", "Normals"),
                        ("N", "Lit"), (" ", "Space resume")]:
        result = client.write("play.simulate", {"ticks": 5, "keys": keys})["result"]
        check(result["project"] and label in result["status"], result)
        current = frame(client, current + 1)
    check(client.state()["result"]["paused"], "Host did not retain pause")
    client.write("play.toggle")
    state = client.state()["result"]
    check(not state["playing"] and not state["dirty"], state)
    client.write("scene.edit.apply", {"edits": [{"id": "1", "translate": [1.1, 0, 0], "space": "local"}]})
    frame(client, current + 1)
    client.write("scene.undo")
    client.write("scene.redo")
    client.write("scene.save")
    check(not client.state()["result"]["dirty"], "Could not save edited island")


def capture(scene, scratch):
    output = scratch / "player.ppm"
    subprocess.run([stage / "bin/Engine.Mixed.exe", "--" + api, "--scene", scene,
                    "--capture", output, "--validation"],
                   cwd=scratch, check=True, timeout=60, stdout=subprocess.DEVNULL)
    return output.read_bytes()


def viewport(scene, scratch):
    # A pass incorrectly culled by the render graph still reports a frame.
    # Confirm that the editor received the island's bright green moss.
    output = scratch / "editor.ppm"
    subprocess.run([editor, "--scene", scene, "--pack", stage / "content.ngap", "--" + api,
                    "--validation", "--preview-library", provider, "--capture", output],
                   cwd=scratch, check=True, timeout=60, stdout=subprocess.DEVNULL)
    pixels = output.read_bytes().split(b"\n", 3)[-1]
    green = sum(1 for r, g, b in zip(pixels[::3], pixels[1::3], pixels[2::3])
                if g > 170 and g > r + 30 and g > b + 50)
    check(green > 2000, f"Missing island in editor viewport ({green} moss pixels)")


with tempfile.TemporaryDirectory(prefix="NGIN island ") as folder:
    scratch = Path(folder)
    authored = stage / "island.scene.json"
    scene = scratch / "editable.scene.json"
    scene.write_bytes(authored.read_bytes())
    viewport(scene, scratch)
    token = secrets.token_hex(16)
    host = subprocess.Popen([editor, "--scene", scene, "--pack", stage / "content.ngap", "--" + api,
                             "--validation", "--preview-library", provider, "--commands-live", token,
                             "--allow-edit", "--allow-save"], cwd=scratch, stdin=subprocess.DEVNULL,
                            env=dict(os.environ, NGIN_LOG_DIR=folder, NGIN_REPORT_DIR=folder))
    try:
        with Client(scratch, "--connect", token, "--allow-edit", "--allow-save") as client:
            exercise(client)
    finally:
        if host.poll() is None:
            host.terminate()
        host.wait(timeout=10)
    saved = json.loads(scene.read_bytes())
    check(len(saved["objects"]) == len(json.loads(authored.read_bytes())["objects"]), "Lost island geometry")
    check(capture(scene, scratch) != capture(authored, scratch), "Player ignored edited bridge")
    print(api, "Island normals, meshlets, overdraw, lit, pause, stop, undo, redo, save and replay OK")
