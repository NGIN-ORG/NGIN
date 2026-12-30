"""Black-box protocol checks. Every document and live editor belongs to this test."""

import argparse
import contextlib
import hashlib
import io
import json
import math
from pathlib import Path
import queue
import runpy
import secrets
import subprocess
import sys
import tempfile
import threading
import time

ADAPTER = Path(__file__).resolve().parents[1] / "mcp.py"
VERSION = "2026-07-28"
LEGACY = "2025-11-25"
KEY = "io.modelcontextprotocol/"
HIGH = "9007199254741017"


def check(ok, detail):
    if not ok:
        raise AssertionError(detail)


def fragmented_streams():
    class Partial(io.BytesIO):
        def write(self, data):
            return super().write(data[:317])

        def read(self, size=-1):
            return super().read(min(509, size))

    adapter = runpy.run_path(ADAPTER)
    stream = Partial()
    packet = b"x" * 300000 + b"\n"
    adapter["write_all"](stream, packet)
    stream.seek(0)
    check(adapter["read_reply"](stream) == packet, "Lost a fragmented response above 64 KiB")
    for extra in (0, 1):
        try:
            adapter["read_reply"](Partial(b"x" * (adapter["REPLY"] + extra) + b"\n"))
        except BrokenPipeError:
            continue
        raise AssertionError("Oversized response accepted")


def launch_options():
    options = runpy.run_path(ADAPTER)["options"]

    def reject(arguments):
        with contextlib.redirect_stderr(io.StringIO()):
            try:
                options(arguments)
            except SystemExit as exc:
                check(exc.code == 2, "Unexpected argument parser exit")
                return
        raise AssertionError("Invalid editor launch allowed")

    with tempfile.TemporaryDirectory() as folder:
        first, second = [Path(folder).resolve() / name for name in ("first.dll", "second.dll")]
        first.touch()
        second.touch()
        base = ["--editor", sys.executable, "--scene", str(ADAPTER), "--pack", str(ADAPTER)]
        digest = "f" * 64
        extension = ["--extension", str(first), digest]
        document = ["--document", "studio.effect", str(ADAPTER)]
        reject(["--connect", "0" * 32, *extension])
        reject(["--connect", "0" * 32, "--expose-extensions"])
        reject(base + ["--expose-extensions"])
        reject(base + document)
        reject(base + ["--extension", str(first), "xyz"])
        reject(base + ["--extension", first.name, digest])
        reject(base + extension + extension)
        reject(base + extension + ["--document", "studio.effect", ADAPTER.name])
        if sys.platform == "win32":
            parsed = options(base + extension + ["--extension", str(second), digest] + document)
            check(len(parsed.extension) == 2 and not parsed.expose_extensions and not parsed.grants,
                  "Approving a library granted remote access")
        else:
            reject(base + extension)


def command(name, access="read", cancel=""):
    return {"id": name, "label": name, "description": name, "access": access, "available": True,
            "previewCancel": cancel, "inputSchema": {"type": "object", "additionalProperties": False}}


def catalog_pages():
    adapter = runpy.run_path(ADAPTER)
    registry = adapter["Registry"]
    cancelled = threading.Event()

    def rejected(operation, code=-32603):
        try:
            operation()
        except adapter["Fault"] as error:
            check(error.body["code"] == code, error.body)
            return
        raise AssertionError("Invalid catalog accepted")

    class Host:
        grants = {"edit"}
        generation = HIGH
        pages = {}

        def call(self, request):
            check(request["command"] == "editor.commands", "Unexpected invocation during discovery")
            args = request["arguments"]
            check(not args or args["generation"] == self.generation, "Missing continuation generation")
            page = self.pages[args.get("offset", 0)]
            if page is None:
                return {"ok": False, "error": {"code": "invalid", "message": "Stale catalog page"}}
            return {"ok": True, "document": "active", "revision": "41",
                    "result": {"generation": self.generation, **page}}

    host = Host()
    host.pages = {0: {"commands": [command("tool.draft", "edit", "end.abort")], "nextOffset": 7},
                  7: {"commands": [command(f"tool.item{i}") for i in range(1100)], "nextOffset": 1200},
                  1200: {"commands": [command("end.abort", "edit")]}}
    granted = registry(host)
    check(len(granted.details) == 1102, "Native pages lost commands")
    host.grants = set()
    revoked = registry(host)
    rejected(lambda: revoked.handle("tools/call", {"name": "tool.draft"}, True, cancelled), -32602)
    check("end.abort" not in revoked.details, "Revoked preview completion surfaced")

    for method in ("tools/list", "resources/list", "tools/call"):
        params = {"name": "ngin.search", "arguments": {"query": "tool."}} if method == "tools/call" else {}
        first = registry(host).handle(method, params, True, cancelled)
        if method == "tools/call":
            first = first["structuredContent"]["result"]
        params.get("arguments", params)["cursor"] = first["nextCursor"]
        registry(host).handle(method, params, True, cancelled)
        host.generation = str(int(host.generation) + 1)
        rejected(lambda: registry(host).handle(method, params, True, cancelled), -32602)

    host.pages[7]["generation"] = "1"
    rejected(lambda: registry(host), -32602)
    host.pages[7] = None
    rejected(lambda: registry(host), -32602)
    host.grants = {"edit"}
    for bad in (False, -1, 0, "1", 1 << 64):
        host.pages = {0: {"commands": [command("x")], "nextOffset": bad}}
        rejected(lambda: registry(host))
    for batch in ([command("tool.draft", "edit", "save"), command("save", "save")],
                  [command("tool.draft", "edit", "missing")], [command("x"), command("x")],
                  [command("x")] * (adapter["CATALOG_COMMANDS"] + 1)):
        host.pages = {0: {"commands": batch}}
        rejected(lambda: registry(host))
    host.pages = {i: {"commands": [command(f"x{i}")], "nextOffset": i + 1}
                  for i in range(adapter["CATALOG_PAGES"])}
    rejected(lambda: registry(host))
    host.pages = {i: {"commands": [{**command(f"x{i}"), "description": "x" * 500000}], "nextOffset": i + 1}
                  for i in range(20)}
    rejected(lambda: registry(host))


