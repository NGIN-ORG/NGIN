"""Verify local GI replacement in linear HDR on an odd-sized, masked Sponza view."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

import numpy as np

from ProbeRoom import GAME, check


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--traversal", choices=("hardware", "compute"), required=True)
    parser.add_argument("--game", type=Path, default=GAME)
    args = parser.parse_args()
    w, h = 641, 361
    with tempfile.TemporaryDirectory(prefix="NGIN contacts ") as folder:
        hdr, image = Path(folder) / "scene.pfm", Path(folder) / "scene.ppm"

        def run(options, error=None):
            hdr.unlink(missing_ok=True)
            command = [args.game, "--" + args.api, "--demo", "sponza", "--validation", "--aa", "native",
                       "--width", str(w), "--height", str(h), "--shot", "arcade", "--traversal", args.traversal,
                       *options.split(), "--capture-hdr", hdr, "--capture", image]
            proc = subprocess.run(command, capture_output=True, timeout=150, text=True)
            log = proc.stdout + proc.stderr
            if error:
                check(proc.returncode != 0 and error in log, log)
                return
            check(proc.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I), log)
            header = f"PF\n{w} {h}\n-1.0\n".encode()
            data = hdr.read_bytes()
            check(data.startswith(header), "Invalid HDR capture")
            rgb = np.frombuffer(data, dtype="<f4", offset=len(header)).reshape(h, w, 3)
            check(np.isfinite(rgb).all() and rgb.min() >= 0, "Invalid irradiance")
            return rgb

        run("--indirect ddgi --gtao on --contact-detail ssilvb", "single contact policy")
        run("--indirect surface --contact-detail filtered", "Use filtered")
        run("--indirect ddgi --surface-filter stable", "indoor adaptive")
        run("--indirect ddgi --contact-detail invalid", "Choose off")
        base = "--indirect ddgi --gi indirect --contact-detail "
        off, filtered, mask, bounce = [run(base + name) for name in ("off", "filtered", "visibility", "ssilvb")]
        edge = np.zeros((h, w), bool)
        edge[:, (0, -1)] = edge[(0, -1), :] = True
        for option in (filtered, mask, bounce):
            check(np.array_equal(option[edge], off[edge]), "Screen edge should preserve DDGI")
        for option in (filtered, mask):
            check((option <= off).all() and (option < off).any(), "Visibility must only attenuate")
        check((bounce >= mask).all() and (bounce > mask).any(), "Missing or negative colour transfer")
        print(args.api, args.traversal, "covered pixels", np.any(mask < off, axis=2).sum(),
              "sun bounce pixels", np.any(bounce > mask, axis=2).sum(), "peak", (bounce-mask).max(), flush=True)


if __name__ == "__main__":
    main()
