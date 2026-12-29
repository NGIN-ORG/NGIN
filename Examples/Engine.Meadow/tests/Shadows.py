"""Sun coverage and image stability on a staged Windows Meadow player."""
import argparse
import math
from pathlib import Path
import re
import statistics
import subprocess
import tempfile

GAME = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
FLOOR = "--demo sponza --at 2 0 1.52 -85 -38 --gi direct"
TRAIL = "--world reach --shot trail --wind 0"


def require(condition, detail):
    if not condition:
        raise RuntimeError(detail)


def crossings(image):
    """Match the direct-light edge measurement from the pre-M9 journal."""
    def luma(x, y):
        i = (1280 * y + x) * 3
        return sum(a * b for a, b in zip(image[i:i+3], (.2126, .7152, .0722)))

    result = []
    for y in range(360, 720):
        prev = luma(299, y)
        for x in range(300, 600):
            value = luma(x, y)
            if prev < 128 <= value:
                result.append(x - 1 + (128 - prev) / (value - prev))
                break
            prev = value
        else:
            raise RuntimeError(f"No paving shadow at row {y}")
    return result


def distance(a, b):
    return sum(abs(x - y) for x, y in zip(a, b, strict=True)) / len(a)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="NGIN shadows ") as temp:
        path = Path(temp) / "frame.ppm"

        def capture(options, length=1, width=1280, height=720):
            path.unlink(missing_ok=True)
            sequence = ["--sequence", str(length)] if length > 1 else []
            run = subprocess.run([GAME, "--" + args.api, "--validation", "--width", str(width),
                                  "--height", str(height), *options.split(), *sequence, "--capture", path],
                                 capture_output=True, timeout=120, text=True)
            log = run.stdout + run.stderr
            require(run.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                    f"{options}\n{log}")
            data = path.read_bytes()
            header = f"P6\n{width} {height}\n255\n".encode()
            stride = len(header) + 3 * width * height
            require(len(data) == length * stride and
                    all(data.startswith(header, i * stride) for i in range(length)), "Invalid PPM sequence")
            frames = [data[i * stride + len(header):(i+1) * stride] for i in range(length)]
            return frames if length > 1 else frames[0]

        # A fine reference costs 512 MiB. Keep it confined to this still.
        reference = crossings(capture(FLOOR + " --sun-map classic --shadow 8192"))
        for profile in ("classic", "auto", "detail"):
            sample = crossings(capture(FLOOR + " --sun-map " + profile))
            error = sorted(abs(x - y) for x, y in zip(sample, reference, strict=True))
            p95 = error[math.ceil(.95 * len(error)) - 1]
            print(f"{profile} absolute error median {statistics.median(error):.2f}px p95 {p95:.2f}px", flush=True)
            if profile == "classic":
                control = p95
            else:
                require(p95 < 2 and p95 < control / 2, "Close shadow placement regressed")

        raw = FLOOR + " --shadow-view visibility"
        fixed = capture(raw + " --sun-map split")
        require(fixed[::3] == fixed[1::3] == fixed[2::3], "Expected ungraded visibility")
        require(fixed == capture(raw + " --sun-map split --exposure 1 --no-cull"),
                "Culling dropped a blocker or exposure affected raw visibility")
        soft = capture(raw + " --sun-map soft")
        require(soft != fixed and 0 in soft and 255 in soft, "Contact hardening failed")
        levels = capture(TRAIL + " --sun-map detail --shadow-view levels")[::3]
        require(levels.count(255) > 5000 and levels.count(143) > 5000 and
                sum(155 < v < 245 for v in levels) > 500, "Missing detail or overlap")
        print("Visibility, filtering and cascade overlap passed", flush=True)

        def live(flags, n=1):
            return capture(flags, n, 640, 360)

        # Count large per-pixel changes in the crown rather than averaging
        # away a handful of very bright leaf/background swaps across the sky.
        canopy = "--world reach --at -33 96 7 0 -21 --gi surface --wind 0 --cloud 0 --fog 0 --time 0"

        def flicker(flags):
            frames = capture(flags, 48, 960, 540)
            previous = None
            flashes = 0
            for frame in frames[23:]:
                region = b"".join(frame[(y*960+345)*3:(y*960+526)*3] for y in range(170, 405))
                luma = [(77*r + 150*g + 29*b + 128) >> 8 for r, g, b in zip(region[::3], region[1::3], region[2::3])]
                if previous is not None:
                    flashes += sum(abs(a-b) >= 25 for a, b in zip(previous, luma))
                previous = luma
            return flashes

        stable, legacy = flicker(canopy), flicker(canopy + " --legacy-history")
        print(f"Stationary crown flashes, current {stable}, legacy {legacy}", flush=True)
        require(stable < .5 * legacy, "Lost thin-leaf coverage stability")
        edge, extra = live(canopy), live(canopy + " --leaf-aa")
        require(0 < distance(edge, extra) < 4, "Selective foliage samples missing or affecting unrelated shading")
        cut = TRAIL + " --sequence-path cut --turn 60"
        weights = live(cut + " --history-view weight", 12)
        require(not any(weights[0]) and not any(weights[6]), "Reused history across a cut")
        require(sum(weights[5]) > 50 * len(weights[5]) and sum(weights[7]) > 50 * len(weights[7]),
                "No recovery after cut")
        reasons = live(cut + " --history-view rejection", 12)
        require(reasons[0] == reasons[6] and reasons[7] != reasons[6], "Incorrect rejection reasons")
        for aa in ("native", "edge", "morph"):
            image = live(FLOOR + " --aa " + aa)
            if aa == "native":
                native = image
            else:
                require(0 < distance(image, native) < 3, "Spatial filter missing or excessive")
        contact = TRAIL + " --gi direct"
        a, b = live(contact), live(contact + " --contact-trace")
        require(0 < distance(a, b) < 2 and sum(b) < sum(a), "Invalid contact response")

        door = "--demo chapel --shot door --azimuth 10 --elevation 24 --cloud 0.1 --wind 0 --gi direct"
        frames = live(door + " --door 0 --switch-door", 16)
        opened = live(door + " --door 1", 8)
        # Match the reset jitter phase on the newly revealed surface.
        def threshold(frame):
            return b"".join(frame[(y*640+310)*3:(y*640+340)*3] for y in range(310, 340))
        error = [distance(threshold(frames[7+i]), threshold(opened[i-1])) for i in (1, 2, 4, 8)]
        print(f"Threshold residual after 1, 2, 4 and 8 frames {error}", flush=True)
        require(distance(threshold(frames[7]), threshold(opened[0])) > 10 and max(error) < 2,
                "Door failed to change the shadow or left a trail")
        for flags in ("--sun-map bad", "--demo sponza --leaf-aa", "--world reach --sun-map split", "--shadow-view bad",
                      "--demo chapel --aa bad", "--demo sponza --history-view weight",
                      "--world reach --history-view weight --no-temporal", "--demo chapel --switch-door",
                      "--world sector --sequence-path invalid", "--world reach --contact-trace"):
            run = subprocess.run([GAME, *flags.split(), "--frames", "1"], capture_output=True, timeout=30)
            require(run.returncode != 0, f"Accepted invalid options {flags}")
        print(f"Sun and stability checks passed on {args.api}")


if __name__ == "__main__":
    main()
