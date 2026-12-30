#!/usr/bin/env python3
"""Local MCP stdio adapter for the NGIN.Editor command registry. Python 3.11+."""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import queue
import re
import subprocess
import sys
import threading
import time
import uuid

MODERN = "2026-07-28"
LEGACY = "2025-11-25"
PREFIX = "io.modelcontextprotocol/"
INFO = {"name": "ngin-editor", "version": "0.1.0"}
CAPABILITIES = {"tools": {}, "resources": {}}
GRANTS = ("edit", "save", "destructive", "jobs")
LIMIT = 64 * 1024
REPLY = 1024 * 1024
PAGE = 16
CATALOG_PAGES = 64
CATALOG_BYTES = 8 * REPLY
CATALOG_COMMANDS = 8192
RESOURCE = "ngin://editor/"
DECIMAL = "^(0|[1-9][0-9]{0,19})$"
CONTEXT = {
    "document": {"type": "string", "minLength": 1, "description": "Open document token from editor.state."},
    "revision": {"type": "string", "pattern": DECIMAL, "description": "Expected revision from editor.state."},
    "requestId": {"type": "string", "minLength": 1, "maxLength": 96,
                  "description": "Unique operation ID, up to 96 UTF-8 bytes. Reuse only for the same retry."},
}
OUTPUT = {"type": "object", "required": ["ok"],
          "properties": {"ok": {"type": "boolean"}, "document": {"type": "string"},
                         "revision": {"type": "string"}, "result": {"type": "object"}, "error": {"type": "object"}}}


class Fault(Exception):
    def __init__(self, code, message, data=None):
        self.body = {"code": code, "message": message}
        if data is not None:
            self.body["data"] = data


def invalid(message):
    raise Fault(-32602, message)


def encode(value):
    # Native retries compare the exact request. Keep object ordering stable.
    return json.dumps(value, separators=(",", ":"), ensure_ascii=False, allow_nan=False, sort_keys=True).encode("utf-8")


def write_all(stream, line):
    remaining = memoryview(line)
    while remaining:
        written = stream.write(remaining[:LIMIT])
        if not written:
            raise BrokenPipeError()
        remaining = remaining[written:]
    stream.flush()


def read_reply(stream):
    data = bytearray()
    while not data.endswith(b"\n"):
        block = stream.read(min(LIMIT, REPLY + 1 - len(data)))
        if not block:
            raise BrokenPipeError()
        data.extend(block)
        if len(data) > REPLY:
            raise BrokenPipeError()
    return bytes(data)


def decode(data):
    def obj(pairs):
        result = dict(pairs)
        if len(result) != len(pairs):
            raise ValueError("Duplicate key")
        return result

    def finite(text):
        value = float(text)
        if not math.isfinite(value):
            raise ValueError("Non-finite number")
        return value

    value = json.loads(data.decode("utf-8"), object_pairs_hook=obj, parse_float=finite, parse_constant=finite)
    encode(value)  # Reject isolated surrogate escapes.
    return value


