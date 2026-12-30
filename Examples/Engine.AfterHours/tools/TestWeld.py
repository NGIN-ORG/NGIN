"""Verify the optional vice overlay, shared lighting and four-second loop with the staged Windows player."""

import argparse
import math
from pathlib import Path
import struct
import subprocess
import tempfile


def check(ok, reason):
    if not ok:
        raise AssertionError(reason)


def main():
    root = Path(__file__).resolve().parents[3]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--backend', choices=['d3d12', 'vulkan'], default='d3d12')
    parser.add_argument('--programs', type=Path, default=root / 'build/m10/programs')
    args = parser.parse_args()
    exe = root / 'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
    programs = args.programs.resolve()
    width, height = 640, 360
    base = [exe, '--backend', args.backend, '--validation', '--bench', '--width', str(width),
            '--height', str(height), '--shot', '237']
    with tempfile.TemporaryDirectory(prefix='NGIN weld ') as tmp:
        folder = Path(tmp)

        def run(*options):
            result = subprocess.run([*base, *options], cwd=folder, capture_output=True, text=True, timeout=150)
            check(result.returncode == 0 and 'validation error' not in result.stderr.lower(),
                  result.stdout + result.stderr)
            return result.stdout

        def linear(*options):
            path = folder / 'linear.rgba16f'
            run('--linear', path, *options)
            pixels = path.read_bytes()
            check(len(pixels) == height * width * 8, 'Wrong linear dimensions')
            check(all(math.isfinite(x) for (x,) in struct.iter_unpack('<e', pixels)), 'Non-finite HDR result')
            return pixels

        # Both views have the same camera and rig. Circuit 2 disables the welder.
        control = linear('--off', '2')
        off = linear('--off', '2', '--effects', programs)
        check(control == off, 'An unpowered rig still affected HDR')
        bench = linear()
        on = linear('--effects', programs)
        blue = struct.Struct('<4xe2x')
        count = sum(x > y + .1 for (x,), (y,) in zip(blue.iter_unpack(on), blue.iter_unpack(bench)))
        check(count > 400, 'No blue light in HDR')

        # One call spans both the last tick of this clip and the next clip's first tick.
        path = folder / 'frames.ppm'
        result = run('--effects', programs, '--frames', '6', '--sequence', '--capture', path)
        check(' 1 probe updates' in result, 'The same steady arc invalidated the lighting cache')
        header = f'P6\n{width} {height}\n255\n'.encode('ascii')
        footage = path.read_bytes()
        stride = len(header) + 3 * width * height
        check(len(footage) == stride * 6, 'Wrong sequence length')
        masks = []
        for start in range(0, len(footage), stride):
            check(footage.startswith(header, start), 'Invalid frame boundary')
            frame = footage[start+len(header):start+stride]
            region = (3 * (y * width + x) for y in range(225) for x in range(175, 435))
            masks.append({i for i in region if frame[i] > 170 and frame[i] - frame[i+2] > 90})
        active = [len(mask) for mask in masks]
        motion = [len(a ^ b) for a, b in zip(masks, masks[1:])]
        check(min(active) > 25 and min(active) > max(active) * .30, 'Missing sparks at clip rollover')
        check(min(motion) > 10, 'Stalled sparks')
        print(f'{args.backend} tick 237 through 242, warm pixels {active}, changes {motion}')


if __name__ == '__main__':
    main()
