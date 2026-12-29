"""Verify indoor contact shadows, display controls and raw GI inspection views."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

GAME = Path(__file__).resolve().parents[3] / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
HEADER = b"P6\n640 360\n255\n"


def require(condition, detail):
    if not condition:
        raise RuntimeError(detail)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    parser.add_argument("--game", type=Path, default=GAME)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="NGIN indoor display ") as temp:
        path = Path(temp) / "frame.ppm"

        def capture(flags):
            path.unlink(missing_ok=True)
            run = subprocess.run([args.game, "--" + args.api, "--validation", "--width", "640", "--height", "360",
                                  "--demo", "sponza", "--shot", "arcade", "--rays", "8",
                                  *flags.split(), "--capture", path], capture_output=True, timeout=120, text=True)
            log = run.stdout + run.stderr
            require(run.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I),
                    f"{flags}\n{log}")
            data = path.read_bytes()
            require(data.startswith(HEADER) and len(data) == len(HEADER) + 640*360*3, "Incomplete capture")
            return data[len(HEADER):]

        # Compare linear-light effects without spatial AA redistributing contrast.
        pose = "--gi surface --aa native"
        baseline = capture(pose)
        require(baseline == capture(pose + " --tone classic --ev 0 --gtao off"), "Unexpected display defaults")
        occluded = capture(pose + " --gtao on")
        delta = [a-b for a, b in zip(baseline, occluded, strict=True)]
        changed = sum(d >= 2 for d in delta)
        require(min(delta) >= 0 and changed > 100, "GTAO added light or failed to resolve contact shading")
        require(delta.count(0) > len(delta) // 2, "GTAO darkened unrelated surfaces")
        print(f"GTAO channels reduced by at least two levels {changed}, largest reduction {max(delta)}")

        interior = capture(pose + " --tone interior")
        lifted = sum(b > a + 2 and a < 55 for a, b in zip(baseline, interior, strict=True))
        require(lifted > 1000, "Missing low-light tone response")
        require(all(a == b for a, b in zip(baseline, interior, strict=True) if a > 190),
                "Interior toe changed bright daylight")
        one = capture(pose + " --exposure 1")
        two = capture(pose + " --ev +1 --exposure 1")
        require(one != two and two == capture(pose + " --exposure 2"), "EV did not multiply the base exposure")
        require(one == capture(pose + " --exposure 2 --ev -1"), "Exposure compensation depends on option order")

        # All diagnostics report ungraded masks. They must survive CLI
        # selection and bypass AA, film response, grain and exposure.
        confidence = capture("--gi confidence")
        require(confidence == capture("--gi confidence --aa native --ev -2 --tone interior"),
                "Display settings affected confidence")
        require(confidence[::3] == confidence[1::3] == confidence[2::3] and max(confidence) > 0,
                "Expected a monochrome confidence map")
        bias = capture("--gi bias")
        require(not any(bias[1::3]) and any(bias[::3]) and any(bias[2::3]), "Expected red/blue bias display")
        missing = capture("--gi missing")
        require(not any(missing[2::3]), "Unexpected blue channel in missing sample mask")
        rejection = capture("--gi rejection")
        require(any(rejection) and rejection not in (confidence, missing, bias), "Missing rejection causes")

        for flags in ("--gtao auto", "--tone bad", "--ev -4.01", "--ev 4.01", "--ev +-2",
                      "--gi-repair bad", "--gi-repair on --gi-resolution quarter",
                      "--gi-repair on --tracer compute", "--gi direct --gi-repair on",
                      "--gi direct --gtao on", "--gi missing --shadow-view visibility"):
            run = subprocess.run([args.game, "--" + args.api, "--demo", "sponza", *flags.split(), "--frames", "1"],
                                 capture_output=True, timeout=30)
            require(run.returncode != 0, f"Accepted invalid options {flags}")
        print(f"Indoor finish and diagnostic checks passed on {args.api}")


if __name__ == "__main__":
    main()
