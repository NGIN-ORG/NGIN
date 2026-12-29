"""Compare the clean Windows builds of the game, headless product and live editor."""
from pathlib import Path
import math
import re
import runpy
import secrets
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[3]
tools = runpy.run_path(root / "Tools/NGIN.Editor/tests/McpTests.py")
Client, check = tools["Client"], tools["check"]
stage = root / "build/players"
replay = stage / "Meadow.Replay/stage/bin/Meadow.Replay.exe"
player = stage / "Engine.Meadow/stage/bin/Engine.Meadow.exe"
editor = root / "build/editor/app/stage/bin/NGIN.Editor.exe"
provider = stage / "Meadow.Preview/stage/plugins/Meadow.Preview.dll"
scene = stage / "Engine.Meadow/stage/alder.scene.json"
pack = scene.with_name("content.ngap")


def run(*command):
    result = subprocess.run(command, capture_output=True, text=True, timeout=60)
    print(result.stdout.strip())
    check(not result.returncode, result.stderr)
    return result.stdout


with tempfile.TemporaryDirectory(prefix="NGIN Alder ") as folder:
    scratch = Path(folder)
    source = scratch / scene.name
    source.write_bytes(scene.read_bytes())
    summary = re.search(r"^Replay (tick=.+)$", run(replay, "--headless"), re.M).group(1)
    check(summary.endswith("won=true"), "Headless did not win")
    check(summary in run(player, "--headless"), "Player simulation differs from replay")
    check(summary in run(player, "--d3d12", "--replay", "--capture", scratch / "won.ppm"), "Drawn replay diverged")
    token = secrets.token_hex(16)
    host = subprocess.Popen([editor, "--scene", source, "--pack", pack, "--d3d12",
                             "--preview-library", provider, "--commands-live", token, "--allow-edit"],
                            cwd=scratch, stdin=subprocess.DEVNULL)
    try:
        with Client(scratch, "--connect", token, "--allow-edit") as client:
            # Wait for the first successful provider draw before starting play.
            deadline = time.monotonic() + 15
            while not client.state()["result"]["projectPlay"]:
                check(time.monotonic() < deadline, "Project simulation unavailable")
                time.sleep(0.05)
            caps = client.call("scene.landscape.list")["result"]["capabilities"]
            check(not caps["paintAndTrees"], "Alder Reach advertised unsupported terrain tools")
            client.write("terrain.toggle", fail=True)
            client.write("terrain.brush", {"index":5}, fail=True)
            client.write("scene.tree.set", {"id":"42","x":0,"z":0}, fail=True)
            client.write("scene.landscape.paint", {"strokes":[{"x":0,"z":0,"radius":2,"raise":1}]}, fail=True)
            before = client.call("scene.inspect", {"id": "1"})["result"]
            day = client.call("view.weather")["result"]
            client.write("view.weather.sunset")
            wet = client.write("view.setWeather", {"wetness": 0.75, "quality": 2})["result"]
            check(wet["elevation"] == 8 and wet["wetness"] == 0.75 and wet["quality"] == 2, "Weather merge")
            client.write("view.setWeather", {"elevation": 32, "cloud": 2}, fail=True)
            client.write("view.setWeather", {"quality": 3}, fail=True)
            check(wet == client.call("view.weather")["result"], "Failed weather update mutated preview")
            check(day == client.write("view.weather.day")["result"], "Daylight reset")
            check(not client.state()["result"]["dirty"], "Preview weather dirtied the document")
            client.write("play.simulate", {"ticks": 121, "keys": "W"}, fail=True)
            client.write("play.simulate", {"ticks": 1, "keys": "!"}, fail=True)
            check(not client.state()["result"]["playing"], "Invalid input started play")
            tick = 0
            for count, keys in [(120, "W"), (28, "W"), (1, "WE"), (110, "W"), (1, "WJ"),
                                (120, "W"), (70, "W"), (90, "")]:
                now = client.write("play.simulate", {"ticks": count, "keys": keys})["result"]
                tick += count
                print(now)
                check(now["project"] and int(now["tick"]) == tick, "Wrong provider or clock")
                if tick == 148:
                    check(now["eye"][2] > 6, "Passed a shut gate")
            x, z = (float(re.search(key + r"=(-?[0-9.]+)", summary).group(1)) for key in [" x", " z"])
            check(math.dist([x, z], now["eye"][::2]) < 0.0001 and now["status"] == "Survey 06 reached",
                  "Editor trajectory differs")
            client.write("play.toggle")
            restored = client.call("scene.inspect", {"id": "1"})["result"]
            state = client.state()["result"]
            check(before == restored and not state["playing"] and not state["dirty"], "Play leaked edits")

            # Keep the animated gate halfway up. The pose must come from the
            # provider's simulation, and must be undoable as one edit.
            client.write("scene.select", {"id": "1"})
            for count, keys in [(120, "W"), (28, "W"), (1, "WE"), (27, "")]:
                client.write("play.simulate", {"ticks": count, "keys": keys})
            client.write("play.keepPose")
            state = client.state()["result"]
            check(not state["playing"] and state["dirty"], "Keep pose did not commit")
            check(before != client.call("scene.inspect", {"id": "1"})["result"], "Gate pose was lost")
            client.write("scene.undo")
            check(before == client.call("scene.inspect", {"id": "1"})["result"], "Undo did not restore the gate")

            # Editor play must use the current recipe before any export.
            client.write("mesh.collision", {"mesh": "109", "recipe": {"kind": "box", "trigger": True, "moving": True}})
            for trigger in (True, False):
                client.write("play.simulate", {"ticks": 120, "keys": "W"})
                pos = client.write("play.simulate", {"ticks": 28, "keys": "W"})["result"]["eye"][2]
                check((pos < 5) if trigger else (pos > 6), "Play ignored live collision or undo")
                client.write("play.toggle")
                if trigger:
                    client.write("assets.undo")
    finally:
        if host.poll() is None:
            host.terminate()
        host.wait(timeout=10)
    check(source.read_bytes() == scene.read_bytes(), "Editor wrote the test scene")
    print("Editor, game and headless simulation agree")