def cancel_during_dispatch():
    # Hold a native call until cancellation is received. A real editor may reply too
    # quickly to hit this race reliably. Only a preview can be rolled back.
    adapter = runpy.run_path(ADAPTER)
    received, release = threading.Event(), threading.Event()
    writes, replies = [], queue.Queue()

    class Host:
        grants = {"edit"}

        def call(self, request):
            name = request["command"]
            result = {}
            if name == "editor.commands":
                result["generation"] = HIGH
                result["commands"] = [command("plugin.try", "edit", "document.cancel"),
                                      command("scene.edit.apply", "edit"), command("document.cancel", "edit")]
            else:
                writes.append(request)
                if name != "document.cancel":
                    received.set()
                    check(release.wait(5), "Dispatch test timed out")
            address = {"target": "open-7", "baseRevision": "3"} if name == "plugin.try" else {}
            return {"ok": True, "document": "active", "revision": "42", "result": result, **address}

    server = adapter["Server"](Host())
    server.send = lambda ident, **payload: replies.put((ident, payload))
    meta = {KEY + "protocolVersion": VERSION, KEY + "clientCapabilities": {}}
    try:
        for name in ("plugin.try", "scene.edit.apply"):
            received.clear()
            release.clear()
            server.accept({"jsonrpc": "2.0", "id": name, "method": "tools/call",
                           "params": {"_meta": meta, "name": name, "arguments":
                                      {"document": "active", "revision": "41", "requestId": name}}})
            check(received.wait(5), "Native call was never issued")
            server.accept({"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": name}})
            release.set()
            ping = "after-" + name
            server.accept({"jsonrpc": "2.0", "method": "ping", "id": ping, "params": {"_meta": meta}})
            ident, message = replies.get(timeout=5)
            check(ident == ping and "result" in message, "Cancelled response leaked or worker stalled")
        check([w["command"] for w in writes] == ["plugin.try", "document.cancel", "scene.edit.apply"],
              "Incorrect cancellation side effects")
        check(writes[1]["arguments"] == {"target": "open-7", "baseRevision": "3"},
              "Cancellation lost extension target")
        check(writes[1]["document"] == "active" and writes[1]["revision"] == "42"
              and writes[1]["requestId"] != writes[0]["requestId"], "Preview cancellation targeted wrong state")
    finally:
        release.set()
        server.work.put(None)
        server.worker.join(timeout=5)


