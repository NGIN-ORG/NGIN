"""Exercise the M9 crossing over two live MCP connections. Windows, staged editor."""
import argparse
import json
import math
import os
from pathlib import Path
import secrets
import subprocess
import tempfile
import time

from McpTests import Client, check

root = Path(__file__).resolve().parents[3]
stage = root / "build/players"
editor = root / "build/editor/app/stage/bin/NGIN.Editor.exe"
provider = stage / "Meadow.Preview/stage/plugins/Meadow.Preview.dll"
scene = root / "Examples/Engine.Meadow/content/kit/mere.scene.json"
pack = stage / "Engine.Meadow/stage/content.ngap"
bend = {"edits": [{"operation": "moveAnchor", "route": "120", "anchor": "3", "x": 0, "z": 9}]}


def poll(sample, ready):
    deadline = time.monotonic() + 30
    while True:
        result = sample()
        if ready(result):
            return result
        check(time.monotonic() < deadline, result)


def exercise(folder, token, pairs):
    def connect():
        return Client(folder, "--connect", token, "--allow-edit")

    with connect() as observer:
        def read(name, args=None):
            return observer.call(name, args)["result"]

        def diagnostics():
            return read("view.diagnostics")

        def settled(previous):
            return poll(diagnostics, lambda d: d.get("available") and d["revision"] > previous
                        and not d["pending"] and d["residentBytes"])

        def inspect():
            return read("scene.landscape.explain", {"x": 2, "z": 8})

        settled(-1)
        original = inspect()
        check(original["fern"] > 0 and not original["preview"], original)
        with connect() as owner:
            owner.write("scene.landscape.preview", bend)
            observer.write("scene.landscape.commit", fail=True)
            check(observer.state()["result"]["editing"], "Observer stole the preview")
        poll(inspect, lambda r: not r["preview"] and r["fern"] == original["fern"])

        check(not observer.state()["result"]["dirty"], "Disconnected owner left a dirty preview")
        with connect() as client:
            # Warm the resident set and verify denial before measuring.
            client.rpc("tools/call", {"name": "scene.save", "arguments": {}}, error=-32602)
            stale = client.state()
            client.write("scene.landscape.apply", bend)
            changed = inspect()
            check(changed["fern"] == 0 and changed["road"] > 0, changed)
            observer.write("scene.undo", state=stale, fail=True)
            client.write("scene.undo")
            check(inspect() == original, "Undo failed to restore the habitat")
            stats = poll(diagnostics, lambda d: not d["pending"] and d["editPresentMs"] is not None)
            rows = []
            for index in range(pairs):
                for command in ("scene.redo", "scene.undo"):
                    start = time.perf_counter()
                    client.write(command)
                    stats = settled(stats["revision"])
                    dt = (time.perf_counter() - start) * 1000
                    sample = read("view.stream")
                    check(inspect() == (original if command == "scene.undo" else changed), command)
                    rows.append(dict(pair=index + 1, action=command, revision=stats["revision"],
                                     presentMs=stats["editPresentMs"], confirmMs=round(dt, 3),
                                     residentBytes=stats["residentBytes"], pages=sample["pages"],
                                     denied=sample["denied"], pending=sample["pending"]))
            check(not client.state()["result"]["dirty"], "Undo did not restore clean content")
            return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--pairs", type=int, default=20, choices=range(1, 101), metavar="N")
    parser.add_argument("--trace", type=Path)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="NGIN Mere ") as tmp:
        path = Path(tmp)
        local = path / scene.name
        local.write_bytes(scene.read_bytes())
        key = secrets.token_hex(16)
        host = subprocess.Popen([editor, "--scene", local, "--pack", pack, "--" + options.api,
                                 "--preview-library", provider, "--commands-live", key,
                                 "--allow-edit", "--terrain-layout"], cwd=path, stdin=subprocess.DEVNULL,
                                env=dict(os.environ, NGIN_LOG_DIR=tmp, NGIN_REPORT_DIR=tmp))
        try:
            records = exercise(path, key, options.pairs)
        finally:
            if host.poll() is None:
                host.terminate()
            host.wait(timeout=10)
        check(local.read_bytes() == scene.read_bytes(), "File changed without save permission")
        if options.trace:
            options.trace.write_text(json.dumps(records, indent=2) + "\n", encoding="utf-8")
        for metric in ("presentMs", "confirmMs", "residentBytes"):
            values = sorted(r[metric] for r in records)
            print(metric, "n", len(values), "p50", values[math.ceil(.5 * len(values)) - 1],
                  "p95", values[math.ceil(.95 * len(values)) - 1], "max", values[-1])
