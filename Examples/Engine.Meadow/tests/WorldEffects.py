"""Exercise the optional Rowan Mere scene layer on a staged Windows player."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile


root = Path(__file__).resolve().parents[3]
scene = root / "Examples/Engine.Meadow/content/kit/mere.scene.json"
game = root / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
effects = root / "build/m10/programs"
frame_size = 640 * 360 * 3


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=["d3d12", "vulkan"])
    parser.add_argument("--validation", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / "capture.ppm"

        def capture(flags, enabled=True):
            cmd = [game, "--" + args.api, "--world", "sector", "--scene", scene,
                   "--width", "640", "--height", "360", "--capture", path, *flags.split()]
            if enabled:
                cmd.extend(["--effects", effects])
            if args.validation:
                cmd.append("--validation")
            result = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, text=True, timeout=180)
            match = re.search(r"World effects .*? (\d+) samples", result.stdout)
            assert bool(match) == enabled, result.stdout
            data = path.read_bytes()
            assert data.startswith(b"P6\n640 360\n255\n"), data[:24]
            return data[-frame_size:], int(match[1]) if match else 0

        # The player's verify route repeats a settled render before advancing the scene.
        off, _ = capture("--time .92", enabled=False)
        active, samples = capture("--time .92 --verify")
        changed = sum(abs(a - b) > 6 for a, b in zip(off, active))
        assert samples and changed > 500, (samples, changed)

        # Cross the zero tile boundary, look away and turn back as a seed cohort ends.
        # The last view must have the same living draw count as a direct seek.
        pose = "--at -2.5 -2 1.55 0 0"
        _, direct = capture(pose + " --time 4.2")
        _, travelled = capture(pose + " --sequence 9 --time 3.8 --advance .4 --slide 6 --turn 180 --sequence-path reverse")
        assert direct and direct == travelled, (direct, travelled)
        print(f"{args.api} changed channels {changed}, post-crossing samples {travelled}")


if __name__ == "__main__":
    main()
