"""Build an unlinked native extension and consume its published module independently."""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def check(cli, root):
    source = Path(__file__).parent / "fixtures/plugin-delivery"
    producer = root / "producer"
    consumer = root / "consumer"
    shutil.copytree(source, producer)
    project = "Host/Host.nginproj"
    stage = "out/stage"
    filename = "Studio.Bounds.dll" if sys.platform == "win32" else "libStudio.Bounds.so"
    artifact = "plugins/" + filename

    def ngin(directory, *args, error=None):
        result = subprocess.run([cli, *args, "--project", project], cwd=directory,
                                capture_output=True, text=True, timeout=120)
        if error is None:
            assert result.returncode == 0, (args, result.stdout, result.stderr)
        else:
            assert result.returncode != 0 and error in result.stderr, (args, error, result.stdout, result.stderr)
        return result.stdout

    def layout(directory):
        folder = directory / stage
        return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}

    graph = json.loads(ngin(producer, "graph"))
    products = {p["product"]["name"]: p for p in graph["products"].values()}
    assert set(products) == {"Host", "Studio.Bounds"}
    plugin, = products["Host"]["plugins"]
    assert plugin["product"] == "Studio.Bounds" and plugin["export"] == "Bounds"
    assert any(e["kind"] == "PluginProduct" and e["from"] == plugin["identity"] for e in products["Host"]["edges"])
    assert "BOUNDS_LOADED" in ngin(producer, "run", "--output", "out")
    installed = layout(producer)
    assert set(installed) == {artifact, "data/bounds.txt", "data/bounds.cfg", "licenses/NOTICE.txt",
                              "bin/Host.exe" if sys.platform == "win32" else "bin/Host"}
    assert "BOUNDS_LOADED" in ngin(producer, "run", "--no-stage", "--output", "out")
    ngin(producer, "publish", "portable", "--output", "out")

    # A linked library can consume the package on the host's behalf. This
    # exercises the separate stage-plan binder for referenced projects.
    host = producer / project
    original = host.read_text()
    bridge = producer / "Bridge"
    (bridge / "src").mkdir(parents=True)
    (bridge / "src/main.cpp").write_text("int bridge() { return 1; }")
    dependency = '<Uses><Package Name="Extensions" Exact="1.0.0"><Plugin Name="Bounds" /></Package></Uses>'
    (bridge / "Bridge.nginproj").write_text(f'<Library Name="Bridge" Kind="Static">{dependency}</Library>')
    host.write_text('<Executable Name="Host"><Uses><Project Path="../Bridge/Bridge.nginproj" /></Uses></Executable>')
    assert "BOUNDS_LOADED" in ngin(producer, "run", "--output", "nested")
    host.write_text('<Executable Name="Host"><Uses><Project Path="../Bounds/Studio.Bounds.nginproj" /></Uses></Executable>')
    ngin(producer, "graph", error="must produce a Library")
    host.write_text(original)

    # Relocate the published package into a workspace with no producer projects.
    shutil.copytree(producer / "installed", consumer / "sdk")
    shutil.copytree(producer / "Host", consumer / "Host")
    (consumer / "NGIN.ngin").write_text(
        '<Workspace Name="CPS"><Discover><Packages Include="sdk/**/*.nginpkg" /></Discover></Workspace>')
    (consumer / project).write_text(
        '<Executable Name="Host"><Uses><Package Name="Studio.Bounds" Exact="1.0.0">'
        '<Plugin Name="Studio.Bounds" /></Package></Uses></Executable>')
    metadata = consumer / "sdk/share/cps/Studio.Bounds.cps"
    cps = json.loads(metadata.read_text())
    module = cps["components"]["Studio.Bounds"]
    assert module["type"] == "module" and module["location"] == "@prefix@/" + artifact
    cps["components"]["Unused"] = {"type": "module", "location": "@prefix@/plugins/missing.dll"}
    metadata.write_text(json.dumps(cps))
    assert "BOUNDS_LOADED" in ngin(consumer, "run", "--output", "out")
    before = layout(consumer)
    assert before[artifact] == (consumer / "sdk" / artifact).read_bytes()
    assert len(before) == 2  # No rediscovery of producer resources or the unused module.

    binary = consumer / "sdk" / artifact
    binary.write_bytes(before[artifact] + b"changed")
    ngin(consumer, "run", "--no-stage", "--output", "out", error="stale stage layout")
    if sys.platform == "win32":
        binary.write_bytes(before["bin/Host.exe"])
        ngin(consumer, "stage", "--output", "out", error="incompatible Windows DLL")
        mutated = bytearray(before[artifact])
        pe = int.from_bytes(mutated[60:64], "little")
        mutated[pe + 4:pe + 6] = b"\0\0"
        binary.write_bytes(mutated)
        ngin(consumer, "stage", "--output", "out", error="incompatible Windows DLL")
    binary.unlink()
    ngin(consumer, "stage", "--output", "out", error="missing artifact")
    del module["location"]
    metadata.write_text(json.dumps(cps))
    ngin(consumer, "stage", "--output", "out", error="requires a location")
    assert before == layout(consumer)

    # Each invalid edit must preserve the successfully installed layout.
    plugin_project = producer / "Bounds/Studio.Bounds.nginproj"
    manifest = plugin_project.read_text()
    collision = f'<File From="bounds.cfg" To="{artifact}" />'
    plugin_project.write_text(manifest.replace("</Stage>", collision + "</Stage>"))
    ngin(producer, "stage", "--output", "out", error="collision")
    plugin_project.write_text(manifest.replace('Kind="Plugin"', 'Kind="Static"'))
    ngin(producer, "graph", error="Kind=Plugin")
    plugin_project.write_text(manifest.replace("</Library>", dependency + "</Library>"))
    ngin(producer, "graph", error="deployment cycle")
    plugin_project.write_text(manifest)
    other = producer / "Other/Other.nginproj"
    other.parent.mkdir()
    other.write_text(manifest)
    ngin(producer, "graph", error="ambiguous")
    other.unlink()
    plugin_project.unlink()
    ngin(producer, "graph", error="missing from workspace")
    assert installed == layout(producer)


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    if sys.platform == "win32":
        executable = executable.with_suffix(".exe")
    scratch = Path(__file__).resolve().parents[3] / "build"
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="plugin-", dir=scratch) as directory:
        check(executable, Path(directory))
    print("Plugin delivery passed")