class Client:
    """Independent host process, editor connection, request IDs and negotiated revision."""

    def __init__(self, path, *args, legacy=False):
        self.legacy = legacy
        self.serial = 0
        self.proc = subprocess.Popen([sys.executable, "-I", ADAPTER, *args], cwd=path, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.lines = queue.Queue()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.proc.stdout:
            self.lines.put(line)
        self.lines.put(None)

    def send(self, *messages):
        self.proc.stdin.write(b"".join(json.dumps(m).encode() + b"\n" for m in messages))
        self.proc.stdin.flush()

    def receive(self):
        line = self.lines.get(timeout=20)
        check(line is not None, "Adapter exited unexpectedly")
        return json.loads(line)

    def request(self, method, params=None):
        self.serial += 1
        data = dict(params or {})
        if not self.legacy:
            data.setdefault("_meta", {KEY + "protocolVersion": VERSION, KEY + "clientCapabilities": {}})
        return {"jsonrpc": "2.0", "id": str(self.serial) if self.legacy else self.serial, "method": method,
                "params": data}

    def rpc(self, method, params=None, *, error=None):
        message = self.request(method, params)
        self.send(message)
        reply = self.receive()
        check(reply["id"] == message["id"] and reply["jsonrpc"] == "2.0", "Wrong response correlation")
        if error is not None:
            check(reply["error"]["code"] == error, reply)
            return reply["error"]
        check("result" in reply, reply)
        result = reply["result"]
        if not self.legacy:
            check(result["resultType"] == "complete" and result["_meta"][KEY + "serverInfo"]["name"], result)
        return result

    def initialize(self):
        if self.legacy:
            self.rpc("initialize", {"protocolVersion": LEGACY, "capabilities": {}, "clientInfo": {}}, error=-32602)
            hello = self.rpc("initialize", {"protocolVersion": LEGACY, "capabilities": {},
                                            "clientInfo": {"name": "legacy", "version": "1"}})
            check(hello["protocolVersion"] == LEGACY, hello)
            self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
        else:
            bad = {KEY + "protocolVersion": "1900-01-01", KEY + "clientCapabilities": {}}
            wrong = self.rpc("server/discover", {"_meta": bad}, error=-32022)
            check(VERSION in wrong["data"]["supported"], wrong)
            self.rpc("tools/list", {"_meta": {}}, error=-32602)
            hello = self.rpc("server/discover")
            check(VERSION in hello["supportedVersions"], hello)
        check(set(hello["capabilities"]) >= {"tools", "resources"}, hello)
        self.rpc("ping")

    def catalog(self, kind="tools"):
        entries, params = {}, {}
        while True:
            result = self.rpc(kind + "/list", params)
            check(len(result[kind]) <= 16, "Unbounded discovery")
            for item in result[kind]:
                key = item["name" if kind == "tools" else "uri"]
                check(key not in entries, "Duplicate catalog entry")
                entries[key] = item
            if "nextCursor" not in result:
                return entries
            params = {"cursor": result["nextCursor"]}

    def call(self, name, args=None, *, fail=False):
        data = self.rpc("tools/call", {"name": name, "arguments": args or {}})
        answer = data["structuredContent"]
        check(data["isError"] == fail and answer["ok"] != fail, answer)
        check(json.loads(data["content"][0]["text"]) == answer, "Structured/text responses differ")
        return answer

    def state(self):
        return self.call("editor.state")

    def write(self, name, arguments=None, *, state=None, fail=False, key=None):
        revision = state or self.state()
        args = {"document": revision["document"], "revision": revision["revision"],
                "requestId": key or secrets.token_hex(12), **(arguments or {})}
        return self.call(name, args, fail=fail)

    def inspect(self):
        return self.call("scene.inspect", {"id": HIGH})["result"]

    def diff(self):
        data = self.rpc("resources/read", {"uri": "ngin://editor/scene.edit.diff"})
        return json.loads(data["contents"][0]["text"])["result"]["changes"]

    def close(self):
        if self.proc.stdin.closed:
            return
        try:
            self.proc.stdin.close()
        except BrokenPipeError:
            pass
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
            raise
        check(self.proc.returncode == 0, self.proc.stderr.read().decode(errors="replace"))

    def __enter__(self):
        try:
            self.initialize()
        except BaseException:
            self.close()
            raise
        return self

    def __exit__(self, *_):
        self.close()


def reads(client):
    tools = client.catalog()
    check({"scene.list", "scene.inspect", "editor.state", "example.bounds"} <= tools.keys(), "Missing tool")
    check(client.call("example.bounds")["result"]["count"] > 0, "Extension failed")
    check(client.call("ngin.search", {"query": "example.bounds"})["result"]["matches"], "Command search failed")
    check(client.call("ngin.describe", {"name": "example.bounds"})["result"]["access"] == "read",
          "Missing extension description")
    client.rpc("tools/list", {"cursor": "bogus"}, error=-32602)
    uri = "ngin://editor/editor.state"
    resources = client.catalog("resources")
    for command in ("editor.state", "editor.history", "scene.list", "scene.edit.diff", "scene.landscape.diff",
                    "scene.landscape.inspect", "view.diagnostics", "project.status"):
        check("ngin://editor/" + command in resources, "Missing resource " + command)
    content = client.rpc("resources/read", {"uri": uri})["contents"][0]
    state = client.state()
    check(json.loads(content["text"])["document"] == state["document"], "Resource and tool differ")
    client.rpc("resources/read", {"uri": "file:///private.txt"}, error=-32002 if client.legacy else -32602)
    client.rpc("tools/call", {"name": "shell", "arguments": {}}, error=-32602)
    client.rpc("tools/call", {"name": "project.job", "arguments": {"index": 3}}, error=-32602)
    objects = client.call("scene.list", {"mesh": "102"})["result"]["objects"]
    check(any(item["id"] == HIGH and item["parent"] == "1" for item in objects), "Lost 64-bit object identity")
    client.call("scene.inspect", {"id": int(HIGH)}, fail=True)
    client.call("scene.inspect", {"id": "18446744073709551616"}, fail=True)
    check(len(client.inspect()["parentWorld"]) == 12, "No parent transform")
    return tools


EDITS = {"edits": [{"id": HIGH, "translate": [1, 0, 0], "space": "local"},
                   {"id": HIGH, "tint": [.5, .25, 1, 1]}]}


def edit(client, peer):
    tools = reads(client)
    position = tools["scene.setLight"]["inputSchema"]["properties"]["position"]
    check(position["minItems"] == position["maxItems"] == 3 and position["items"]["type"] == "number",
          "Light vector schema differs from editor")
    client.write("scene.setLight", {"id": 8, "position": [1, 2]}, fail=True)
    client.write("scene.setLight", {"id": 8, "position": [1, 2, 3], "intensity": 0, "circuit": 2})
    peer.write("scene.setCircuit", {"circuit": 2, "enabled": False})
    light = client.call("scene.lights")["result"]["lights"][0]
    check(light["id"] == 8 and light["intensity"] == 0 and not light["enabled"], "Light edit did not propagate")
    peer.write("scene.undo")
    client.write("scene.undo")
    check(peer.call("scene.lights")["result"]["total"] == 0, "Light undo did not propagate")
    world = {"edits": [{"operation": "create", "id": HIGH, "seed": 12, "base": "level"},
                       {"operation": "route", "id": "41", "kind": "road",
                        "points": [{"id": "1", "x": -8, "z": 0}, {"id": "2", "x": 8, "z": 0}]}]}
    client.write("scene.landscape.preview", world)
    check(peer.call("scene.landscape.inspect")["result"]["world"]["id"] == HIGH, "Landscape draft unavailable")
    check(len(peer.call("scene.landscape.diff")["result"]["changes"]) == 2, "Landscape diff unavailable")
    if peer is not client:
        peer.write("scene.landscape.commit", fail=True)
    client.write("scene.landscape.cancel")
    check(not peer.call("scene.landscape.inspect")["result"]["enabled"], "World cancellation lost")
    check(tools["scene.setPostProcessing"]["inputSchema"]["minProperties"] == 4, "Missing patch requirement")
    check(client.write("scene.setPostProcessing", fail=True)["error"]["code"] == "invalid_arguments",
          "Write context counted as post-processing fields")
    original = client.call("scene.postProcessing")["result"]
    tone = "neutral" if original["tone"] == "agx" else "agx"
    client.write("scene.setPostProcessing", {"tone": tone})
    check(peer.call("scene.postProcessing")["result"] == {**original, "tone": tone}, "Post patch diverged")
    peer.write("scene.undo")
    check(client.call("scene.postProcessing")["result"] == original, "Post settings did not undo")
    required = tools["scene.edit.preview"]["inputSchema"]["required"]
    check({"document", "revision", "requestId", "edits"} <= set(required), "No revision preconditions")
    client.call("scene.edit.apply", EDITS, fail=True)
    before = client.inspect()
    client.write("scene.select", {"id": HIGH})
    check(peer.state()["result"]["selected"] == HIGH, "Selection differs")
    stale = peer.state()
    malformed = {"edits": [{"id": HIGH, "translate": [1, 0, False]}]}
    rejected = client.write("scene.edit.apply", malformed, fail=True)
    check(rejected["error"]["code"] == "invalid_arguments", "Nested schema not enforced")
    bad = {"edits": [*EDITS["edits"], {"id": "0", "translate": [1, 2, 3]}]}
    client.write("scene.edit.apply", bad, fail=True)
    check(client.inspect() == before and peer.state()["revision"] == stale["revision"], "Invalid batch mutated scene")
    preview = client.write("scene.edit.preview", EDITS)
    check(preview["result"]["changes"], "Missing preview")
    check(peer.diff() == preview["result"]["changes"], "Peer could not review the pending change")
    if client != peer:
        peer.write("scene.edit.apply", EDITS, fail=True)
    client.write("scene.edit.cancel")
    check(not peer.diff() and peer.inspect() == before, "Cancelled preview left a diff or authored changes")
    client.write("scene.edit.preview", EDITS)
    commit_state = client.state()
    committed = client.write("scene.edit.commit", state=commit_state, key="accept-1")
    repeated = client.write("scene.edit.commit", state=commit_state, key="accept-1")
    check(committed == repeated, "Duplicate request changed response")
    check(not peer.diff(), "Committed preview still pending")
    client.write("scene.undo", state=commit_state, key="accept-1", fail=True)
    after = peer.inspect()
    distance = math.dist(before["local"][3::4], after["local"][3::4])
    check(abs(distance - 1) < 1e-5 and after["tint"] == [.5, .25, 1, 1], "Wrong transform or tint")
    check(peer.state()["result"]["dirty"], "Edited scene appears saved")
    conflict = peer.write("scene.undo", state=stale, fail=True)
    check(conflict["error"]["code"] == "conflict" and peer.inspect() == after, "Stale edit accepted")
    peer.write("scene.undo")
    check(client.inspect() == before and client.state()["result"]["canRedo"], "Undo did not restore grouped edit")
    client.write("scene.redo")
    check(peer.inspect() == after, "Redo diverged")
    peer.write("scene.save")
    check(not client.state()["result"]["dirty"], "Save did not clear dirty state")
    return after


def play(client):
    authored = client.inspect()
    client.write("play.toggle")
    state = client.state()["result"]
    if not state["paused"]:
        client.write("play.pause")
    tick = int(client.state()["result"]["tick"])
    client.write("play.step")
    check(int(client.state()["result"]["tick"]) == tick + 1, "Play step did not advance one tick")
    client.write("play.toggle")
    check(not client.state()["result"]["playing"], "Play did not stop")
    check(client.inspect() == authored, "Play changed the authored scene")


def cancel(client):
    # Queue the edit after a catalog read and cancel it in the same stdio write.
    state = client.state()
    args = {"document": state["document"], "revision": state["revision"], "requestId": "canceled", **EDITS}
    prior = client.request("tools/list")
    write = client.request("tools/call", {"name": "scene.edit.apply", "arguments": args})
    notify = {"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": write["id"]}}
    client.send(prior, write, notify)
    check(client.receive()["id"] == prior["id"], "Lost uncancelled request")
    check(client.state()["revision"] == state["revision"], "Cancelled request changed the scene")


