"""Assemble the M8.10 Windows review from staged products. Run from a clean output directory."""
import argparse
import filecmp
import hashlib
from pathlib import Path
import shutil
import zipfile


root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--out", type=Path, default=root / "build/m810")
out = parser.parse_args().out.resolve()
players = root / "build/players"
editor = root / "build/editor/app/stage"
review = out / "Review"
archive = out / "NGIN-M8.10-Windows-x64.zip"
if review.exists() or archive.exists():
    raise FileExistsError("Keep existing edits safe. Choose an empty --out directory.")

products = {"Valley": "Meadow", "Workshop": "AfterHours"}
for folder, product in products.items():
    player = players / f"Engine.{product}/stage"
    module = players / f"{product}.Preview/stage"
    for filename in (player / f"bin/Engine.{product}.exe", player / "content.ngap",
                     module / f"plugins/{product}.Preview.dll", editor / "bin/NGIN.Editor.exe",
                     player / "NOTICE.txt", player / "LICENSE"):
        if not filename.is_file():
            raise FileNotFoundError(filename)
    # The plugin loads from its parent's parent. Share the player copy only
    # after checking the preview has been staged against the very same assets.
    for source in module.rglob("*"):
        relative = source.relative_to(module)
        if source.is_file() and relative.parts[0] != "plugins":
            if not filecmp.cmp(source, player / relative, shallow=False):
                raise ValueError(f"{product} preview content differs at {relative}")
if len(list((players / "Engine.AfterHours/stage/assets").glob("*.ahm"))) != 42:
    raise ValueError("Incomplete workshop cook")
for file in ("sponza.bin", "chapel.bin", "sponza.scene.json", "chapel.scene.json", "basin.scene.json"):
    if not (players / "Engine.Meadow/stage" / file).is_file():
        raise FileNotFoundError(file)

for folder, product in products.items():
    target = review / folder
    shutil.copytree(players / f"Engine.{product}/stage", target)
    shutil.copytree(players / f"{product}.Preview/stage/plugins", target / "plugins")
    for item in ("bin", "fonts", "licenses"):
        shutil.copytree(editor / item, target / item, dirs_exist_ok=True)


def launch(name, folder, arguments, scene=None):
    if scene:
        executable = "NGIN.Editor"
        arguments += (f' --scene "{scene}.scene.json" --pack content.ngap --lights-panel'
                      f' --preview-library "%~dp0{folder}\\plugins\\{products[folder]}.Preview.dll"')
    else:
        executable = "Engine." + products[folder]
        arguments += " --width 1600 --height 900"
    with (review / (name + ".cmd")).open("w", encoding="ascii", newline="\r\n") as cmd:
        cmd.write(f'@echo off\nsetlocal\ncd /d "%~dp0{folder}" || exit /b 1\n'
                  f'"bin\\{executable}.exe" {arguments} %*\n'
                  'set "result=%errorlevel%"\nif not "%result%"=="0" if "%~1"=="" pause\nexit /b %result%\n')


gallery = "--d3d12 --demo sponza --shot emission --tone agx --local clustered --aa quality"
launch("01 - Sponza surface", "Valley", gallery + " --indirect surface")
launch("02 - Sponza probes", "Valley", gallery + " --indirect probes")
launch("03 - Sponza editor", "Valley", "--d3d12", "sponza")
launch("04 - Sponza saved lights", "Valley", "--d3d12 --scene sponza.scene.json --aa quality")
launch("05 - Sponza arcade", "Valley", "--d3d12 --demo sponza --shot arcade --tone agx --aa quality")
launch("06 - Chapel", "Valley", "--d3d12 --scene chapel.scene.json --aa quality")
launch("07 - Chapel editor", "Valley", "--d3d12", "chapel")
launch("08 - Alder Basin", "Valley", "--d3d12 --world reach --scene basin.scene.json --shot trail --indirect probes --aa spatial")
launch("09 - Basin editor", "Valley", "--d3d12", "basin")
launch("10 - After Hours probes", "Workshop", "--backend d3d12 --switch-gi --indirect probes --aa quality")
launch("11 - After Hours surface", "Workshop", "--backend d3d12 --switch-gi --indirect surface --aa quality")
launch("12 - Workshop editor", "Workshop", "--d3d12", "after-hours")
lab = "--backend d3d12 --switch-gi --lab --shot 600 --neutral-ball --gi reference --aa quality"
launch("13 - Lab probes", "Workshop", lab + " --indirect probes")
launch("14 - Lab surface", "Workshop", lab + " --indirect surface")
launch("15 - Sponza Vulkan", "Valley", gallery.replace("--d3d12", "--vulkan") + " --indirect probes")
launch("16 - Workshop compute", "Workshop", "--backend d3d12 --traversal compute --indirect probes --aa spatial")
launch("17 - Workshop raster", "Workshop", "--backend d3d12 --indirect off --no-reflections --aa spatial")

(review / "START HERE.txt").write_text("""NGIN   /   M8.10   /   Windows x64

Extract everything to a writable folder. Start with 01 and press P to
switch the indirect lighting in place. Press I for lighting views, L for
the coloured globes. Use WASD to move. 02 starts on probes and 15 uses
Vulkan. 05 starts in the dim arcade with the lamps off.

03 opens a separate authored Sponza scene. Try Surface, Probes and Direct
in the Lights inspector. Compare Spatial AA with 150% or 200%. Change a
light, save and open 04 to play that document. 01 and 02 stay repeatable.
Use 07 then 06 for the chapel, 09 then 08 for the landscape, and 12 then
10 or 11 for the workshop. The editors save into this extracted copy.
GI and AA are temporary preview settings. Light edits persist.

Compare 10 and 11 at the same camera. Press P in either to change GI.
The workshop loads about 1.5 GiB of assets. Give it a few seconds on startup.
13 and 14 show the same sphere shadow with different indirect lighting.
16 forces software traversal on the GPU. 17 skips both diffuse GI and
reflections. Each folder includes notices and licenses for its content.
""", encoding="ascii")
with zipfile.ZipFile(archive, "x", zipfile.ZIP_DEFLATED, compresslevel=2) as bundle:
    for file in sorted(review.rglob("*")):
        if file.is_file():
            bundle.write(file, file.relative_to(review))
with zipfile.ZipFile(archive) as bundle:
    corrupt = bundle.testzip()
    if corrupt:
        raise ValueError(corrupt)
    print(archive, len(bundle.namelist()), "files", archive.stat().st_size, "bytes")
with archive.open("rb") as stream:
    print("SHA256", hashlib.file_digest(stream, "sha256").hexdigest())
