"""M10.4 parity check using the actual MCP bridge, staged editor and public plugins.

Run after Open-Studio.ps1 -External. Never write into a project source file.
"""
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
SDK_TEST = ROOT / "Tools/NGIN.Editor/tests/McpTests.py"
Client = runpy.run_path(str(SDK_TEST))["Client"]
BIN = ROOT / "build/m10-studio/external"
HOST = ROOT / "build/editor/app/stage/bin/NGIN.Editor.exe"
PACK = ROOT / "build/players/Engine.3D/actions/generated/content.ngap"
RATE = "fx.emitter.rate.preview"
FIELD = "fx.emitter.preview"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def check(ok, why):
    if not ok:
        raise RuntimeError(why)


def exercise(work):
    host_hash = digest(HOST.read_bytes())
    print("Editor", host_hash)
    scene = work / "grove.scene.json"
    scene.write_bytes((ROOT / "Examples/Engine.Scene/content/grove.scene.json").read_bytes())
    args = ["--editor", HOST, "--scene", scene, "--pack", PACK, "--expose-extensions"]
    for plugin in ("FluxDomain", "FluxStudio", "GaugeInspector"):
        library = BIN / (plugin + ".dll")
        approved = (BIN / (plugin + ".sha256")).read_text().strip().lower()
        check(approved == digest(library.read_bytes()), "Plugin changed after staging")
        print(plugin, approved)
        args.extend(["--extension", library, approved])
    files = []
    for name in ("weld", "spillway"):
        file = work / (name + ".json")
        file.write_bytes((ROOT / f"Examples/Engine.Effects/content/{name}.effect.json").read_bytes())
        args.extend(["--document", "fx.system", file])
        files.append(file)

    with Client(work, *args) as reader:
        catalog = reader.catalog()
        check("fx.describe" in catalog and RATE not in catalog, "Read permission broadened")
        check("flux.seek" not in catalog, "Local transport leaked into remote catalog")

    with Client(work, *args, "--allow-edit") as client:
        tools = client.catalog()
        check({"target", "baseRevision"} <= set(tools[RATE]["inputSchema"]["required"]),
              "Missing target precondition")
        check("document.save" not in tools, "Edit permission includes disk writes")
        docs = client.call("document.list")["result"]["documents"]
        check(len(docs) == 2 and docs[0]["target"] != docs[1]["target"], "Missing independent files")
        targets = {entry["name"]: entry["target"] for entry in docs}

        def read(name, tool):
            return client.call(tool, {"target": targets[name]})["result"]

        def write(name, command, **values):
            target = targets[name]
            state = client.call("document.state", {"target": target})
            return client.write(command, {"target": target, "baseRevision": state["baseRevision"], **values},
                                state=state)["result"]

        for file in files:
            name = file.name
            other = next(f.name for f in files if f.name != name)
            untouched = read(other, "document.state")
            initial = read(name, "document.cook")
            rate = read(name, "fx.describe")["emitters"][0]["rate"] + 1
            gauge_args = {"emitter": "27", "field": "rate", "value": rate}
            flux_args = {"emitter": "27", "perSecond": rate}
            edits = []
            for command, values in ((FIELD, gauge_args), (RATE, flux_args)):
                change = write(name, command, **values)
                check(change["after"]["emitters"][0]["rate"] == rate, "Incorrect proposal")
                write(name, "document.commit")
                edited = read(name, "document.cook")
                check(edited != initial, "Cook ignored changed rate")
                check(read(other, "document.state") == untouched, "Unrelated document changed")
                write(name, "document.undo")
                check(initial == read(name, "document.cook"), "Undo failed to restore the initial cook")
                edits.append((change, edited))
            check(edits[0] == edits[1], "Different preview or cook across tools")
            write(name, "document.redo")
            check(edits[0][1] == read(name, "document.cook"), "Redo failed")
            write(name, "document.undo")
            stats = client.call("fx.snapshot", {"tick": 112, "target": targets[name]})["result"]
            print(name, "matched edits and replay", stats["emitters"][0],
                  "edited JSON digest", digest(json.dumps(edits[0][1], separators=(",", ":")).encode()))
            check(not file.with_name(name + ".ngin-recover").exists(), "Recovery still dirty")
    # Re-open both targets with a separate save grant. Use exactly the output
    # and binding commands exercised through graph pointer events in StudioTests.
    with Client(work, *args, "--allow-edit", "--allow-save") as client:
        docs = client.call("document.list")["result"]["documents"]
        targets = {entry["name"]: entry["target"] for entry in docs}
        for file in files:
            name = file.name
            other = next(f.name for f in files if f.name != name)
            untouched = read(other, "document.state")
            initial = read(name, "document.cook")
            output = {"emitter": "27", "output": "34"}
            for invalid, values in (
                ("fx.output.bind.preview", {**output, "curve": "9999"}),
                ("fx.output.preview", {**output, "field": "gain", "value": -1}),
                ("fx.curve.key.preview", {"curve": "9", "index": 1, "age": 1, "value": 0.3}),
            ):
                target = targets[name]
                state = client.call("document.state", {"target": target})
                client.write(invalid, {"target": target, "baseRevision": state["baseRevision"], **values},
                             state=state, fail=True)
                check(initial == read(name, "document.cook"), "Bad proposal changed the cook")
            write(name, "fx.output.bind.preview", **output, curve="10")
            write(name, "document.commit")
            bound = read(name, "document.cook")
            check(bound != initial, "Curve rebind ignored")
            write(name, "fx.output.preview", **output, field="gain", value=0.5)
            write(name, "document.commit")
            changed = read(name, "document.cook")
            check(changed != bound, "Output gain ignored")
            write(name, "document.undo")
            check(read(name, "document.cook") == bound, "Undo changed more than one field")
            write(name, "document.redo")
            write(name, "document.save")
            saved = json.loads(file.read_bytes())["emitters"][0]["outputs"][0]
            check(saved["gain"] == 0.5 and saved["curve"] == "10", "Output edits not saved")
            check(read(other, "document.state") == untouched, "Unrelated document touched by save")
            path = file.with_suffix(".fx")
            subprocess.run(["pwsh", "-NoProfile", "-File", Path(__file__).parents[1] / "Export-Effect.ps1",
                            "-Document", file, "-Destination", path], check=True)
            data = path.read_bytes()
            check(json.loads(data) == changed, "Saved effect differs from in-memory cook")
            print(name, "saved curve 10, gain 0.5, cooked program", digest(data))
        source = files[0].read_bytes()
        name = files[0].name
        write(name, RATE, emitter="27", perSecond=222)
        write(name, "document.commit")
        pending = read(name, "document.cook")

    # Drop the full workspace before recovering through the vendor inspector
    # and shared domain provider. Nothing in either view owns recovery data.
    start = args.index(BIN / "FluxStudio.dll") - 1
    inspector = args[:start] + args[start + 3:]
    with Client(work, *inspector, "--allow-edit") as client:
        docs = client.call("document.list")["result"]["documents"]
        targets = {entry["name"]: entry["target"] for entry in docs}
        check(read(name, "document.state")["recovery"], "Missing recovery after restart")
        write(name, "document.recover")
        check(read(name, "document.cook") == pending, "Recovery altered the program")
        write(name, "document.undo")
        check(files[0].read_bytes() == source, "Recovery touched the source")
        check(not files[0].with_name(name + ".ngin-recover").exists(), "Recovery sidecar left behind")
        print(name, "inspector-only restart, recovery and undo passed")
    check(digest(HOST.read_bytes()) == host_hash, "Host changed during the test")
    print("Frozen host and two-target MCP parity passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ngin-m10-editor-") as tmp:
        exercise(Path(tmp).resolve())