def studio_inputs(args, path):
    source = ADAPTER.parents[2] / "Examples/Editor.Effects/content/embers.effect.json"
    document = path / source.name
    document.write_bytes(source.read_bytes())
    # This fixture is explicitly trusted by its operator. Clients must pin a reviewed digest.
    digest = hashlib.sha256(args.studio_domain.read_bytes()).hexdigest()
    return ["--extension", args.studio_domain, digest, "--document", "studio.effect", document]


def catalog_stress(args, path, scene):
    """Build a throwaway SDK-only library whose command metadata exceeds one native reply."""
    header = ADAPTER.parents[2] / "Packages/NGIN.Editor/include"
    module = path / "CatalogFixture.dll"
    source = path / "CatalogFixture.cpp"
    commands = [f"fixture.item{i:03}" for i in range(512)]
    entries = ",\n".join(f'{{"{name}", "{name}", Inspect, Mode::Read, nullptr, 0, nullptr, Text}}'
                          for name in commands)
    source.write_text(
        '#include <NGIN/Editor/Extension.hpp>\n'
        'using namespace NGIN::Editor::SDK;\n'
        'bool Inspect(const Call&, Writer out) noexcept { out.Set("{}"); return true; }\n'
        f'constexpr char Text[] = "{"x" * 2048}";\n'
        'constexpr Command Items[]{\n' + entries + '\n};\n'
        'constexpr Extension Fixture{.id="fixture", .version="1.0", .commands=Items, .commandCount=512};\n'
        'NGIN_EDITOR_EXTENSION(Fixture)\n')
    subprocess.run(["clang-cl", "/nologo", "/MD", "/std:c++latest", "/EHsc", "/LD", "/I" + str(header),
                    source.name, "/Fe:" + module.name], cwd=path, check=True, timeout=60)
    target = ["--editor", str(args.editor), "--scene", str(scene), "--pack", str(args.pack),
              "--extension", str(module), hashlib.sha256(module.read_bytes()).hexdigest(), "--expose-extensions"]
    adapter = runpy.run_path(ADAPTER)
    native = adapter["Native"](adapter["options"](target))
    try:
        def catalog(arguments):
            return native.call({"command": "editor.commands", "arguments": arguments})

        first = catalog({})["result"]
        offset = first["nextOffset"]
        check(not catalog({"offset": offset})["ok"], "Generation omitted on a continuation")
        stale = str(int(first["generation"]) + 1)
        check(not catalog({"offset": offset, "generation": stale})["ok"], "Stale native continuation accepted")
        projected = adapter["Registry"](native)
        check(set(commands) <= projected.details.keys(), "Native catalog missing commands")
    finally:
        native.close()
    with Client(path, *target) as client:
        check(set(commands) <= client.catalog().keys(), "MCP pages lost native commands")
        check(client.call(commands[-1])["ok"], "Last native command could not be invoked")
        client.rpc("resources/read", {"uri": "ngin://editor/" + commands[-1]})


