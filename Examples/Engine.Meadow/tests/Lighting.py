"""Focused Windows checks for the staged M8.6 player on a ray-query device."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
GAME = ROOT / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
HEADER = b"P6\n640 360\n255\n"


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def difference(a, b):
    return sum(abs(x - y) for x, y in zip(a, b, strict=True)) / len(a)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="NGIN illumination ") as folder:
        path = Path(folder) / "frame.ppm"

        def capture(options):
            path.unlink(missing_ok=True)
            result = subprocess.run([GAME, "--" + args.api, "--validation", "--width", "640", "--height", "360",
                                     *options.split(), "--capture", path], capture_output=True, timeout=90, text=True)
            log = result.stdout + result.stderr
            require(result.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-|vkAllocateDescriptorSets", log, re.I),
                    f"{options}\n{log}")
            image = path.read_bytes()
            require(image.startswith(HEADER) and len(image) == len(HEADER) + 640 * 360 * 3, "Incomplete image")
            return image[len(HEADER):]

        # Each pair uses the same exposure, clock and camera. Comparing against
        # a per-pixel control also catches an accidental return to ambient fill.
        for pose in ("--demo sponza --shot arcade", "--demo chapel", "--world reach --shot trail"):
            reference = capture(pose + " --gi reference")
            ambient = capture(pose + " --gi ambient")
            surface = capture(pose + " --gi surface --tracer hardware --verify")
            old, new = difference(ambient, reference), difference(surface, reference)
            print(f"{pose} mean absolute RGB error, ambient {old:.3f}, cache {new:.3f}", flush=True)
            require(new < old, f"Surface lighting did not improve on ambient for {pose}")

        pose = "--demo sponza --rays 8 --bounces 1"
        software = capture(pose + " --tracer compute")
        hardware = capture(pose + " --tracer hardware")
        error = difference(software, hardware)
        print(f"Two traversal methods, mean absolute RGB difference {error:.3f}", flush=True)
        require(error < 1, "Ray traversal mismatch")
        require(difference(hardware, capture("--demo sponza --rays 8 --bounces 2")) > .5,
                "No secondary bounce response")

        dark = capture("--demo chapel --lamps 0 --emission 0")
        glow = capture("--demo chapel --lamps 0")
        lit = capture("--demo chapel")
        require(sum(dark) < sum(glow) < sum(lit), "Lost emission or local lights")
        # Sample only the floor inside the threshold. Neither door leaf lies in this patch.
        def floor_light(image):
            return sum(sum(image[(640*y + 310)*3:(640*y + 340)*3]) for y in range(310, 340))

        pose = "--demo chapel --shot door --azimuth 10 --elevation 24 --cloud 0.1 --door "
        require(floor_light(capture(pose + "1")) > floor_light(capture(pose + "0")) * 1.5,
                "Opening the doors should illuminate the aisle")
        # Stills bypass the landscape's extra motion attachment. Exercise
        # both live chapel pipelines with temporal reconstruction enabled.
        for mode in ("ambient", "surface"):
            result = subprocess.run([GAME, "--" + args.api, "--validation", "--width", "640", "--height", "360",
                                     "--demo", "chapel", "--gi", mode, "--frames", "4"],
                                    capture_output=True, timeout=90, text=True)
            log = result.stdout + result.stderr
            require(result.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I), log)
        for options in ("--demo chapel --door 2", "--demo sponza --door 1", "--gi surface",
                        "--demo sponza --patches 25000", "--world sector --bounces 0"):
            result = subprocess.run([GAME, *options.split(), "--frames", "1"], capture_output=True, timeout=30)
            require(result.returncode != 0, f"Accepted invalid options {options}")
    print(f"Lighting checks passed on {args.api}")


if __name__ == "__main__":
    main()
