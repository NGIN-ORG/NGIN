"""Windows After Hours optical regression checks. Run after staging Engine.AfterHours."""

import argparse
import hashlib
import json
from pathlib import Path
import re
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
        moved = capture('moved', lamp + ' --door --lamp 3.25')
        software = capture('movedCompute', lamp + ' --door --lamp 3.25 --traversal compute')
        check(np.mean(abs(moved - software)) < 1e-4, 'Compute traversal disagrees on translated cart')
        check(np.mean(abs(opened - moved)) > .001,
              'Moving the inspection light did not change illumination')
        base = capture('cached', '--shot 0')
        check(np.array_equal(base, capture('still', '--shot 0', 9)), 'Static scene changed over time')
        check(np.array_equal(base, capture('noBloom', '--shot 0 --bloom 0')), 'Bloom fed back into HDR')
        sign = capture('signOff', '--shot 0 --off 1')
        check(sign.mean() < base.mean(), 'Neon circuit did not turn off')
        direct = capture('direct', '--shot 0 --gi off')
        reference = capture('reference', '--shot 0 --gi reference')
        check(direct.max() > 0, 'Direct response disappeared with GI disabled')
        check(base.mean() > direct.mean(), 'No indirect light')
        error = np.mean(abs(reference - base))
        report['cached_reference_mae'] = error
        report['direct_reference_mae'] = np.mean(abs(reference - direct))
        check(error < report['direct_reference_mae'], 'Probe estimate made the image less accurate')
        check('15 indirect' in report['cases']['cached']['stats'], 'Missing indirect lights')
        compute = capture('compute', '--shot 0 --traversal compute')
        check('compute traversal' in report['cases']['compute']['device'], 'Compute route ignored')
        report['compute_mae'] = np.mean(abs(compute - base))
        check(report['compute_mae'] < 1e-4, 'Compute traversal differs from automatic')
        reverse = dict(document, lights=document['lights'][::-1])
        (folder / 'reverse.json').write_text(json.dumps(reverse))
        report['order_mae'] = np.mean(abs(capture('reverse', '--scene reverse.json') - base))
        check(report['order_mae'] < 2e-5, 'Light ordering changed the solve')
        limited = capture('budget', '--bounce 1')
        check('1 peak per cell' in report['cases']['budget']['stats'] and
              ', 0 clipped cells' not in report['cases']['budget']['stats'] and
              limited.mean() < base.mean(), 'Indirect cap did not constrain the solve')
        lab = '--lab --gi reference'
        red = capture('red', lab)
        neutral = capture('neutral', lab + ' --neutral-ball')
        matte = capture('matte', lab + ' --no-reflections')
        check(red[254:305, 295:348].mean() > matte[254:305, 295:348].mean(),
              'Polished sphere does not reflect the room')
        single = capture('single', lab + ' --bounces 1')
        check(red.mean() > single.mean(), 'Second pass adds no energy')
        relocated = capture('right', lab + ' --ball 0.52 --traversal compute')
        check(np.mean(abs(red - relocated)) > .002, 'Ball did not move')
        # Fixed floor patch to the left of the ball. Red paint absorbs green and blue.
        def floor(rgb):
            return rgb[324:334, 262:284].mean(axis=(0, 1))
        r, n = floor(red), floor(neutral)
        report['floor'] = dict(red=r.tolist(), neutral=n.tolist(), moved=floor(relocated).tolist())
        check(r.min() > 0 and n.min() > 0 and r[0] / r[1] > n[0] / n[1] + .1,
              'No reflected colour change on the white floor')
        # Keep the camera and ray budget fixed when switching providers.
        # The surface cache follows geometry, including the translated sphere.
        def patches(name):
            count = re.search(r'(\d+) surface patches', report['cases'][name]['stats'])
            return int(count.group(1)) if count else 0
        surface = '--indirect surface'
        booth = capture('surfaceShop', '--shot 0 ' + surface)
        full = capture('fullBatches', surface + ' --surface-batches 4 --surface-slices 1', 4)
        partial = capture('sliced', surface + ' --surface-batches 4 --surface-slices 8', 25)
        check(np.array_equal(full, partial), 'Interleaved diffuse solve changed the final radiance')
        frozen = capture('frozen', surface + ' --surface-batches 1', 4)
        check(np.mean(abs(full - frozen)) > 1e-7, 'Surface GI did not refine')
        check(np.array_equal(frozen, capture('cold', surface, 1)), 'First solve or batch cap drifted')
        sampled = capture('sampled', surface + ' --bounce-sampling reservoir')
        check(np.mean(abs(sampled - booth)) > 1e-7, 'Missing sampled visibility path')
        check(patches('surfaceShop') > 0 and not patches('cached'), 'Incorrect cache allocation')
        check(booth.mean() > direct.mean() and np.mean(abs(booth - base)) > 1e-5,
              'Workshop surface estimate is absent or identical to probes')
        check(not capture('surfaceClosed', lamp + ' ' + surface).any(), 'Surface cache crossed a closed shutter')
        patch_lab = lab + ' ' + surface
        patch_red = capture('surfaceRed', patch_lab)
        patch_neutral = capture('surfaceNeutral', patch_lab + ' --neutral-ball')
        p, q = floor(patch_red), floor(patch_neutral)
        report['surface_floor'] = dict(red=p.tolist(), neutral=q.tolist())
        check(p.min() > 0 and q.min() > 0 and p[0] / p[1] > q[0] / q[1] + .1,
              'Surface cache lost coloured bounce on the floor')
        check(patch_red.mean() > capture('surfaceOne', patch_lab + ' --bounces 1').mean(),
              'Second surface pass added no light')
        capture('surfaceCoarse', patch_lab + ' --patch-size 0.16')
        check(patches('surfaceRed') > patches('surfaceCoarse') > 0, 'Surface density setting ignored')
        slide = '--lab --indirect surface --ball 0.52 --no-reflections'
        shifted = capture('surfaceRight', slide)
        fallback = capture('surfaceCompute', slide + ' --traversal compute')
        report['surface_compute_mae'] = np.mean(abs(shifted - fallback))
        check(report['surface_compute_mae'] < 1e-4, 'Translated surface disagrees between tracers')
        unlit = capture('directOnly', '--lab --indirect off --ball 0.52 --no-reflections')
        state = report['cases']['directOnly']
        check('rays off' in state['device'] and not patches('directOnly') and
              '0 probe updates' in state['stats'] and 0 < unlit.mean() < shifted.mean(),
              'Direct-only configuration did work for a disabled feature or lost direct light')
        # Reproduce the lamp-side view without letting fog veil a black material.
        view = json.loads((stage / 'after-hours.scene.json').read_text())
        view['landscape']['camera'][0].update(x=1.07, y=1.41, z=2.61, yaw=-1.506, pitch=-.139, fov=.81)
        (folder / 'inspection.json').write_text(json.dumps(view))
        inspection = capture('bin', '--scene inspection.json --no-fog')
        panel = inspection[186:228, 350:377].mean(axis=(0, 1))
        report['bin'] = panel.tolist()
        check(panel[0] > panel[1] > panel[2] > .0001, 'Bin lost warm light on the unlit face')
        glass = capture('window', '--shot 1100')
        check(np.mean(abs(glass - capture('noGlass', '--shot 1100 --no-glass'))) > .001,
              'Glass did not affect the view')
        if args.stress:
            large = '--stress 512 --no-reflections --gi off --shadow-budget 512 --shadow-size 1024'
            for policy, lit, side in (('coverage', 512, 88), ('resolution', 4, 1024)):
                capture(policy, large + ' --shadow-policy ' + policy)
                stats = report['cases'][policy]['stats']
                check(f'| {lit} shadowed, {512-lit} unshadowed, {lit*6} faces, 0 redrawn,' in stats,
                      'Stationary point-light cache or residency changed')
                atlas = re.search(r'(\d+) atlas bytes, (\d+) cube size', stats)
                check(atlas and int(atlas[1]) <= 96*1024*1024 and int(atlas[2]) == side,
                      'Point-light atlas violated its allocation policy')
            capture('indirect512', '--stress 512 --overlap --no-reflections --shadows 0 --bounces 1')
            check('512 peak per cell, 0 clipped cells' in report['cases']['indirect512']['stats'],
                  'Indirect light capacity')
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
