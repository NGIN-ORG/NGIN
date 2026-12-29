"""Measure moving edges against the same path rendered at 2x on both axes."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--backend', choices=['d3d12', 'vulkan'], default='d3d12')
    parser.add_argument('--report', type=Path)
    parser.add_argument('--keep', type=Path, help='Save the P6 frame sequences in this directory')
    args = parser.parse_args()
    exe = Path(__file__).resolve().parents[3] / 'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
    count, width, height, tick = 24, 960, 540, 350
    header = f'P6\n{width} {height}\n255\n'.encode()
    report = dict(backend=args.backend, width=width, height=height, tick=tick, count=count, cases={})

    with tempfile.TemporaryDirectory() as tmp:
        folder = args.keep or Path(tmp)
        folder.mkdir(parents=True, exist_ok=True)

        def capture(mode):
            path = folder / f'motion-{mode}.ppm'
            cmd = [exe, '--backend', args.backend, '--validation', '--width', str(width), '--height', str(height),
                   '--aa', mode, '--tour', '--shot', str(tick), '--frames', str(count), '--capture', path, '--sequence']
            run = subprocess.run(cmd, text=True, capture_output=True, timeout=180)
            if run.returncode or 'validation error' in run.stderr.lower():
                raise RuntimeError(run.stdout + run.stderr)
            data = path.read_bytes()
            rows = np.frombuffer(data, dtype='u1').reshape(count, len(header) + height * width * 3)
            if any(bytes(row[:len(header)]) != header for row in rows):
                raise ValueError('Malformed P6 stream')
            if len({hashlib.sha256(row).digest() for row in rows}) != count:
                raise ValueError('Duplicate camera frames')
            report['cases'][mode] = dict(sha256=hashlib.sha256(data).hexdigest(), device=run.stdout.splitlines()[0])
            rgb = rows[:, len(header):].reshape(count, height, width, 3)
            return rgb.astype(np.float32) @ np.array([.2126, .7152, .0722], dtype='f')

        ref = capture('ssaa')
        edge = np.zeros_like(ref, dtype=bool)
        edge[:, :, 1:] |= abs(np.diff(ref, axis=2)) > 12
        edge[:, 1:] |= abs(np.diff(ref, axis=1)) > 12
        report['edge_fraction'] = float(edge.mean())
        if not edge.any():
            raise ValueError('No contrast edges')
        for mode in ('off', 'spatial', 'quality'):
            diff = capture(mode) - ref
            # Difference of frame changes. This discounts actual camera motion
            # shared with the reference, without reprojecting disocclusions.
            change = np.diff(diff, axis=0)
            report['cases'][mode].update(
                mae=float(abs(diff).mean()), edge_mae=float(abs(diff[edge]).mean()),
                edge_rms=float(np.mean(diff[edge]**2)**.5), change_mae=float(abs(change).mean()),
                change_rms=float(np.mean(change**2)**.5))
            print(mode, report['cases'][mode], flush=True)

    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + '\n')
    for key in ('edge_rms', 'change_rms'):
        for mode in ('spatial', 'quality'):
            if not report['cases'][mode][key] < report['cases']['off'][key]:
                raise AssertionError(f'{mode} failed to improve {key}')


if __name__ == '__main__':
    main()