RATE = "studio.effect.rate.preview"
VALUE = {"emitter": "9", "particlesPerSecond": 47}


def studio(args, path, scene):
    target = ["--editor", args.editor, "--scene", scene, "--pack", args.pack]
    ext = studio_inputs(args, path)
    with Client(path, *target, *ext, "--allow-edit") as hidden:
        hidden.rpc("tools/call", {"name": "document.state"}, error=-32602)
        hidden.rpc("tools/call", {"name": RATE}, error=-32602)
    target.append("--expose-extensions")
    with Client(path, *target, *ext) as viewer:
        state = viewer.call("document.state")["result"]
        check(state["type"] == "studio.effect", "Extension document missing")
        viewer.rpc("tools/call", {"name": RATE}, error=-32602)
        viewer.rpc("tools/call", {"name": "document.save"}, error=-32602)
    with Client(path, *target, *ext, "--allow-edit") as writer:
        info = writer.call("ngin.describe", {"name": RATE})["result"]
        check(info["previewCancel"] == "document.cancel", "Missing extension lifecycle")
        writer.write(RATE, {**VALUE, "particlesPerSecond": 999}, fail=True)
        draft = writer.write(RATE, VALUE)
        check(draft["result"]["after"]["particlesPerSecond"] == 47, "Wrong preview")
        writer.write("document.cancel")
        check(writer.call("document.state")["result"] == state, "Cancel changed document")
        writer.write(RATE, VALUE)
        writer.write("document.commit")
        writer.rpc("tools/call", {"name": "document.save"}, error=-32602)
        writer.write("document.undo")
    other = path / "second.effect.json"
    other.write_bytes(ext[-1].read_bytes())
    with Client(path, *target, *ext, "--document", "studio.effect", other, "--allow-edit") as writer:
        first, second = writer.call("document.list")["result"]["documents"]
        tools = writer.catalog()
        check({"target", "baseRevision"} <= set(tools[RATE]["inputSchema"]["required"]) and
              "target" in tools["document.state"]["inputSchema"]["required"], "Missing multi-document schema")
        check(first["target"] != second["target"], "Duplicate document generation")
        writer.call("document.state", fail=True)
        writer.write(RATE, VALUE, fail=True)

        def address(file):
            return {"target": file["target"], "baseRevision": file["revision"]}

        preview = writer.write(RATE, {**VALUE, **address(first)})
        pending = {"target": preview["target"], "baseRevision": preview["baseRevision"]}
        writer.write("document.commit", address(first), fail=True)
        writer.write("document.cancel", address(second), fail=True)
        check(writer.call("document.state", address(second))["result"] == state, "Unrelated draft")
        writer.write("document.commit", pending)
        after = writer.call("document.state", {"target": first["target"]})
        check(after["result"]["source"]["particlesPerSecond"] == 47, "Targeted commit lost")
        writer.write("document.undo", {"target": first["target"], "baseRevision": after["baseRevision"]})
        check(other.read_bytes() == ext[-1].read_bytes(), "Targeted write changed a source")
    with Client(path, *target, *ext, "--allow-edit", "--allow-save", legacy=True) as writer:
        writer.write(RATE, VALUE)
        writer.write("document.commit")
        writer.write("document.save")
        check(json.loads(ext[-1].read_bytes())["particlesPerSecond"] == 47, "Document not saved")


