"""Exercise native authoring, selection, locking, linking and packaging through ngin."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


def check(cli, root):
    def write(relative, content):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")

    def ngin(*args, expect=0, diagnostic=None):
        result = subprocess.run([cli, *args, "--project", "App/App.nginproj"],
                                cwd=root, capture_output=True, text=True, timeout=120)
        if result.returncode != expect:
            raise AssertionError(f"{args}: exit {result.returncode}\n{result.stdout}\n{result.stderr}")
        if diagnostic and not all(part in result.stderr for part in ([diagnostic] if isinstance(diagnostic, str) else diagnostic)):
            raise AssertionError(f"{args}: expected {diagnostic} in {result.stderr}")
        return result.stdout

    write("NGIN.ngin", """<Workspace Name="Consumer">
      <Discover><Packages Include="Tools/Lint.nginpkg" /><Packages Include="Abi/Abi.nginpkg" /><Packages Include="releases/**/*.nginpkg" /></Discover>
      <Targets><Target Name="foreign" OS="linux" Architecture="arm64"><Alias Name="cross" /></Target></Targets>
      <Trust><AllowActions From="Lint" Reason="Fixture analyzer" /></Trust>
    </Workspace>""")
    write("Tools/Lint.nginpkg", """<Package xmlns:cmake="urn:ngin:adapter:cmake" Name="Lint" Version="1.0.0">
      <Tool Name="Driver" /><Analyzer Name="Check" Tool="Driver"><Inputs><Source Include="src/**/*.cpp" /></Inputs></Analyzer>
      <Generator Name="Generate" Tool="Driver"><Outputs><Source Path="generated.cpp" /></Outputs></Generator>
      <Adapters><cmake:AddSubdirectory Source="."><cmake:Target Export="Driver" Name="check_driver" /></cmake:AddSubdirectory></Adapters>
    </Package>""")
    write("Abi/Abi.nginpkg", """<Package xmlns:cmake="urn:ngin:adapter:cmake" Name="Abi" Version="1.0.0">
      <Options><Boolean Name="Shared" Default="false" Artifact="true" /></Options>
      <Library Name="Core" Default="true" />
      <Adapters><cmake:AddSubdirectory Source="."><cmake:Target Export="Core" Name="AbiCore" /></cmake:AddSubdirectory></Adapters>
    </Package>""")
    write("Abi/CMakeLists.txt", "add_library(AbiCore INTERFACE)\n")
    write("Tools/CMakeLists.txt", "add_executable(check_driver driver.cpp)\n")
    write("Tools/driver.cpp", '#include <cstdio>\nint main() { std::puts("ANALYZED"); }\n')
    write("Base/Base.nginproj", """<Library Name="Base" Kind="Static">
      <Build><IncludeDirectory Path="include" Visibility="Public" /></Build></Library>""")
    write("Base/include/base.hpp", "int base();\n")
    write("Base/src/base.cpp", "int base() { return 20; }\n")
    for name in ("Left", "Right"):
        write(f"{name}/{name}.nginproj", f"""<Library Name="{name}" Kind="Static">
          <Uses><Project Path="../Base/Base.nginproj" Visibility="Public" /></Uses></Library>""")
        write(f"{name}/src/lib.cpp", f'#include <base.hpp>\nint {name}() {{ return base() + 1; }}\n')
    manifest = """<Executable Name="App" Version="1.0.0">
      <When Configuration="Debug"><Uses><Project Path="../Right/Right.nginproj" /></Uses></When>
      <Build><Source Include="src/main.cpp" /></Build>
      <Tooling><Analyze Using="Lint/Check" /></Tooling>
      <Run><Environment Name="MODE" Value="first" /></Run>
      <Benchmark Name="sample" Repetitions="3" WarmupSeconds="0" />
      <Benchmark Name="warm" Repetitions="2" WarmupSeconds="1"><Argument>slow</Argument></Benchmark>
      <Stage><File From="config.txt" To="data/config.txt" /></Stage>
      <Publish><Archive Name="portable" Format="zip" Output="dist/app.zip" /></Publish>
    </Executable>"""
    write("App/App.nginproj", manifest)
    write("App/src/main.cpp", '#include <base.hpp>\n#include <cstdio>\n#include <chrono>\n#include <thread>\nint Left(); int Right();\n'
          'int main(int argc, char**) { if (argc == 2) std::this_thread::sleep_for(std::chrono::milliseconds(1100)); '
          'std::puts("CONSUMER_RAN"); return Left() + Right() != 42; }\n')
    write("App/src/unused.cpp", "#error explicit source list was ignored\n")
    write("App/config.txt", "consumer-config\n")

    ngin("add", "project-reference", "../Left/Left.nginproj")
    ngin("validate")
    ngin("validate", "--layout", "custom", expect=1)
    effective = json.loads(ngin("inspect", "--effective", "--platform", "cross"))
    assert effective["selection"]["target"] == "foreign"
    ngin("inspect", "--effective", "--platform", "typo", expect=1)
    app_path = root / "App/App.nginproj"
    authored = app_path.read_text(encoding="utf-8")
    libraries = [root / f"{name}/{name}.nginproj" for name in ("Left", "Right")]
    original_libraries = [path.read_bytes() for path in libraries]
    for version in ("1.6.0", "1.9.0", "2.2.0"):
        abi = (root / "Abi/Abi.nginpkg").read_text(encoding="utf-8")
        write(f"releases/{version}/Abi.nginpkg", abi.replace('Version="1.0.0"', f'Version="{version}"'))
        write(f"releases/{version}/CMakeLists.txt", "add_library(AbiCore INTERFACE)\n"
              f"target_compile_definitions(AbiCore INTERFACE ABI_MINOR={version.split('.')[1]})\n")

    def require_abi(index, lower, upper):
        content = original_libraries[index].decode("utf-8")
        requirement = f'<Package Name="Abi"><Version AtLeast="{lower}" Before="{upper}" /></Package>'
        write(libraries[index], content.replace("</Uses>", requirement + "</Uses>"))

    require_abi(0, "1.5.0", "2.0.0")
    require_abi(1, "1.6.0", "3.0.0")
    original_sources = {}
    for manifest in libraries:
        source = manifest.parent / "src/lib.cpp"
        original_sources[source] = source.read_bytes()
        write(source, "static_assert(ABI_MINOR == 9);\n" + source.read_text(encoding="utf-8"))
    subprocess.run([cli, "package", "lock", "--project", libraries[1], "--output", root / "right.lock"],
                                 cwd=root, check=True, capture_output=True, timeout=120)
    right_lock = json.loads((root / "right.lock").read_text(encoding="utf-8"))
    assert [p["version"] for p in right_lock["packages"] if p["name"] == "Abi"] == ["2.2.0"]
    lock = root / "joint.lock"
    ngin("package", "lock", "--output", lock)
    packages = json.loads(lock.read_text(encoding="utf-8"))["packages"]
    assert [p["version"] for p in packages if p["name"] == "Abi"] == ["1.9.0"]
    ngin("build", "--lock", lock)
    require_abi(1, "2.0.0", "3.0.0")
    ngin("build", "--lock", lock, expect=1, diagnostic=("NGIN2002", "Abi", "Left.nginproj", "Right.nginproj", "< 2.0.0", ">= 2.0.0"))
    require_abi(0, "1.0.0", "1.9.0")
    require_abi(1, "1.7.0", "3.0.0")
    ngin("graph", expect=1, diagnostic=("no compatible release", "Abi", "Left.nginproj", "Right.nginproj"))
    for source, content in original_sources.items():
        source.write_bytes(content)
    for path, content in zip(libraries, original_libraries):
        path.write_bytes(content)
    write("releases/duplicate/Abi.nginpkg", (root / "Abi/Abi.nginpkg").read_text(encoding="utf-8"))
    ngin("graph", expect=1, diagnostic="duplicate discovered Package 'Abi@1.0.0'")
    (root / "releases/duplicate/Abi.nginpkg").unlink()
    for path, value in zip(libraries, ("true", "false")):
        content = path.read_text(encoding="utf-8")
        write(path, content.replace("</Uses>", f'<Package Name="Abi"><Option Name="Shared" Value="{value}" /></Package></Uses>'))
    ngin("graph", expect=1, diagnostic="NGIN4010")
    for path, content in zip(libraries, original_libraries):
        path.write_bytes(content)
    write("App/Changed.nginproj", authored.replace('Value="first"', 'Value="second"'))
    assert "run" in ngin("diff", "--against", "App/Changed.nginproj", expect=2)
    write("App/App.nginproj", authored.replace("../Right/Right.nginproj", "../Missing/Missing.nginproj"))
    ngin("graph", expect=1)
    with_generator = authored.replace("</Executable>", '<Generate Using="Lint/Generate" Version="1.0.0" /></Executable>')
    write("App/App.nginproj", with_generator)
    ngin("graph")
    write("App/App.nginproj", with_generator.replace('Using="Lint/Generate" Version="1.0.0"',
                                                      'Using="Lint/Generate" Version="99.0.0"'))
    ngin("graph", expect=1)
    write("App/App.nginproj", authored)
    ngin("package", "add", "Lint", "--exact", "1.0.0")
    ngin("package", "update", "Lint", "--export", "Tool:Driver")
    assert 'Exact="1.0.0"' in app_path.read_text(encoding="utf-8")
    rejected = json.loads(ngin("editor", "plan", "--intent", "ChangePackageRequirement",
                               "--package", "Lint", "--exact", "invalid"))
    assert rejected["state"] == "rejected" and not rejected["textEdits"]
    ngin("package", "update", "Lint", "--at-least", "1.0.0", "--before", "2.0.0")
    ngin("package", "update", "Lint", "--option", "Trace=true")
    updated = app_path.read_text(encoding="utf-8")
    assert 'Before="2.0.0"' in updated and 'Name="Driver"' in updated
    original = app_path.read_bytes()
    ngin("package", "update", "Lint", "--exact", "invalid", expect=1)
    assert app_path.read_bytes() == original
    ngin("package", "remove", "Lint")
    ngin("package", "lock")
    ngin("package", "verify-lock")
    ngin("build")
    assert "CONSUMER_RAN" in ngin("run")
    assert "ANALYZED" in ngin("analyze")
    tool = root / "Tools/Lint.nginpkg"
    original_tool = tool.read_bytes()
    tool.write_bytes(original_tool.replace(b'Version="1.0.0"', b'Version="2.0.0"'))
    ngin("analyze", expect=1)
    ngin("package", "verify-lock", expect=1)
    tool.write_bytes(original_tool)
    assert ngin("benchmark", "sample").count("CONSUMER_RAN") == 3
    assert ngin("benchmark", "warm").count("CONSUMER_RAN") == 3
    ngin("publish", "portable")
    with zipfile.ZipFile(root / "dist/app.zip") as archive:
        assert archive.read("app/data/config.txt").decode().splitlines() == ["consumer-config"]
        assert any(name in ("app/bin/App", "app/bin/App.exe") for name in archive.namelist()), archive.namelist()
        assert any(name.endswith("share/cps/App.cps") for name in archive.namelist())


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    if sys.platform == "win32":
        executable = executable.with_suffix(".exe")
    scratch = Path(__file__).resolve().parents[3] / "build"
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="consumer-", dir=scratch) as directory:
        check(executable, Path(directory))
    print("Consumer workflow passed")