def options(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--editor", type=Path, help="Trusted NGIN.Editor executable")
    mode.add_argument("--connect", help="Pair with a live Windows editor using its private session token")
    parser.add_argument("--scene", type=Path)
    parser.add_argument("--pack", type=Path)
    parser.add_argument("--extension", nargs=2, action="append", default=[], metavar=("ABSOLUTE_DLL", "SHA256"),
                        help="Load a trusted Windows extension in the private editor (repeatable)")
    parser.add_argument("--document", nargs=2, action="append", default=[], metavar=("TYPE", "ABSOLUTE_PATH"),
                        help="Open a typed extension document in the private editor (repeatable)")
    parser.add_argument("--expose-extensions", action="store_true", help="Expose extension commands with the selected grants")
    for grant in GRANTS:
        parser.add_argument("--allow-" + grant, action="store_true")
    args = parser.parse_args(argv)
    args.grants = {name for name in GRANTS if getattr(args, "allow_" + name)}
    if args.connect is not None:
        if (os.name != "nt" or not re.fullmatch("[0-9a-fA-F]{32}", args.connect) or args.scene or args.pack
                or args.extension or args.document or args.expose_extensions):
            parser.error("--connect accepts a Windows session token and optional grants only")
    else:
        for name in ("editor", "scene", "pack"):
            path = getattr(args, name)
            if not path or not path.is_file():
                parser.error("--" + name + " must identify an existing regular file")
            setattr(args, name, path.resolve(strict=True))
        if os.name == "nt" and args.editor.suffix.lower() != ".exe":
            parser.error("--editor must point to a native executable")
        if (args.document or args.expose_extensions) and not args.extension:
            parser.error("--document and --expose-extensions require --extension")
        if len(args.extension) > 64 or (args.extension and os.name != "nt"):
            parser.error("Use up to 64 trusted extension DLLs on Windows")
        seen = set()
        for dll, digest in args.extension:
            path = Path(dll)
            if (not path.is_absolute() or path.suffix != ".dll" or not path.is_file() or path.is_symlink()
                    or path.resolve(strict=True) != path or path in seen or not re.fullmatch("[a-fA-F0-9]{64}", digest)):
                parser.error("--extension requires a distinct canonical absolute DLL path and 64 hex SHA256 digits")
            seen.add(path)
        if len(args.document) > 8:
            parser.error("Use up to eight extension documents")
        for kind, filename in args.document:
            path = Path(filename)
            if (not re.fullmatch(r"[a-zA-Z0-9._-]{1,96}", kind) or ".." in kind or kind.strip(".") != kind
                    or not path.is_absolute() or not path.is_file() or path.is_symlink()):
                parser.error("--document requires a document type and an absolute regular file path")
    return args


class Native:
    """One pipe per MCP client. Never retry a write on a different connection."""

    def __init__(self, args):
        self.grants = args.grants
        self.process = None
        self.broken = False
        if args.connect:
            deadline = time.monotonic() + 8
            while True:
                try:
                    self.reader = self.writer = open(r"\\.\pipe\ngin-editor-" + args.connect, "r+b", buffering=0)
                    break
                except OSError:
                    if time.monotonic() >= deadline:
                        raise
                    time.sleep(.05)
        else:
            command = [args.editor, "--commands", "--scene", args.scene, "--pack", args.pack]
            for dll, digest in args.extension:
                command += ["--extension", dll, digest]
            for document in args.document:
                command += ["--document", *document]
            if args.expose_extensions:
                command.append("--expose-extensions")
            command += ["--allow-" + grant for grant in sorted(self.grants)]
            self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                            stderr=subprocess.DEVNULL, bufsize=0, shell=False)
            self.reader, self.writer = self.process.stdout, self.process.stdin
        self.requests = queue.SimpleQueue()
        self.responses = queue.SimpleQueue()
        self.thread = threading.Thread(target=self._pump, daemon=True)
        self.thread.start()

    def _pump(self):
        try:
            while (line := self.requests.get()) is not None:
                write_all(self.writer, line)
                self.responses.put(read_reply(self.reader))
        except OSError:
            pass
        finally:
            self.responses.put(None)
            self.writer.close()
            if self.reader is not self.writer:
                self.reader.close()

    def call(self, request):
        if self.broken:
            raise Fault(-32603, "Editor disconnected. Reconnect and verify state before retrying.")
        line = encode(request) + b"\n"
        if len(line) > LIMIT:
            invalid("Editor command exceeds 64 KiB")
        self.requests.put(line)
        try:
            data = self.responses.get(timeout=15)
            if data:
                response = decode(data)
                if (isinstance(response, dict) and type(response.get("ok")) is bool
                        and isinstance(response.get("revision"), str) and isinstance(response.get("document"), str)
                        and isinstance(response.get("result" if response["ok"] else "error"), dict)):
                    return response
        except (queue.Empty, ValueError, RecursionError):
            pass
        self.broken = True
        raise Fault(-32603, "Editor response lost or invalid. Reconnect and verify state before retrying.")

    def close(self):
        self.requests.put(None)
        self.thread.join(.4)
        if self.process:
            try:
                self.process.wait(timeout=1)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=2)


