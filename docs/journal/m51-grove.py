"""Repeat the M5.1 Grove screenshots from the repository root on Windows."""
import argparse
import json
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("output", type=Path, help="a new scratch directory")
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=False)
target = args.output / "grove.scene.json"
source = "443b9485ecf2e623cfcabcd58144e306234928a3:Examples/Engine.Scene/content/grove.scene.json"
target.write_bytes(subprocess.check_output(["git", "show", source]))
host = ["build/editor/app/stage/bin/NGIN.Editor.exe", "--scene", target,
        "--pack", "build/editor-win/content.ngap"]


def capture(label):
    subprocess.run([*host, "--d3d12", "--capture", args.output / (label + ".ppm")],
                   check=True, timeout=60)


def record(client):
    journal = []

    def call(command, arguments=None, *, write=False):
        request = {"command": command, "arguments": arguments or {}}
        if write:
            last = journal[-1]["response"]
            request.update(document=last["document"], revision=last["revision"],
                           requestId="step-" + str(len(journal)))
        client.stdin.write(json.dumps(request).encode() + b"\n")
        client.stdin.flush()
        reply = json.loads(client.stdout.readline())
        if not reply["ok"]:
            raise RuntimeError(reply["error"])
        journal.append(dict(request=request, response=reply))
        return reply["result"]

    before = call("scene.inspect", {"id": "2"})
    change = {"id": "2", "translate": [0.85, 0, 0], "tint": [1, 0.42, 0.16, 1]}
    preview = call("scene.edit.preview", {"edits": [change]}, write=True)
    if call("scene.edit.diff") != preview:
        raise RuntimeError("The reviewed change differs from the preview")
    call("scene.edit.commit", write=True)
    after = call("scene.inspect", {"id": "2"})
    if after["local"][3] != 0.85 or after["tint"] != change["tint"]:
        raise RuntimeError("Unexpected edit")
    for action, expected in [("scene.undo", before), ("scene.redo", after)]:
        call(action, write=True)
        if call("scene.inspect", {"id": "2"}) != expected:
            raise RuntimeError(action + " diverged")
    call("scene.save", write=True)
    (args.output / "session.json").write_text(json.dumps(journal, indent=2), encoding="utf-8")


capture("before")
with subprocess.Popen([*host, "--commands", "--allow-edit", "--allow-save"],
                      stdin=subprocess.PIPE, stdout=subprocess.PIPE) as client:
    try:
        record(client)
        client.stdin.close()
        if client.wait(timeout=10):
            raise RuntimeError("Editor failed to close")
    finally:
        if client.poll() is None:
            client.kill()
capture("after")
