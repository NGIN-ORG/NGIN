"""Windows smoke test for locally built, trusted editor and extension products.

Run python Tools/NGIN.Editor/tests/ExtensionWorkflow.py after staging the examples.
Approvals use the exact DLLs under --stage-root. All edits target temporary copies.
"""

import argparse
import contextlib
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
SCENE = ROOT / "Examples/Engine.Scene/content/grove.scene.json"
EFFECT = ROOT / "Examples/Editor.Effects/content/embers.effect.json"
PLUGINS = ("Survey", "Fieldcraft", "StudioDomain", "ReelTimeline", "DetailStack")
RATE = "studio.effect.rate.preview"
FADE = "detail.effect.fade.preview"
CHANGE = {"emitter": "9", "particlesPerSecond": 48}


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compact(value):
    return json.dumps(value, separators=(",", ":"))


@contextlib.contextmanager
def editor(command, cwd):
    with tempfile.TemporaryFile() as log, subprocess.Popen(
            command, cwd=cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=log, text=True, encoding="utf-8") as process:
        sequence = 0

        def diagnostics():
            log.seek(0)
            return log.read().decode(errors="replace")

        def call(name, args=None, *, write=False, error=None, retry=False, result_bytes=None):
            nonlocal sequence
            request = {"command": name, "arguments": args or {}}
            if write:
                # Mutations require the latest server-issued document and revision.
                state = call("editor.state")
                sequence += 1
                request.update(document=state["document"], revision=state["revision"],
                               requestId=f"extension-{sequence}")
            line = compact(request) + "\n"
            process.stdin.write(line * (2 if retry else 1))
            process.stdin.flush()
            raw = process.stdout.readline()
            if not raw:
                raise RuntimeError(f"Editor stopped during {name}. {diagnostics()}")
            if retry:
                check(process.stdout.readline() == raw, f"Retry of {name} changed its reply")
            reply = json.loads(raw)
            if error is None:
                check(reply["ok"], f"{name} failed. {reply}")
                if result_bytes is not None:
                    check(reply["result"] == json.loads(result_bytes) and result_bytes in raw.encode(),
                          f"{name} output differs from standalone bytes")
            else:
                check(not reply["ok"] and reply["error"]["code"] == error,
                      f"{name} expected {error}, received {reply}")
            return reply

        try:
            yield call
        finally:
            process.stdin.close()
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise
        check(process.returncode == 0, f"Editor failed on exit. {diagnostics()}")


def catalog(call):
    args = {}
    ids = set()
    while True:
        page = call("editor.commands", args)["result"]
        ids.update(c["id"] for c in page["commands"])
        if "nextOffset" not in page:
            return ids
        check(page["nextOffset"] > args.get("offset", 0), "Catalog stalled")
        args = {"offset": page["nextOffset"], "generation": page["generation"]}