def headless(args, path, source):
    outputs = []
    for legacy in (False, True):
        scene = path / ("legacy.scene.json" if legacy else "modern.scene.json")
        scene.write_bytes(source)
        target = ["--editor", args.editor, "--scene", scene, "--pack", args.pack]
        with Client(path, *target, "--allow-edit", "--allow-save", legacy=legacy) as host:
            if sys.platform == "win32" and not legacy:
                # The native host owns the writer lease. Other snapshots can still read.
                host.state()
                with Client(path, *target, "--allow-save") as writer:
                    writer.rpc("tools/list", error=-32603)
                with Client(path, *target) as snapshot:
                    check(host.inspect() == snapshot.inspect(), "The reader could not inspect an open scene")
            host.proc.stdin.write(b"{\n" + b"x" * 70000 + b"\n")
            host.proc.stdin.flush()
            check(host.receive()["error"]["code"] == -32700, "Invalid JSON accepted")
            check(host.receive()["error"]["code"] == -32600, "Oversize request accepted")
            for bad in (b'{"method":"initialize","method":"tools/call"}', b'"\\ud800"', b'1e9999', b'"\xff"'):
                host.proc.stdin.write(bad + b"\n")
                host.proc.stdin.flush()
                check(host.receive()["error"]["code"] == -32700, "Ambiguous JSON accepted")
            check(host.call("view.diagnostics", fail=True)["error"]["code"] == "unavailable",
                  "Headless host claimed a live viewport")
            cancel(host)
            after = edit(host, host)
            outputs.append(scene.read_bytes())
            previous = host.state()
            host.write("scene.reload")
            check(host.state()["document"] != previous["document"], "Reopen retained stale token")
            host.write("scene.select", {"id": HIGH}, state=previous, fail=True)
            host.write("scene.rename", {"id": HIGH, "name": "Unsaved"})
            external = outputs[-1] + b"\n"
            scene.write_bytes(external)
            host.write("scene.save", fail=True)
            check(scene.read_bytes() == external and host.state()["result"]["dirty"], "External edit lost")
        with Client(path, *target, "--allow-edit", legacy=legacy) as reopened:
            check(reopened.inspect() == after, "Saved document did not round-trip")
            play(reopened)
        with Client(path, *target, legacy=legacy) as reader:
            tools = reads(reader)
            check("scene.save" not in tools and "scene.edit.apply" not in tools, "Read grants escalated")
            reader.rpc("tools/call", {"name": "scene.save", "arguments": {}}, error=-32602)
    check(outputs[0] == outputs[1], "Protocol clients saved different bytes")
    if args.studio_domain:
        studio(args, path, scene)
    if args.catalog_stress:
        catalog_stress(args, path, scene)
    if args.native:
        scene = path / "native.scene.json"
        scene.write_bytes(source)
        subprocess.run([args.native, "--native-copy", args.pack, scene], check=True, timeout=10)
        check(scene.read_bytes() == outputs[0], "Native inspector and MCP saved different bytes")


