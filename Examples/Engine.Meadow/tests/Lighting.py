"""Focused Windows checks for the staged M8.6 player on a ray-query device."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
GAME = ROOT / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"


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

        def capture(options, frames=1, width=640, height=360):
            path.unlink(missing_ok=True)
            sequence = ["--sequence", str(frames)] if frames > 1 else []
            result = subprocess.run([GAME, "--" + args.api, "--validation", "--width", str(width), "--height", str(height),
                                     *options.split(), *sequence, "--capture", path], capture_output=True, timeout=90, text=True)
            log = result.stdout + result.stderr
            require(result.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-|vkAllocateDescriptorSets", log, re.I),
                    f"{options}\n{log}")
            image = path.read_bytes()
            header = f"P6\n{width} {height}\n255\n".encode()
            stride = len(header) + width * height * 3
            require(len(image) == frames * stride, "Incomplete frame sequence")
            require(all(image.startswith(header, i * stride) for i in range(frames)), "Missing PPM header")
            if frames == 1:
                return image[len(header):]
            return [image[i * stride + len(header):(i + 1) * stride] for i in range(frames)]

        # A grazing floor previously alternated between lit and ambient rows.
        hall = capture("--demo sponza --at -10 3.9 1.53 80 -2 --rays 4")
        rows = [sum(hall[(640*y + 371)*3:(640*y + 389)*3])/54 for y in range(193, 205)]
        require(sum(abs(a-b) for a, b in zip(rows, rows[1:])) / 11 < 3, f"Striped arcade floor {rows}")

        # Compare live frames after warm-up, without resetting random seeds
        # or asking the higher-sample still path to render the same input.
        sequence = capture("--demo sponza --shot arcade", frames=48)
        change = sum(difference(a[::13], b[::13]) for a, b in zip(sequence[31:], sequence[32:])) / 16
        print(f"Live arcade mean frame delta {change:.3f}", flush=True)
        require(change < .55, "Unstable surface lighting at a fixed camera")
        # A patch can look stable after a long hold but flash on reveal.
        # The default hardware budget should improve the very first frame.
        target = capture("--demo sponza --shot arcade --gi reference")
        fixed = capture("--demo sponza --shot arcade --rays 4", frames=2)
        cold, control = difference(sequence[0], target), difference(fixed[0], target)
        print(f"Cold arcade error, adaptive {cold:.3f}, fixed {control:.3f}", flush=True)
        require(cold < .9 * control, "Extra paths failed to improve newly visible receivers")
        trail = capture("--world reach --shot trail --gi surface", frames=24)
        change = sum(difference(a[::13], b[::13]) for a, b in zip(trail[15:], trail[16:])) / 8
        print(f"Live trail mean frame delta {change:.3f}", flush=True)
        require(change < 2.2, "Unstable coverage along sky and canopy edges")
        # A fork inside an opaque crown used to get exactly zero
        # indirect light, even with 128 rays and no reconstruction.
        fork = "--world reach --wind 0 --cloud 0 --fog 0 --time 0 --at -72 88 10 75 -9"

        def bark(mode):
            image = capture(f"{fork} --gi {mode}", width=960, height=540)
            sample = b"".join(image[(y*960+387)*3:(y*960+392)*3] for y in range(311, 337))
            return sum(sample) / len(sample)

        direct, ambient, lit, target = map(bark, ("direct", "ambient", "surface", "reference"))
        print(f"Shaded bark RGB mean, direct {direct:.2f}, ambient {ambient:.2f}, "
              f"surface {lit:.2f}, reference {target:.2f}", flush=True)
        require(direct + 6 < lit < ambient and abs(lit - target) < 4, "Lost indirect light or excessive fill in crown")
        # A cold frame must be independent of uninitialised cache storage.
        # Subsequent hits use the separate diffuse continuation table.
        no_reuse = capture("--demo sponza --shot arcade --bounce-cache off", frames=8)
        require(sequence[0] == no_reuse[0], "Cold paths borrowed secondary irradiance")
        reuse_delta = difference(sequence[7], no_reuse[7])
        require(0 < reuse_delta < 2, f"Unexpected secondary reuse delta {reuse_delta:.3f}")
        grid = capture("--demo sponza --shot arcade --gather grid", frames=2)
        require(grid[0] != sequence[0], "Neighbor search control did not change the gather")
        moved = capture("--demo sponza --shot arcade --slide 0.6", frames=6)
        require(difference(moved[0], moved[-1]) > 5, "Lateral capture did not move")
        # End a continuous turn and a sun sweep on matching per-pixel controls.
        # A filter that holds on to the old illumination fails these checks.
        for start, end, budget in (
                ("--at -10 3.9 1.53 80 -2 --turn -65", "--at -10 3.9 1.53 15 -2", 3.0),
                ("--shot arcade --sun-sweep 24", "--shot arcade --azimuth 102", 5.0)):
            clip = capture("--demo sponza " + start, frames=48)
            goal = capture("--demo sponza --gi reference " + end)
            error = difference(clip[-1], goal)
            print(f"{start} final RGB error {error:.3f}", flush=True)
            require(error < budget and error < difference(clip[0], goal) / 2, "Unresponsive lighting history")

        # Both regions are masonry outside the luminous meshes.
        def channel(image, x, y, c):
            return sum(sum(image[(640*j+x-7)*3+c:(640*j+x+7)*3+c:3]) for j in range(y-7, y+7)) / 196

        emit = "--demo sponza --shot emission --lamps 0"
        lit, off = capture(emit), capture(emit + " --emission 0")
        switched = capture(emit + " --switch-emission", frames=16)
        clean = capture(emit + " --emission 0", frames=8)
        require(switched[8:] == clean, "A light switch retained pre-switch illumination")
        lanterns = capture("--demo chapel --switch-emission", frames=16)
        unlit = capture("--demo chapel --lamps 0 --emission 0", frames=8)
        require(lanterns[8:] == unlit, "Chapel retained pre-switch lighting or reconstruction history")
        for x, y, c in ((177, 174, 0), (420, 189, 2)):
            require(channel(lit, x, y, c) > max(channel(off, x, y, c), channel(lit, x, y, 2-c)) + 40,
                    "Lost colored emission on the arcade")

        # A narrow strip under the curtain formerly disappeared into the
        # patch average. Measure the extra red on the strip and either side.
        pose = "--demo sponza --shot shadows"
        shadow = capture(pose, frames=48)
        dark = capture(pose + " --emission 0", frames=48)

        def red_gain(y):
            begin = (640*y + 334)*3
            return sum(sum(a[begin:begin+30:3]) - sum(b[begin:begin+30:3])
                       for a, b in zip(shadow[32:], dark[32:])) / 160

        gain = red_gain(231)
        require(gain > 5 and gain > max(red_gain(225), red_gain(236)) + 3,
                f"Lost definition at the curtain, red gain {gain:.3f}")
        for region, x, y, w, h, limit in (("floor", 250, 250, 210, 90, .04), ("pillar", 85, 115, 57, 195, .012)):
            samples = [b"".join(frame[(640*i+x)*3:(640*i+x+w)*3:9] for i in range(y, y+h, 2))
                       for frame in shadow[32:]]
            change = sum(difference(a, b) for a, b in zip(samples, samples[1:])) / 15
            print(f"Shadows {region} mean red delta {change:.4f}", flush=True)
            require(change < limit, "Unstable dim " + region)

        # Explicit limits should win even when the profile appears last.
        limits = " --rays 3 --patches 32768 --bounces 1 --history 1 --gi-resolution half"
        before = capture(pose + limits + " --gi-profile ultra", frames=4)
        after = capture(pose + " --gi-profile performance" + limits, frames=4)
        require(before == after, "Profile changed explicit limits")
        # A partial cell on the right and bottom must never sample an
        # adjacent color plane, including during local illumination.
        quarter = capture(pose + " --gi-profile performance", 4, 641, 361)
        half = capture(pose + " --gi-profile performance --gi-resolution half", 4, 641, 361)
        delta = difference(quarter[-1], half[-1])
        require(0 < delta < 3, f"Unexpected GI resolution delta {delta:.3f}")
        # The local-light pass must remain available without inline queries.
        hardware = capture(pose + " --gi direct --tracer hardware")
        software = capture(pose + " --gi direct --tracer compute")
        require(difference(hardware, software) < .5, "Direct lighting traversal mismatch")
        require(difference(hardware, capture(pose + " --gi direct --emission 0")) > .5,
                "Local emitters missing in direct lighting")

        # An odd final column has no paired sample. Exercise the live
        # high-resolution path, including reconstruction after a switch.
        sparse = capture(pose + " --gi direct --switch-emission", 4, 1921, 1081)
        dense = capture(pose + " --gi direct --local-sampling dense", 2, 1921, 1081)
        local_error = difference(sparse[1][::13], dense[1][::13])
        require(0 < local_error < .5, f"Interleaved direct light error {local_error:.3f}")
        require(difference(sparse[1][::13], sparse[2][::13]) > .5, "Missing local-light switch")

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
                        "--demo sponza --patches 25000", "--world sector --bounces 0",
                        "--demo sponza --slide 1", "--demo sponza --sequence 2", "--demo chapel --turn 90",
                        "--demo sponza --sun-sweep 10", "--demo sponza --switch-emission",
                        "--demo sponza --gather invalid", "--demo chapel --bounce-cache invalid",
                        "--demo sponza --gi-profile invalid", "--demo sponza --history 0",
                        "--demo sponza --history 97", "--demo sponza --adaptive invalid",
                        "--demo sponza --filter invalid", "--demo sponza --guiding invalid",
                        "--demo sponza --patch-detail invalid", "--demo sponza --local-sampling invalid",
                        "--demo sponza --gi-resolution invalid"):
            result = subprocess.run([GAME, *options.split(), "--frames", "1"], capture_output=True, timeout=30)
            require(result.returncode != 0, f"Accepted invalid options {options}")
    print(f"Lighting checks passed on {args.api}")


if __name__ == "__main__":
    main()