class Deployment:
    def __init__(self, build, stage, tmp, pack):
        self.tmp = tmp
        self.exe = build / "NGIN.Editor.exe"
        self.player = stage / "EffectPlayer/stage/bin/EffectPlayer.exe"
        self.plugins = {name: stage / name / "stage/plugins" / f"{name}.dll" for name in PLUGINS}
        pack = pack.resolve() if pack else build / "content.ngap"
        self.originals = {p: sha(p) for p in (self.exe, self.player, pack, SCENE, EFFECT, *self.plugins.values())}
        self.pack = shutil.copyfile(pack, tmp / pack.name)
        self.scene = shutil.copyfile(SCENE, tmp / SCENE.name)
        self.effect = shutil.copyfile(EFFECT, tmp / EFFECT.name)

    def command(self, *plugins, scene=None, effect=False, expose=True, grants=True):
        args = [self.exe, "--commands", "--scene", scene or self.scene, "--pack", self.pack]
        if grants:
            args += ["--allow-edit", "--allow-save", "--allow-destructive"]
        if expose:
            args += ["--expose-extensions"]
        for name in plugins:
            path = self.plugins[name]
            args += ["--extension", path, self.originals[path]]
        if effect:
            args += ["--document", "studio.effect", self.effect]
        return args

    def reject(self, args, expected):
        failure = subprocess.run(args, cwd=self.tmp, input="", text=True, capture_output=True, timeout=15)
        check(failure.returncode and expected in failure.stderr and not failure.stdout,
              f"Expected startup rejection for {expected}. {failure}")

    def deployment(self):
        bad = self.command("Survey")
        bad[-1] = "0" * 64
        self.reject(bad, "Extension SHA256 mismatch")
        self.reject(self.command("ReelTimeline"), "requires missing extension studio")
        with editor(self.command("Survey", expose=False), self.tmp) as call:
            check("survey.bounds" not in catalog(call), "Hidden command leaked into catalog")
            call("survey.bounds", error="denied")
        with editor(self.command("Survey", "StudioDomain", effect=True, grants=False), self.tmp) as call:
            ids = catalog(call)
            check("survey.bounds" in ids and RATE not in ids, "Read-only catalog violated grants")
            measured = call("survey.bounds")["result"]
            check(measured["count"] > 0 and measured == call("example.bounds")["result"],
                  "Native and static bounds commands disagree")
            call(RATE, CHANGE, write=True, error="denied")

    def material(self, *plugins):
        scene = shutil.copyfile(SCENE, self.tmp / ("custom.json" if plugins else "base.json"))
        mesh = {"mesh": "102"}
        graph = {"nodes": [{"id": "gain", "op": "scalar", "value": 0.5},
                           {"id": "wear", "op": "multiply", "inputs": ["$roughness", "gain"]}],
                 "outputs": {"roughness": "wear"}}
        with editor(self.command(*plugins, scene=scene), self.tmp) as call:
            before = call("material.inspect", mesh)["result"]
            cycle = {"nodes": [{"id": "r", "op": "invert", "inputs": ["r"]}], "outputs": {"roughness": "r"}}
            call("material.graph", dict(mesh, graph=cycle), write=True, error="invalid")
            check(not call("assets.status")["result"]["canUndo"], "Invalid graph polluted history")
            call("material.set", dict(mesh, values={"roughness": 0.35}), write=True)
            call("assets.undo", write=True)
            check(call("material.inspect", mesh)["result"] == before, "Material undo failed")
            call("assets.redo", write=True)
            call("material.graph", dict(mesh, graph=graph), write=True)
            after = call("material.inspect", mesh)["result"]
            check(abs(after["parameters"]["roughness"] - 0.175) < 1e-6, "Wrong graph result")
            check(call("assets.status")["result"]["dirty"] and not call("editor.state")["result"]["dirty"],
                  "Asset history leaked into scene history")
            call("assets.save", write=True)
            call("assets.bake", write=True)
        with editor(self.command(scene=scene), self.tmp) as call:
            check(call("material.inspect", mesh)["result"] == after, "Graph changed on reopen without inspector")
        check(sha(scene) == self.originals[SCENE], "Material changed scene bytes")
        return tuple(Path(str(scene) + suffix).read_bytes() for suffix in (".recipes.json", ".baked.ngap"))

    def replay(self, call, label):
        def player(*args):
            return subprocess.run([self.player, *args], cwd=self.tmp, capture_output=True, text=True,
                                  check=True, timeout=15).stdout

        output = self.tmp / f"{label}.cooked.json"
        player("--cook", self.effect, output)
        call("document.cook", result_bytes=output.read_bytes())
        snapshots = json.loads(player(output))["snapshots"]
        expected = [call("studio.effect.snapshot", {"tick": tick})["result"] for tick in (0, 60, 240)]
        check(snapshots == expected, f"Standalone and editor replay differ. {snapshots} vs {expected}")
        return snapshots

    def effects(self):
        recovery = Path(str(self.effect) + ".ngin-recover")
        original = self.effect.read_bytes()
        source = json.loads(original)
        edited = dict(source, particlesPerSecond=48)
        domain = self.command("StudioDomain", effect=True)
        # Reverse dependency order to exercise the loader and the second vendor's service lookup.
        tools = self.command("DetailStack", "ReelTimeline", "StudioDomain", effect=True)
        with editor(tools, self.tmp) as call:
            ids = catalog(call)
            check(FADE in ids and RATE in ids and "reel.timeline.play" not in ids, "Wrong tool grants")
            call("reel.timeline.play", error="denied")
            snapshots = self.replay(call, "initial")
            check([s["digest"] for s in snapshots] == ["f7bc597e8674eb72", "63816b3f91765625", "8a7831d57262d707"],
                  "Seeded fixture replay drifted")
            initial = call("document.state")["result"]
            call(RATE, dict(CHANGE, particlesPerSecond=121), write=True, error="invalid")
            diff = call(RATE, CHANGE, write=True, retry=True)["result"]
            check(diff == {"before": source, "after": edited}, "Unexpected preview diff")
            state = call("document.state")["result"]
            check(state["preview"] and not state["canUndo"] and state["source"] == edited,
                  "Draft created history or failed to update source")
            check(not recovery.exists() and self.effect.read_bytes() == original, "Draft wrote to disk")
            check(call("document.cancel", write=True)["result"] == initial, "Cancel changed document")
            call(RATE, CHANGE, write=True)
            state = call("document.commit", write=True, retry=True)["result"]
            check(state["dirty"] and state["canUndo"] and not state["preview"] and recovery.is_file(),
                  "Commit failed to checkpoint")
            state = call("document.undo", write=True)["result"]
            check(not state["dirty"] and state["canRedo"] and state["source"] == source and not recovery.exists(),
                  "Undo failed to restore saved state")
            state = call("document.redo", write=True)["result"]
            check(state["dirty"] and state["source"] == edited and recovery.is_file(), "Redo failed")
            external = original + b"\n"
            self.effect.write_bytes(external)
            error = call("document.save", write=True, error="invalid")["error"]
            check("changed on disk" in error["message"] and self.effect.read_bytes() == external,
                  "Save failed to protect external changes")
        with editor(domain, self.tmp) as call:
            call("document.recover", write=True, error="invalid")
            check(recovery.is_file(), "Conflicting recovery destroyed the checkpoint")
        self.effect.write_bytes(original)
        with editor(domain, self.tmp) as call:
            state = call("document.state")["result"]
            check(state["recovery"] and state["source"] == source, "Restart silently applied or lost draft")
            state = call("document.recover", write=True)["result"]
            check(state["dirty"] and state["source"] == edited and not state["recovery"], "Recovery failed")
            state = call("document.save", write=True)["result"]
            check(not state["dirty"] and not recovery.exists() and json.loads(self.effect.read_bytes()) == edited,
                  "Save failed to persist recovered edit")
            check(self.replay(call, "edited")[1]["count"] == 48, "Rate failed to invalidate replay")
            call(FADE, {"shape": "flare"}, write=True, error="unknown")
        with editor(tools, self.tmp) as call:
            call(FADE, {"shape": "flare"}, write=True)
            state = call("document.commit", write=True)["result"]
            check(state["source"] == dict(edited, peak=12), "Service preset changed unrelated fields")
            call("document.save", write=True)
            rendered = self.replay(call, "tools")
            call(RATE, dict(CHANGE, particlesPerSecond=60), write=True)
            # Disconnect without committing the final preview.
        with editor(domain, self.tmp) as call:
            state = call("document.state")["result"]
            check(not state["preview"] and not state["recovery"] and state["source"] == dict(edited, peak=12),
                  "Disconnect leaked a draft")
            check(self.replay(call, "domain") == rendered, "Reopening without UI changed replay")
            check((self.tmp / "tools.cooked.json").read_bytes() == (self.tmp / "domain.cooked.json").read_bytes(),
                  "UI changed the cooked program")