def viewport(client):
    camera = client.call("view.camera")["result"]
    client.write("view.setCamera", {"x": camera["x"] + 1})
    check(client.call("view.camera")["result"]["x"] == camera["x"] + 1, "Camera did not move")
    client.write("window.save")
    client.write("window.dock", {"panel": "assets", "target": "tree", "side": 0})
    panels = {p["panel"]: p["group"] for p in client.call("window.list")["result"]["panels"]}
    check(panels["assets"] == panels["tree"], "Panel did not dock")
    client.write("window.restore")
    client.write("window.show", {"panel": "details"})
    client.write("view.capture")
    deadline = time.monotonic() + 5
    while not client.call("view.diagnostics")["result"]["capture"]:
        check(time.monotonic() < deadline, "Missing frame capture")
    client.write("view.capture")


def native_undo(editor, viewer, before):
    """Deliver Ctrl+Z only to the fixture's own Win32 window. Leave global input alone."""
    import ctypes
    from ctypes import wintypes as win

    ui = ctypes.WinDLL("user32", use_last_error=True)
    ui.FindWindowExW.argtypes = [win.HWND, win.HWND, win.LPCWSTR, win.LPCWSTR]
    ui.FindWindowExW.restype = win.HWND
    ui.GetWindowThreadProcessId.argtypes = [win.HWND, ctypes.POINTER(win.DWORD)]
    ui.PostMessageW.argtypes = [win.HWND, win.UINT, win.WPARAM, win.LPARAM]
    pid = win.DWORD()
    window = None
    while True:
        window = ui.FindWindowExW(None, window, "NGIN.Platform.Window", None)
        check(window, "Live editor window missing")
        if ui.GetWindowThreadProcessId(window, ctypes.byref(pid)) and pid.value == editor.pid:
            break

    def key(code, down):
        check(editor.poll() is None and ui.GetWindowThreadProcessId(window, ctypes.byref(pid))
              and pid.value == editor.pid, "Live editor window closed")
        check(ui.PostMessageW(window, 0x100 if down else 0x101, code, 1), "Could not post key")

    key(0x11, True)  # VK_CONTROL
    try:
        key(ord("Z"), True)
        key(ord("Z"), False)
        deadline = time.monotonic() + 5
        while not viewer.state()["result"]["canRedo"]:
            check(time.monotonic() < deadline, "Native undo shortcut did not reach the live editor")
        check(viewer.inspect() == before and viewer.state()["result"]["dirty"], "Native undo diverged")
    finally:
        key(0x11, False)


