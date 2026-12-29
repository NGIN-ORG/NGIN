"""Collect verified, staged Windows products without duplicating textures in the review ZIP."""

from pathlib import Path
import shutil
import zipfile


root = Path(__file__).resolve().parents[3]
players = root / 'build/players'
out = root / 'build/m89'
review = out / 'Review'
archive = out / 'NGIN-M8.9-Windows-x64.zip'
if review.exists() or archive.exists():
    raise FileExistsError('Archive the existing review folder and zip before making another kit')
player = players / 'Engine.AfterHours/stage'
preview = players / 'AfterHours.Preview/stage'
editor = root / 'build/editor/app/stage'
for product in (player, preview):
    if len(list((product / 'assets').glob('*.ahm'))) != 42:
        raise FileNotFoundError('Run the complete asset cook and stage both projects')
    for folder in ('assets', 'signs'):
        for file in (player / folder).glob('*.ahm'):
            if file.read_bytes() != (preview / folder / file.name).read_bytes():
                raise ValueError(f'Preview asset differs from the player: {file.name}')

shutil.copytree(player, review)
shutil.copytree(preview / 'plugins', review / 'plugins')
for folder in ('bin', 'fonts', 'licenses'):
    shutil.copytree(editor / folder, review / folder, dirs_exist_ok=True)
shutil.copyfile(Path(__file__).parents[1] / 'README.md', review / 'Readme.md')
(review / 'START HERE.txt').write_text("""NGIN   /   After Hours   /   M8.9   /   Windows x64

Extract everything to a writable folder. Use a GPU with inline ray queries
for the full lighting path. The default launcher uses Direct3D 12.

1   Workshop       Fly with WASD, Q/E and right mouse. Shift moves faster.
2   Guided tour    Watch the shutter, inspection cart and emergency circuit.
3   Bench          Four samples per pixel on the radio and test equipment.
4   Rain           Look left in the glass. Press 1 to switch the sign off.
5   Shutter        O opens or closes it. L moves the inspection cart.
6   Emergency      M restores the mains. B toggles full blackout.
7   Editor         Edit lights and grade. Ctrl+S writes the kit scene.
8   Vulkan tour    Alternate backend for the same guided tour.

R resets the player. T starts or pauses the camera. F3 cycles diagnostics.
1 sign, 2 work lights, 3 emergency, 4 inspection, 5 street and window.
Tab selects a light. Shift+Tab selects the previous one. Space toggles it.
Use the scene in this folder for edits. Launch again to see saved changes.
The player does not require an internet connection or Python.
""", encoding='ascii')

for name, arguments in {
    '1 - Workshop': '',
    '2 - Guided tour': '--showcase',
    '3 - Bench': '--shot 455 --supersample',
    '4 - Rain': '--shot 1100',
    '5 - Shutter': '--shot 785 --door',
    '6 - Emergency': '--emergency',
    '7 - Editor': None,
    '8 - Vulkan tour': '--backend vulkan --showcase',
}.items():
    run = (r'"%~dp0bin\Engine.AfterHours.exe" --width 1600 --height 900 ' + arguments
           if arguments is not None else
           r'"%~dp0bin\NGIN.Editor.exe" --d3d12 --scene "%~dp0after-hours.scene.json" --pack "%~dp0content.ngap" '
           r'--preview-library "%~dp0plugins\AfterHours.Preview.dll" --lights-panel')
    with (review / (name + '.cmd')).open('w', encoding='ascii', newline='\r\n') as cmd:
        cmd.write('@echo off\nsetlocal\ncd /d "%~dp0"\n' + run.rstrip() + '\nif errorlevel 1 pause\n')

with zipfile.ZipFile(archive, 'x', zipfile.ZIP_DEFLATED, compresslevel=2) as z:
    for file in sorted(review.rglob('*')):
        if file.is_file():
            z.write(file, file.relative_to(review))
with zipfile.ZipFile(archive) as z:
    for name in ['bin/Engine.AfterHours.exe', 'bin/NGIN.Editor.exe', 'plugins/AfterHours.Preview.dll',
                 'after-hours.scene.json', 'content.ngap', 'NOTICE.txt', 'agx.rgba16f', 'aces2.rgba16f']:
        z.getinfo(name)
    corrupt = z.testzip()
    if corrupt:
        raise ValueError(corrupt)
    print(archive, len(z.namelist()), 'files', archive.stat().st_size, 'bytes')
