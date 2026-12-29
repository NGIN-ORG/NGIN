"""Check the shared local-light pass on a staged Windows Meadow player."""
import argparse
from array import array
import math
from pathlib import Path
import re
import subprocess
import tempfile

PLAYER = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
W, H = 512, 288
STATS = re.compile(r"Clustered local \| (\d+) lights, (\d+) shadowed, (\d+) faces, (\d+) atlas bytes, (\d+) redrawn")


def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--player", type=Path, default=PLAYER)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="NGIN clustered ") as folder:
        ppm, pfm = (Path(folder) / name for name in ("frame.ppm", "linear.pfm"))

        def capture(camera, expected, flags="", frames=1):
            ppm.unlink(missing_ok=True)
            pfm.unlink(missing_ok=True)
            path = ["--sequence", str(frames)] if frames > 1 else ["--capture-hdr", pfm]
            local = "clustered" if expected else "off"
            command = [args.player, "--" + args.api, "--validation", "--width", str(W), "--height", str(H),
                       "--indirect", "off", "--local", local, *camera.split(), *flags.split(), *path, "--capture", ppm]
            run = subprocess.run(command, capture_output=True, timeout=120, text=True)
            log = run.stdout + run.stderr
            require(run.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                    f"{camera} {flags}\n{log}")
            match = STATS.search(log)
            measured = tuple(map(int, match.groups())) if match else None
            require(measured == expected, f"{camera} {flags} expected {expected}\n{log}")
            data = ppm.read_bytes()
            header = f"P6\n{W} {H}\n255\n".encode()
            step = len(header) + 3 * W * H
            require(len(data) == step * frames and all(data.startswith(header, i * step) for i in range(frames)),
                    "Incomplete display capture")
            if frames > 1:
                return [data[i * step + len(header):(i + 1) * step] for i in range(frames)]
            linear = pfm.read_bytes()
            prefix = f"PF\n{W} {H}\n-1.0\n".encode()
            require(linear.startswith(prefix), "Unexpected linear capture")
            rgb = array("f", linear[len(prefix):])
            require(len(rgb) == 3 * W * H and all(map(math.isfinite, rgb)) and max(rgb) > 0, "Invalid HDR light")
            return rgb

        none = (0, 0, 0, 0, 0)
        full = (4, 4, 24, 96 << 20, 24)
        no_sources = "--demo sponza --shot arcade"
        require(capture(no_sources, none) == capture(no_sources, None), "The empty grid changed daylight")
        globes = "--demo sponza --shot emission"
        # Keep visible globes on in all three runs. Only the local illumination
        # and the use of blockers should change.
        off = capture(globes, None)
        unshadowed = capture(globes, (4, 0, 0, 4, 0), "--shadow-budget 0")
        shadowed = capture(globes, full)
        require(sum(off) < sum(shadowed) < sum(unshadowed), "Missing local light or caster occlusion")
        require(capture(globes, full, "--fixed-shadows") != shadowed, "Soft shadows had no effect")
        require(capture(globes, full, "--shadow-size 2048") == shadowed, "Atlas limit changed the chosen tier")
        capture(globes, (4, 1, 6, 12 << 20, 6), "--shadow-budget 1 --shadow-size 512")
        capture(globes, (4, 4, 24, 96 << 20, 0), "--turn 12", frames=3)
        switched = capture(globes, none, "--switch-emission", frames=4)
        require(switched[0] == switched[1] and switched[2] == switched[3] and sum(switched[0]) > sum(switched[2]),
                "Emission switch or stationary reuse failed")
        doors = capture("--demo chapel --shot door --door 0", full, "--switch-door", frames=2)
        require(doors[0] != doors[1], "Moving the doors did not invalidate the scene")
        print(f"Clustered lighting, shadow budgets, filter, frame reuse and relighting passed on {args.api}")


if __name__ == "__main__":
    main()