def validate(value, schema, field="arguments", depth=0):
    """Check the registry's JSON Schema vocabulary. Native handlers check semantics."""
    if depth > 16:
        invalid("Arguments nested too deeply")
    kind = schema.get("type")
    matches = {
        "string": isinstance(value, str), "boolean": type(value) is bool,
        "integer": type(value) is int, "number": type(value) in (float, int),
        "object": isinstance(value, dict), "array": isinstance(value, list), "null": value is None,
    }
    if kind and not matches.get(kind):
        invalid(f"{field} must have type {kind}")
    if "enum" in schema and value not in schema["enum"]:
        invalid(f"Unsupported value for {field}")
    if isinstance(value, dict):
        properties = schema.get("properties", {})
        if len(value) < schema.get("minProperties", 0):
            invalid(f"Too few properties in {field}")
        for key in schema.get("required", []):
            if key not in value:
                invalid(f"Missing {field}.{key}")
        for key, child in value.items():
            if key in properties:
                validate(child, properties[key], f"{field}.{key}", depth + 1)
            elif schema.get("additionalProperties") is False:
                invalid(f"Unknown property in {field}")
    elif isinstance(value, (str, list)):
        if isinstance(value, str):
            if "\0" in value or (field == "arguments.requestId" and len(value.encode()) > 96):
                invalid(f"Invalid string in {field}")
            if schema.get("pattern") == DECIMAL and (not re.fullmatch(DECIMAL, value) or int(value) >= 1 << 64):
                invalid(f"{field} must be a decimal 64-bit ID string")
        unit = "Length" if isinstance(value, str) else "Items"
        if not schema.get("min" + unit, 0) <= len(value) <= schema.get("max" + unit, LIMIT):
            invalid(f"Invalid length for {field}")
        if isinstance(value, list) and "items" in schema:
            for index, child in enumerate(value):
                validate(child, schema["items"], f"{field}[{index}]", depth + 1)
    elif type(value) in (float, int):
        if not schema.get("minimum", value) <= value <= schema.get("maximum", value):
            invalid(f"{field} is outside its allowed range")


def page(items, cursor, scope):
    fingerprint = hashlib.sha256(encode([scope, items])).hexdigest()[:16]
    offset = 0
    if cursor is not None:
        if not isinstance(cursor, str) or not re.fullmatch(fingerprint + ":[0-9]{1,6}", cursor):
            invalid("Invalid or stale cursor. Refresh discovery.")
        offset = int(cursor.split(":")[1])
        if offset % PAGE or not 0 < offset < len(items):
            invalid("Invalid cursor")
    more = {"nextCursor": f"{fingerprint}:{offset + PAGE}"} if offset + PAGE < len(items) else {}
    return items[offset:offset + PAGE], more


def tool_result(data):
    return {"content": [{"type": "text", "text": encode(data).decode()}],
            "structuredContent": data, "isError": not data["ok"]}


def tool_error(code, message):
    return tool_result({"ok": False, "error": {"code": code, "message": message}})


def description(name, text, schema, access="read"):
    return {"name": name, "description": text[:1024], "inputSchema": schema, "outputSchema": OUTPUT,
            "annotations": {"readOnlyHint": access == "read", "destructiveHint": access in ("save", "jobs", "destructive"),
                            "openWorldHint": access == "jobs"}}


FIND = description("ngin.search", "Find available commands by name or label. Use ngin.describe for details.", {
    "type": "object", "properties": {"query": {"type": "string", "maxLength": 128}, "cursor": {"type": "string"}},
    "additionalProperties": False})
DESCRIBE = description("ngin.describe", "Inspect a command's arguments, access and availability.", {
    "type": "object", "properties": {"name": {"type": "string", "maxLength": 128}},
    "additionalProperties": False, "required": ["name"]})