def external_build(scratch, stage):
    """Compile from a clean source tree with a single SDK header and no host import library."""
    check(not scratch.is_relative_to(ROOT), "Use a TEMP directory outside the checkout")
    include = scratch / "include/NGIN/Editor"
    include.mkdir(parents=True)
    shutil.copyfile(ROOT / "Packages/NGIN.Editor/include/NGIN/Editor/Extension.hpp", include / "Extension.hpp")
    examples = ROOT / "Examples"
    # Compile and link outside the checkout, then deploy just the binaries.
    def compile_product(name, source, plugin=True):
        suffix = ".dll" if plugin else ".exe"
        folder = stage / name / "stage" / ("plugins" if plugin else "bin")
        folder.mkdir(parents=True)
        args = ["clang-cl", "/nologo", "/std:c++latest", "/MD", "/EHsc", "/O2", "/DNDEBUG"]
        if plugin:
            args += ["/LD", "/Iinclude"]
        subprocess.run([*args, source, "/Fe" + name + suffix], cwd=scratch, check=True, timeout=120)
        shutil.copyfile(scratch / (name + suffix), folder / (name + suffix))

    for name, folder, source in [("Survey", "Bounds", "Survey.cpp"), ("Fieldcraft", "Material", "Material.cpp"),
                                 ("Route", "Spline", "Route.cpp")]:
        shutil.copyfile(examples / ("Editor." + folder) / source, scratch / source)
        compile_product(name, source)
    for path in (examples / "Editor.Effects").iterdir():
        if path.suffix in (".hpp", ".cpp"):
            shutil.copyfile(path, scratch / path.name)
    compile_product("StudioDomain", "Domain.cpp")
    compile_product("ReelTimeline", "Timeline.cpp")
    compile_product("DetailStack", "Stack.cpp")
    compile_product("EffectPlayer", "Player.cpp", False)
    print("Built six plugins and the player outside the checkout using only the public SDK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor-dir", type=Path, default=ROOT / "build/editor-win")
    parser.add_argument("--pack", type=Path, help="Override the host build directory content.ngap")
    parser.add_argument("--stage-root", type=Path, default=ROOT / "build/editor/extensions")
    parser.add_argument("--external", action="store_true", help="Compile isolated copies with clang-cl in a VS developer shell")
    args = parser.parse_args()
    with contextlib.ExitStack() as stack:
        path = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix="ngin-extension-"))).resolve()
        stage = args.stage_root.resolve()
        if args.external:
            stage.mkdir(parents=True, exist_ok=True)
            stage = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix="proof-", dir=stage)))
            external_build(path, stage)
        app = Deployment(args.editor_dir.resolve(), stage, path, args.pack)
        if args.external:
            route = stage / "Route/stage/plugins/Route.dll"
            with editor([*app.command(), "--extension", route, sha(route), "--no-landscape"], app.tmp) as call:
                check("scene.landscape.inspect" in catalog(call), "Disabling Landscape removed the shared service")
        app.deployment()
        print("Verified staged binary approvals, dependencies and remote grants")
        check(app.material() == app.material("Fieldcraft"), "Inspector changed material recipes or baked assets")
        print("Verified material history, graph and identical bakes with and without Fieldcraft")
        app.effects()
        print("Verified custom document workflow, recovery, services, cook bytes and deterministic replay")
        for file, digest in app.originals.items():
            check(sha(file) == digest, f"Deployment or fixture changed during test. {file}")
        print(f"Host and fixtures unchanged. Editor SHA256 {app.originals[app.exe]}")


if __name__ == "__main__":
    main()
