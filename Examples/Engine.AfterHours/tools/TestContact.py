"""After Hours contact-shadow and probe continuity checks at the reported camera."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import tempfile

import numpy as np


W, H = 856, 562
TICK = 600


def check(ok, reason):
    if not ok:
        raise AssertionError(reason)


def reference(scene):
    # Project the unobstructed lower arc of the main sphere's shadow onto
    # the floor. Camera rays follow the same vertical FOV as the player.
    camera = next(k for k in scene['landscape']['camera'] if k['tick'] == TICK)
    cp, sp = math.cos(camera['pitch']), math.sin(camera['pitch'])
    cy, sy = math.cos(camera['yaw']), math.sin(camera['yaw'])
    y, x = np.mgrid[382:H, 94:825]
    focal = H * .5 / math.tan(.5 * camera['fov'])
    u = (x + .5 - W * .5) / focal
    v = (H * .5 - y - .5) / focal
    t = camera['y'] / (-sp - v * cp)
    floor_x = camera['x'] + t * (cp * sy + u * cy - v * sp * sy)
    floor_z = camera['z'] + t * (-cp * cy + u * sy + v * sp * cy)
    floor = np.stack((floor_x, np.zeros_like(t), floor_z), axis=-1)
    source = scene['lights'][0]
    light = source['position'] - floor
    sphere = [-.52, .62, .48] - floor
    dl = np.linalg.norm(light, axis=-1)
    ds = np.linalg.norm(sphere, axis=-1)
    angle = np.arccos(np.clip(np.sum(light * sphere, axis=-1) / (dl * ds), -1, 1))
    # Approximate the silhouette by its tangent across the much smaller
    # light disc. The circular segment gives the visible fraction of the disc.
    distance = (angle - np.arcsin(.62 / ds)) / np.arcsin(source['radius'] / dl)
    strip = abs(distance) < 2
    q = np.clip(distance[strip], -1, 1)
    visible = .5 + (np.arcsin(q) + q * np.sqrt(1 - q * q)) / np.pi
    return (y[strip], x[strip]), visible


def continuity(rgb):
    # A quiet patch under the sphere, clear of the silhouette and penumbra.
    # Measure abrupt changes of gradient and preserve a separate energy check.
    p = rgb[382:491, 328:669] @ np.array([.2126, .7152, .0722])
    laplace = p[2:, 1:-1] + p[:-2, 1:-1] + p[1:-1, 2:] + p[1:-1, :-2] - 4 * p[1:-1, 1:-1]
    return dict(mean=p.mean(), p995=np.percentile(abs(laplace), 99.5), rms=np.sqrt(np.mean(laplace**2)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--backend', choices=['d3d12', 'vulkan'], default='d3d12')
    parser.add_argument('--report', type=Path)
    parser.add_argument('--keep', type=Path, help='Save the linear and display captures in this directory')
    parser.add_argument('--player', type=Path, default=Path(__file__).resolve().parents[3] /
                        'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe')
    args = parser.parse_args()
    player = args.player.resolve()
    scene = json.loads((player.parents[1] / 'bleed.scene.json').read_text())
    strip, ref = reference(scene)
    check(len(ref) > 10000, 'Expected a well sampled shadow boundary')
    common = f'--lab --neutral-ball --shot {TICK} --aa quality --gi reference --width {W} --height {H}'
    report = dict(backend=args.backend, common=common, edge_pixels=len(ref), cases={}, edge_mae={})
    with tempfile.TemporaryDirectory(prefix='NGIN contact ') as tmp:
        folder = args.keep or Path(tmp)
        folder.mkdir(parents=True, exist_ok=True)

        def capture(name, flags=''):
            linear = folder / (name + '.bin')
            cmd = [player, '--backend', args.backend, '--validation', *common.split(), *flags.split(),
                   '--frames', '3', '--linear', linear, '--capture', folder / (name + '.ppm')]
            run = subprocess.run(cmd, text=True, capture_output=True, timeout=120)
            check(run.returncode == 0 and 'validation error' not in run.stderr.lower(), run.stdout + run.stderr)
            frame = np.fromfile(linear, dtype='<f2').reshape((H, W, 4))
            check(np.isfinite(frame).all() and (frame[:, :, 3] == 1).all(), name)
            log = run.stdout.splitlines()
            report['cases'][name] = dict(flags=flags, device=log[0], stats=log[-1],
                                         sha256=hashlib.sha256(linear.read_bytes()).hexdigest())
            return frame[:, :, :3].astype(float)

        direct = '--gi off --no-reflections '
        lit = capture('lit', direct + '--shadows 0')[strip][:, 0]
        check(lit.min() > .1, 'Shadow control is obstructed')
        for mode in ('fixed', 'soft'):
            for size in (512, 1024, 2048):
                name = mode + str(size)
                flags = direct + f'--shadow-size {size}' + (' --fixed-shadows' if mode == 'fixed' else '')
                visibility = capture(name, flags)[strip][:, 0] / lit
                check(f'{size} cube size' in report['cases'][name]['stats'], 'Shadow size ignored')
                report['edge_mae'][name] = np.mean(abs(visibility - ref))
        errors = report['edge_mae']
        check(errors['soft1024'] < .5 * errors['fixed512'] and errors['soft1024'] < .03,
              'Shadow deviates from the light disc')

        smooth = capture('smooth')
        linear = capture('linear', '--linear-probes')
        report['smooth'] = s = continuity(smooth)
        report['linear'] = l = continuity(linear)
        check(s['p995'] < l['p995'] * .5 and .85 < s['mean'] / l['mean'] < 1.15,
              'Grid bands remain or the contact patch lost its shading')
        compute = capture('compute', '--traversal compute')
        report['compute_mae'] = np.mean(abs(smooth - compute))
        check(report['compute_mae'] < 1e-4, 'Compute traversal changed the close-up')
        large = capture('gloss', '--reflection-size 256')
        check(np.mean(abs(large[40:230, 820:] - smooth[40:230, 820:])) > .0001, 'Reflection size ignored')

    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + '\n')
    print('Contact checks passed', args.backend, errors, s, l)


if __name__ == '__main__':
    main()