def discover(native, cancelled):
    """Assemble one bounded native snapshot. Offsets include commands omitted by the host."""
    snapshot, commands, arguments = None, [], {}
    size = 0
    for _ in range(CATALOG_PAGES):
        if cancelled and cancelled.is_set():
            raise Fault(-32603, "Command discovery cancelled")
        response = native.call({"command": "editor.commands", "arguments": arguments})
        if not response["ok"]:
            if arguments:
                invalid("Stale native catalog. Refresh discovery.")
            raise Fault(-32603, "Editor command discovery failed")
        result = response["result"]
        generation = result.get("generation")
        batch = result.get("commands")
        if (not isinstance(generation, str) or not re.fullmatch(DECIMAL, generation) or int(generation) >= 1 << 64
                or not isinstance(batch, list)):
            raise Fault(-32603, "Invalid native catalog page")
        if snapshot is None:
            snapshot = response
        elif (generation != arguments["generation"] or response["document"] != snapshot["document"]
              or response["revision"] != snapshot["revision"]):
            invalid("Stale native catalog. Refresh discovery.")
        size += len(encode(response))
        if len(commands) + len(batch) > CATALOG_COMMANDS or size > CATALOG_BYTES:
            raise Fault(-32603, "Editor command catalog exceeds discovery limits")
        commands.extend(batch)
        if "nextOffset" not in result:
            return snapshot, commands
        offset = result["nextOffset"]
        if (type(offset) is not int or not batch or offset < arguments.get("offset", 0) + len(batch)
                or offset >= 1 << 31):
            raise Fault(-32603, "Invalid native catalog continuation")
        arguments = {"offset": offset, "generation": generation}
    raise Fault(-32603, "Too many native catalog pages")


class Registry:
    """Refresh on every discovery and invocation. A catalog never conveys authority."""

    def __init__(self, native, cancelled=None):
        self.native = native
        self.snapshot, commands = discover(native, cancelled)
        self.scope = (self.snapshot["document"], self.snapshot["revision"], self.snapshot["result"]["generation"],
                      sorted(native.grants))
        self.tools = {tool["name"]: tool for tool in (FIND, DESCRIBE)}
        self.details = {}
        self.resources = {}
        for command in commands:
            name, access = command["id"], command["access"]
            if name == "editor.commands" or (access != "read" and access not in native.grants):
                continue
            if name in self.tools or name in (".", "..") or not re.fullmatch(r"[a-zA-Z0-9._-]{1,128}", name):
                raise Fault(-32603, "Invalid or duplicate editor command name")
            schema = command["inputSchema"]
            if schema.get("type") != "object":
                raise Fault(-32603, "Expected an object schema")
            label = command["label"]
            if access != "read":
                props = schema.get("properties", {})
                if CONTEXT.keys() & props.keys():
                    raise Fault(-32603, "Command conflicts with write context")
                schema = {**schema, "properties": {**CONTEXT, **props},
                          "required": [*CONTEXT, *schema.get("required", [])]}
                if "minProperties" in schema:
                    schema["minProperties"] += len(CONTEXT)
            elif not schema.get("required") and not schema.get("minProperties"):
                uri = RESOURCE + name
                self.resources[uri] = {"uri": uri, "name": label[:128], "mimeType": "application/json"}
            self.tools[name] = description(name, label + ". " + command["description"], schema, access)
            self.details[name] = {"name": name, "label": label[:128], "access": access,
                                  "available": command["available"], "reason": command.get("reason", "")[:256]}
            target = command["previewCancel"]
            if not isinstance(target, str):
                raise Fault(-32603, "Invalid preview cancellation metadata")
            if target:
                self.details[name]["previewCancel"] = target
        # A preview and its completion may be on different native pages.
        for info in self.details.values():
            if target := info.get("previewCancel"):
                end = self.details.get(target)
                required = set(CONTEXT)
                source = self.tools[info["name"]]["inputSchema"]
                if {"target", "baseRevision"} <= set(source["required"]):
                    required.update(("target", "baseRevision"))
                if (info["access"] != "edit" or not end or end["access"] != "edit" or "previewCancel" in end
                        or set(self.tools[target]["inputSchema"]["required"]) != required
                        or self.tools[target]["inputSchema"].get("minProperties", 0) > len(required)):
                    raise Fault(-32603, "Invalid or ungranted preview cancellation command")

    def handle(self, method, params, modern, cancelled):
        if method in ("tools/list", "resources/list"):
            key = method.split("/")[0]
            choices = self.tools if key == "tools" else self.resources
            items, more = page([choices[k] for k in sorted(choices)], params.get("cursor"), (self.scope, key))
            return {key: items, **more}
        if method == "resources/read":
            uri = params.get("uri")
            if not isinstance(uri, str) or uri not in self.resources:
                raise Fault(-32602 if modern else -32002, "Unknown editor resource")
            result = self.native.call({"command": uri[len(RESOURCE):], "arguments": {}})
            return {"contents": [{"uri": uri, "mimeType": "application/json", "text": encode(result).decode()}]}

        name = params.get("name")
        arguments = params.get("arguments", {})
        if not isinstance(name, str) or name not in self.tools:
            invalid("Unknown or ungranted editor tool")
        if not isinstance(arguments, dict):
            invalid("Expected an arguments object")
        try:
            validate(arguments, self.tools[name]["inputSchema"])
        except Fault as error:
            return tool_error("invalid_arguments", error.body["message"])
        if name in (FIND["name"], DESCRIBE["name"]):
            if name == FIND["name"]:
                query = arguments.get("query", "").casefold()
                matches = [c for key, c in sorted(self.details.items()) if query in (key + " " + c["label"]).casefold()]
                items, more = page(matches, arguments.get("cursor"), (self.scope, "search", query))
                result = {"matches": items, **more}
            else:
                target = arguments["name"]
                if target not in self.details:
                    return tool_error("unknown_command", "Command unavailable with these grants")
                result = {**self.details[target], "tool": self.tools[target]}
            return tool_result({**self.snapshot, "result": result})

        command = {"command": name, "arguments": dict(arguments)}
        if self.details[name]["access"] != "read":
            for key in CONTEXT:
                command[key] = command["arguments"].pop(key)
        if cancelled.is_set():
            return {}
        return tool_result(self.native.call(command))


