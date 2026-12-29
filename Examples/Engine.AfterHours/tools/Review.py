"""Collect verified, staged Windows products without duplicating textures in the review ZIP."""

from pathlib import Path
import json
import shutil
import zipfile


root = Path(__file__).resolve().parents[3]
players = root / 'build/players'
out = root / 'build/m892'
out.mkdir(parents=True, exist_ok=True)
review = out / 'Review'
archive = out / 'NGIN-M8.9.2-Windows-x64.zip'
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
# A second document preserves the exact reported camera without changing the tour.
inspection = json.loads((review / 'after-hours.scene.json').read_text())
inspection['landscape']['camera'][0].update(x=1.07, y=1.41, z=2.61, yaw=-1.506, pitch=-.139, fov=.81)
(review / 'inspection.scene.json').write_text(json.dumps(inspection, indent=2) + '\n')
(review / 'START HERE.txt').write_text("""NGIN   /   After Hours   /   M8.9.2   /   Windows x64

Extract everything to a writable folder. The default backend is Direct3D 12.
The player picks compute traversal when inline ray queries are unavailable.
The first two launchers use 150% resolution. Use F4 to compare AA modes.

1   Workshop       Fly with WASD, Q/E and right mouse. Shift moves faster.
2   Guided tour    Watch the shutter, inspection cart and emergency circuit.
3   Bench          Four samples per pixel on the radio and test equipment.
4   Rain           Look left in the glass. Press 1 to switch the sign off.
5   Shutter        O opens or closes it. L moves the inspection cart.
6   Emergency      M restores the mains. B toggles full blackout.
7   Editor         Edit lights and grade. Ctrl+S writes the kit scene.
8   Vulkan tour    Alternate backend for the same guided tour.
9   Colour lab     L moves the red sphere. Space switches the point light.
10  Neutral lab    Same setup with neutral paint. Compare floor colour.
11  Compute tour   Force compute tracing, even on a ray-query GPU.
12  Lamp and bin   Separate camera document at normal exposure.
13  Shadow detail  Look for grid lines and steps. L moves the neutral ball.
14  Control        Same view with fixed 512 shadows and linear probe weights.

R resets the player. T starts or pauses the camera. F3 cycles diagnostics.
1 sign, 2 work lights, 3 emergency, 4 inspection, 5 street and window.
Tab selects a light. Shift+Tab selects the previous one. Space toggles it.
The editor and workshop share after-hours.scene.json in this folder.
The lab and inspection views use separate documents.
The player does not require an internet connection or Python.
""", encoding='ascii')

closeup = '--lab --shot 600 --neutral-ball --gi reference --aa quality'
for name, arguments in {
    '1 - Workshop': '--aa quality',
    '2 - Guided tour': '--showcase --aa quality',
    '3 - Bench': '--shot 455 --supersample',
    '4 - Rain': '--shot 1100',
    '5 - Shutter': '--shot 785 --door',
    '6 - Emergency': '--emergency',
    '7 - Editor': None,
    '8 - Vulkan tour': '--backend vulkan --showcase --aa quality',
    '9 - Colour lab': '--lab --gi reference --aa quality',
    '10 - Neutral lab': '--lab --gi reference --neutral-ball --aa quality',
    '11 - Compute tour': '--showcase --traversal compute --aa quality',
    '12 - Lamp and bin': '--scene inspection.scene.json --aa quality',
    '13 - Shadow detail': closeup,
    '14 - Control': closeup + ' --fixed-shadows --shadow-size 512 --linear-probes',
}.items():
    size = '--width 1024 --height 768 ' if arguments and '--lab' in arguments else '--width 1600 --height 900 '
    if arguments and arguments.startswith(closeup):
        size = '--width 1284 --height 843 '
    run = (r'"%~dp0bin\Engine.AfterHours.exe" ' + size + arguments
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
                 'after-hours.scene.json', 'bleed.scene.json', 'inspection.scene.json', 'content.ngap',
                 'NOTICE.txt', 'agx.rgba16f', 'aces2.rgba16f', '13 - Shadow detail.cmd', '14 - Control.cmd']:
        z.getinfo(name)
    corrupt = z.testzip()
    if corrupt:
        raise ValueError(corrupt)
    print(archive, len(z.namelist()), 'files', archive.stat().st_size, 'bytes')
