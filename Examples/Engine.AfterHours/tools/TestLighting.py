"""Windows After Hours optical regression checks. Run after staging Engine.AfterHours."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np


def check(ok, reason):
    if not ok:
        raise AssertionError(reason)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--backend', choices=['d3d12', 'vulkan'], default='d3d12')
    parser.add_argument('--stress', action='store_true')
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    stage = root / 'build/players/Engine.AfterHours/stage'
    exe = stage / 'bin/Engine.AfterHours.exe'
    document = json.loads((stage / 'after-hours.scene.json').read_text())
    width, height = 640, 360
    report = dict(backend=args.backend, width=width, height=height, cases={})

    with tempfile.TemporaryDirectory(prefix='NGIN workshop ') as tmp:
        folder = Path(tmp)
        # Keep the original cart and lamp, remove every other powered source.
        isolated = dict(document, lights=[l for l in document['lights'] if l['id'] == 5])
        (folder / 'isolated.json').write_text(json.dumps(isolated))

        def capture(name, flags, frames=3):
            outfile = folder / (name + '.rgba16f')
            cmd = [exe, '--backend', args.backend, '--validation', '--width', str(width), '--height',
                   str(height), '--linear', outfile, '--frames', str(frames), '--profile', *flags.split()]
            result = subprocess.run(cmd, cwd=folder, capture_output=True, text=True, timeout=120)
            check(result.returncode == 0 and 'validation error' not in result.stderr.lower(),
                  result.stdout + result.stderr)
            frame = np.fromfile(outfile, dtype='<f2').reshape((height, width, 4))
            check(np.isfinite(frame).all() and (frame[:, :, 3] == 1).all(), name)
            rgb = frame[:, :, :3].astype(float)
            check(rgb.min() >= 0, name)
            log = result.stdout.splitlines()
            report['cases'][name] = dict(flags=flags, frames=frames, device=log[0], stats=log[-1],
                                         rgb_mean=rgb.mean(), peak=rgb.max(),
                                         sha256=hashlib.sha256(outfile.read_bytes()).hexdigest())
            print(name, log[-1], 'peak', rgb.max(), flush=True)
            return rgb

        check(not capture('blackout', '--blackout').any(), 'Blackout added radiance')
        lamp = '--scene isolated.json --shot 620'
        check(not capture('closed', lamp).any(), 'Light crossed the closed partition')
        opened = capture('open', lamp + ' --door')
        check(opened.mean() > .001, 'No spill from the open door')
        check(np.mean(abs(opened - capture('moved', lamp + ' --door --lamp 3.25'))) > .001,
              'Moving the inspection light did not change illumination')
        base = capture('cached', '--shot 0')
        check(np.array_equal(base, capture('still', '--shot 0', 9)), 'Static scene changed over time')
        check(np.array_equal(base, capture('noBloom', '--shot 0 --bloom 0')), 'Bloom fed back into HDR')
        sign = capture('signOff', '--shot 0 --off 1')
        check(sign.mean() < base.mean(), 'Neon circuit did not turn off')
        direct = capture('direct', '--shot 0 --gi off')
        reference = capture('reference', '--shot 0 --gi reference')
        check(direct.max() > 0, 'Direct response disappeared with GI disabled')
        if 'ray queries' in report['cases']['cached']['device']:
            check(base.mean() > direct.mean(), 'No indirect light')
            error = np.mean(abs(reference - base))
            report['cached_reference_mae'] = error
            report['direct_reference_mae'] = np.mean(abs(reference - direct))
            check(error < report['direct_reference_mae'], 'Probe estimate made the image less accurate')
        glass = capture('window', '--shot 1100')
        check(np.mean(abs(glass - capture('noGlass', '--shot 1100 --no-glass'))) > .001,
              'Glass did not affect the view')
        if args.stress:
            for n in (32, 128, 512):
                for layout in ('distributed', 'overlap'):
                    flags = f'--stress {n} --gi off --no-reflections --shadows 4'
                    if layout == 'overlap':
                        flags += ' --overlap'
                    name = f'{layout}{n}'
                    image = capture(name, flags)
                    check(image.max() > 0, 'Empty stress scene')
                    if layout == 'overlap':
                        check(f'{n} peak' in report['cases'][name]['stats'], 'Cluster capacity')
                    if n == 32:
                        check(np.array_equal(image, capture(name+'Brute', flags+' --brute')),
                              'Clustered and exhaustive lighting diverged')

    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + '\n')
    print('After Hours checks passed', args.backend)


if __name__ == '__main__':
    main()