class Server:
    def __init__(self, native):
        self.native = native
        self.legacy = False
        self.pending = {}
        self.lock = threading.Lock()
        self.output = threading.Lock()
        self.work = queue.SimpleQueue()
        self.worker = threading.Thread(target=self.process, daemon=True)
        self.worker.start()

    def send(self, ident, **payload):
        line = encode({"jsonrpc": "2.0", "id": ident, **payload})
        if len(line) > 4 * REPLY:
            line = encode({"jsonrpc": "2.0", "id": ident, "error": {"code": -32603, "message": "Result too large"}})
        with self.output:
            write_all(sys.stdout.buffer, line + b"\n")

    def dispatch(self, method, params, cancelled):
        preview_cancel = None
        if method == "initialize":
            client = params.get("clientInfo")
            if (self.legacy or not isinstance(params.get("protocolVersion"), str)
                    or not isinstance(client, dict)
                    or not all(isinstance(client.get(key), str) for key in ("name", "version"))
                    or not isinstance(params.get("capabilities"), dict)):
                invalid("Expected one initialization with version, client info and capabilities")
            self.legacy = True
            return {"protocolVersion": LEGACY, "capabilities": CAPABILITIES, "serverInfo": INFO}, None
        meta = params.get("_meta", {})
        if not isinstance(meta, dict):
            invalid("Expected metadata object")
        modern = not self.legacy or PREFIX + "protocolVersion" in meta or PREFIX + "clientCapabilities" in meta
        if modern:
            version = meta.get(PREFIX + "protocolVersion")
            if not isinstance(version, str):
                invalid("Expected per-request protocol version")
            if version != MODERN:
                raise Fault(-32022, "Unsupported protocol version", {"requested": version, "supported": [MODERN, LEGACY]})
            if not isinstance(meta.get(PREFIX + "clientCapabilities"), dict):
                invalid("Expected client capabilities")

        if method == "server/discover" and modern:
            result = {"supportedVersions": [MODERN, LEGACY], "capabilities": CAPABILITIES}
        elif method == "ping":
            result = {}
        elif method == "resources/templates/list":
            result = {"resourceTemplates": []}
        elif method in ("tools/list", "tools/call", "resources/list", "resources/read"):
            registry = Registry(self.native, cancelled)
            result = registry.handle(method, params, modern, cancelled) if not cancelled.is_set() else {}
            if method == "tools/call" and result.get("structuredContent", {}).get("ok"):
                preview_cancel = registry.details.get(params["name"], {}).get("previewCancel")
        else:
            raise Fault(-32601, "Method not found")
        if modern:
            result.update(resultType="complete", _meta={PREFIX + "serverInfo": INFO})
        return result, preview_cancel

    def process(self):
        while (item := self.work.get()) is not None:
            ident, method, params, cancelled = item
            preview_cancel = None
            try:
                payload = {}
                if not cancelled.is_set():
                    result, preview_cancel = self.dispatch(method, params, cancelled)
                    payload = {"result": result}
            except Fault as error:
                payload = {"error": error.body}
            except (TypeError, KeyError, ValueError, AttributeError, RecursionError):
                payload = {"error": Fault(-32603, "Invalid editor response").body}
            with self.lock:
                del self.pending[ident]
                deliver = not cancelled.is_set()
            if deliver:
                try:
                    self.send(ident, **payload)
                except BrokenPipeError:
                    return
            elif preview_cancel:
                # The native preview may have succeeded while the client was cancelling.
                # Acknowledge it or cancel that exact revision before processing more work.
                preview = result["structuredContent"]
                try:
                    address = {key: preview[key] for key in ("target", "baseRevision") if key in preview}
                    self.native.call({"command": preview_cancel, "arguments": address,
                                      "requestId": uuid.uuid4().hex, "document": preview["document"],
                                      "revision": preview["revision"]})
                except Fault:
                    pass  # The editor releases the preview when its connection is closed.

    def accept(self, message):
        if not isinstance(message, dict) or message.get("jsonrpc") != "2.0" or not isinstance(message.get("method"), str):
            self.send(None, error=Fault(-32600, "Invalid request").body)
            return
        ident, method = message.get("id"), message["method"]
        params = message.get("params", {})
        if "id" not in message:
            if method == "notifications/cancelled" and isinstance(params, dict):
                key = params.get("requestId")
                with self.lock:
                    if type(key) in (str, int) and key in self.pending:
                        self.pending[key].set()
            return
        if type(ident) not in (int, str):
            self.send(None, error=Fault(-32600, "Invalid request ID").body)
            return
        if not isinstance(params, dict):
            self.send(ident, error=Fault(-32602, "Expected parameter object").body)
            return
        with self.lock:
            if ident in self.pending:
                error = Fault(-32600, "Request ID already in progress")
            elif len(self.pending) >= 32:
                error = Fault(-32603, "Too many pending requests")
            else:
                event = threading.Event()
                self.pending[ident] = event
                self.work.put((ident, method, params, event))
                return
        self.send(ident, error=error.body)

    def run(self):
        stream = sys.stdin.buffer
        try:
            while line := stream.readline(LIMIT + 1):
                if len(line) > LIMIT:
                    while line and not line.endswith(b"\n"):
                        line = stream.readline(LIMIT + 1)
                    self.send(None, error=Fault(-32600, "Request exceeds 64 KiB").body)
                    continue
                try:
                    self.accept(decode(line))
                except (ValueError, RecursionError):
                    self.send(None, error=Fault(-32700, "Parse error").body)
        finally:
            with self.lock:
                for event in self.pending.values():
                    event.set()
            self.work.put(None)
            self.worker.join(.5)
            self.native.close()


if __name__ == "__main__":
    try:
        Server(Native(options())).run()
    except (OSError, subprocess.SubprocessError):
        sys.exit("Cannot communicate with the selected local editor.")
