"""Check real project simulation, pause, step and restore on every staged example provider."""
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
players = root / "build/players"
api = sys.argv[1] if len(sys.argv) > 1 else "d3d12"
check(api in ("d3d12", "vulkan"), api)
projects = {
    "Forest": ("briar", "kingfisher", "review"),
    "AfterHours": ("after-hours", "bleed", "bench"),
    "Meadow": ("kit/alder", "kit/basin", "kit/mere", "kit/rowan", "sponza", "chapel"),
    "EffectsLab": ("seeds", "spillway", "weld", "burst", "dust", "shower"),
    "Quay": ("quay",),
    "Harbor": ("harbor",),
    "Mixed": ("island",),
    "Woodland": ("glen",),
}


def exercise(project, scene):
    provider = players / f"{project}.Preview/stage/plugins/{project}.Preview.dll"
    product = "Graphics.Harbor" if project == "Harbor" else f"Engine.{project}"
    owner = "Harbor.Preview" if project == "Harbor" else product
    pack = players / owner / "actions/generated/content.ngap"
    if project == "Forest":
        provider = root / "build/editor/provider/stage/plugins/Briar.Preview.dll"
        pack = root / "build/editor/briar/briar.ngap"
    with tempfile.TemporaryDirectory(prefix="NGIN project play ") as folder:
        scratch = Path(folder)
        source = scratch / "play.scene.json"
        source.write_bytes((root / f"Examples/{product}/content/{scene}.scene.json").read_bytes())
        token = secrets.token_hex(16)
        mode = ["--2d"] if project == "Woodland" else []
        args = [editor, "--scene", source, "--pack", pack, "--" + api, "--preview-library", provider,
                *mode, "--commands-live", token, "--allow-edit"]
        host = subprocess.Popen(args, cwd=scratch, stdin=subprocess.DEVNULL,
                                env=dict(os.environ, NGIN_LOG_DIR=folder, NGIN_REPORT_DIR=folder))
        try:
            with Client(scratch, "--connect", token, "--allow-edit") as client:
                deadline = time.monotonic() + 45
                while True:
                    data = client.call("view.diagnostics")["result"]
                    if data["available"] and data["provider"]:
                        break
                    check(time.monotonic() < deadline, data)
                    time.sleep(.05)
                for ticks, total in ((2, 2), (3, 5)):
                    result = client.write("play.simulate", {"ticks": ticks, "keys": "WD"})["result"]
                    check(result["project"] and result["tick"] == str(total), result)
                client.write("play.step")
                check(client.state()["result"]["paused"], "Step lost pause")
                client.write("play.toggle")
                state = client.state()["result"]
                check(not state["playing"] and not state["dirty"], state)
                print(api, scene, data["provider"], "project Play passed", flush=True)
        finally:
            if host.poll() is None:
                host.terminate()
            host.wait(timeout=10)


for name, documents in projects.items():
    if len(sys.argv) > 2 and name not in sys.argv[2:]:
        continue
    for document in documents:
        exercise(name, document)
