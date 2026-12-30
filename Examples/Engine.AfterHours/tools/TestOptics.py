"""Reproduce the wet-window, suspended lamp, storeroom and sconce reports in linear HDR."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np


def check(condition, reason):
    if not condition:
        raise AssertionError(reason)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--backend', choices=['d3d12', 'vulkan'], default='d3d12')
    parser.add_argument('--captures', type=Path, help='Also keep named PPM frames and camera documents')
    args = parser.parse_args()
    stage = Path(__file__).resolve().parents[3] / 'build/players/Engine.AfterHours/stage'
    source = (stage / 'after-hours.scene.json').read_text()
    if args.captures:
        args.captures.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix='NGIN optics ') as temp:
        def capture(name, pose, ids, flags='', size=(840, 472)):
            doc = json.loads(source)
            doc['landscape']['camera'][0].update(dict(zip(('x', 'y', 'z', 'yaw', 'pitch', 'fov'), pose)))
            if ids:
                doc['lights'] = [light for light in doc['lights'] if light['id'] in ids]
            scene = (args.captures or Path(temp)) / (name + '.json')
            scene.write_text(json.dumps(doc))
            frame = Path(temp) / (name + '.rgba16f')
            w, h = size
            command = [stage / 'bin/Engine.AfterHours.exe', '--backend', args.backend, '--validation',
                       '--scene', scene.resolve(), '--width', str(w), '--height', str(h), '--frames', '2',
                       '--linear', frame, *flags.split()]
            if args.captures:
                command.extend(['--capture', args.captures.resolve() / (name + '.ppm')])
            result = subprocess.run(command, cwd=temp, capture_output=True, text=True, timeout=120)
            log = result.stdout + result.stderr
            check(result.returncode == 0 and 'validation error' not in log.lower() and 'VUID-' not in log, log)
            data = np.fromfile(frame, dtype='<f2').reshape((h, w, 4))
            check(np.isfinite(data).all() and (data[:, :, 3] == 1).all(), name)
            return data[:, :, :3].astype(float)

        # Cyan lettering on the opposite wall. Its virtual image is several
        # metres behind the pane, even when the eye almost touches the glass.
        for i, x in enumerate((2.3, 3.98)):
            pose = (x, 1.52, .06, 1.13, .07, .87)
            pane = capture('sign' + str(i), pose, [1, 2], '--no-fog --gi off')
            y, u = np.where((pane[:, :, 1] > .08) & (pane[:, :, 2] > pane[:, :, 0]))
            check(250 < len(y) < 1400, 'Reflected sign collapsed or expanded with pane distance')
            check(8 < np.ptp(np.percentile(y, [5, 95])) < 27, 'Wrong reflected letter height')
            check(abs(np.median(u) - (423 if i == 0 else 385)) < 14, 'Reflected sign left its projected position')
            print('sign', x, len(y), 'cyan pixels', flush=True)

        # A narrow gap in the facade falls between quarter-resolution
        # samples. Losing its foreground haze paints a black stripe.
        window = capture('window', (3.21, 1.53, .1, 1.48, .01, .83), None)
        strip = window[95:105, 160, 2]
        check(strip.min() > .004 and strip.min() > .7 * strip.mean(), 'Hole in reconstructed haze')

        lamp = (-.11, 1.82, 1.73, -1.19, .125, .88)
        lens = capture('pendant', lamp, [6])
        check(lens[109:143, 512:550].mean() > .5, 'Powered pendant has a dark cover')
        check(not capture('dark', lamp, [6], '--off 2').any(), 'Unpowered pendant emits light')
        # Track the smooth region below the diffuser during four 5 mm camera
        # movements. Suppressing all fog must not satisfy this check.
        beam = np.stack([capture('move' + str(i), (lamp[0] + i*.005, *lamp[1:]), [6],
                                 size=(480, 270))[132:165, 316:349, 0] for i in range(5)])
        change = np.percentile(abs(np.diff(beam, axis=0)), 99)
        print('pendant beam mean and p99 absolute change', beam.mean(), change, flush=True)
        check(beam.mean() > .003 and change < .001, 'Unstable or absent pendant scattering')

        door = (2.42, 1.26, -1.62, 0, -.08, .88)
        check(not capture('closed', door, [5]).any(), 'Scattering crossed the closed shutter')
        inside = capture('open', door, [5], '--door')
        clear = capture('noFog', door, [5], '--door --no-fog')
        mist = (inside - clear)[235:333, 274:485, 2]
        check(mist.mean() > .005, 'Missing inspection beam')
        print('blue scattering', mist.mean(), flush=True)

        wall = (-1.51, 1.77, 1.78, -1.55, -.03, .86)
        only = '--no-fog --no-reflections'
        direct = capture('direct', wall, [7], only + ' --gi off')
        unshadowed = capture('unshadowed', wall, [7], only + ' --gi off --shadows 0')
        check((unshadowed - direct).mean() > .0005, 'Wall light casts no visible shadows')
        check(np.array_equal(direct, capture('directNoAO', wall, [7], only + ' --gi off --no-gtao')),
              'Contact pass attenuated the direct light')
        for mode in ('probes', 'surface'):
            flags = only + ' --indirect ' + mode
            on = capture(mode, wall, [7], flags)
            off = capture(mode + 'NoAO', wall, [7], flags + ' --no-gtao')
            bounce = (on - direct)[395:442, 388:431].mean(axis=(0, 1))
            check(bounce[0] > bounce[1] > bounce[2] > 0, mode + ' lost warm diffuse bounce')
            check((on <= off).all() and np.count_nonzero(on < off) > 500, mode + ' contact correction')
            print(mode, 'bin bounce', bounce, 'peak AO reduction', (off-on).max(), flush=True)


if __name__ == '__main__':
    main()