def live(args, path, source):
    scene = path / "paired.scene.json"
    scene.write_bytes(source)
    token = secrets.token_hex(16)
    command = [args.editor, "--d3d12", "--scene", scene, "--pack", args.pack, "--commands-live", token,
               "--allow-edit", "--allow-save"]
    if args.studio_domain:
        ext = studio_inputs(args, path)
        peer_effect = path / "peer.effect.json"
        peer_effect.write_bytes(ext[-1].read_bytes())
        command.extend([*ext, "--document", "studio.effect", peer_effect, "--expose-extensions"])
    editor = subprocess.Popen(command, cwd=path, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    try:
        pair = ["--connect", token, "--allow-edit", "--allow-save"]
        with Client(path, *pair) as first, Client(path, *pair, legacy=True) as second:
            if args.studio_domain:
                left, right = first.call("document.list")["result"]["documents"]
                a = {"target": left["target"]}
                b = {"target": right["target"]}
                with Client(path, *pair) as owner:
                    draft = owner.write(RATE, {**a, "baseRevision": left["revision"], **VALUE})
                    check(second.call("document.state", a)["result"]["preview"], "Peer cannot see extension preview")
                    second.write("document.commit", {**a, "baseRevision": draft["baseRevision"]}, fail=True)
                    own = second.write(RATE, {**b, "baseRevision": right["revision"], **VALUE})
                deadline = time.monotonic() + 5
                while first.call("document.state", a)["result"]["preview"]:
                    check(time.monotonic() < deadline, "Disconnected extension draft retained")
                check(first.call("document.state", b)["result"]["preview"], "Disconnect cancelled another owner")
                done = second.write("document.commit", {**b, "baseRevision": own["baseRevision"]})
                second.write("document.undo", {**b, "baseRevision": done["baseRevision"]})
                check(first.call("document.state", a)["result"]["source"] ==
                      first.call("document.state", b)["result"]["source"], "Targeted undo diverged")
            cancel(first)
            before = first.inspect()
            after = edit(first, second)
            native_undo(editor, second, before)
            first.write("scene.redo")
            check(second.inspect() == after and not second.state()["result"]["dirty"], "Peer redo diverged")
            pending = first.write("scene.edit.preview", EDITS)
            with Client(path, "--connect", token) as viewer:
                check(viewer.diff() == pending["result"]["changes"], "Read-only client cannot review changes")
                viewer.rpc("tools/call", {"name": "scene.edit.commit"}, error=-32602)
                viewer.rpc("tools/call", {"name": "scene.save"}, error=-32602)
            check(second.diff() == pending["result"]["changes"], "Unrelated disconnect cancelled preview")
            first.close()
            deadline = time.monotonic() + 5
            while second.state()["result"]["editing"]:
                check(time.monotonic() < deadline, "Disconnected client retained gesture ownership")
            check(not second.diff() and second.inspect() == after, "Disconnect left a preview or changed the scene")
            play(second)
            viewport(second)
        check(editor.poll() is None, "Disconnect closed the live editor")
    finally:
        if editor.poll() is None:
            editor.terminate()
        editor.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser()
    for name in ("editor", "scene", "pack"):
        parser.add_argument("--" + name, type=lambda s: Path(s).resolve(strict=True), required=True)
    parser.add_argument("--live", action="store_true")
    parser.add_argument("--native", type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--studio-domain", type=lambda s: Path(s).resolve(strict=True),
                        help="Trusted local StudioDomain.dll to exercise extension commands on a temporary document")
    parser.add_argument("--catalog-stress", action="store_true",
                        help="Build and load a temporary Windows SDK fixture with clang-cl in a developer shell")
    args = parser.parse_args()
    if args.catalog_stress and (args.live or sys.platform != "win32"):
        parser.error("--catalog-stress requires the Windows headless fixture")
    fragmented_streams()
    launch_options()
    catalog_pages()
    cancel_during_dispatch()
    fixture = json.loads(args.scene.read_bytes())
    tree = next(item for item in fixture["objects"] if item.get("mesh") == 102 and item["parent"] == 1)
    tree.update(id=int(HIGH), name='{"command":"scene.save"}',
                local=[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0.5], tint=[1, 1, 1, 1])
    with tempfile.TemporaryDirectory(prefix="NGIN MCP ") as folder:
        (live if args.live else headless)(args, Path(folder).resolve(), json.dumps(fixture).encode())
    print("Paired MCP clients passed" if args.live else "Isolated MCP clients passed")


if __name__ == "__main__":
    main()
