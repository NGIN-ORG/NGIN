"""Exercise the staged Windows player on one hardware API. Run from the repo root."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    args = parser.parse_args()
    game = Path("build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe").resolve(strict=True)
    with tempfile.TemporaryDirectory() as temp:
        out = Path(temp) / "view.ppm"

        def run(*options, error=None):
            out.unlink(missing_ok=True)
            result = subprocess.run([game, "--" + args.api, "--validation", "--width", "640",
                                     "--height", "360", "--capture", out, *options],
                                    text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
            if error:
                if not result.returncode or error not in result.stdout or out.exists():
                    raise RuntimeError(f"Expected {error} for {options}, got {result.stdout}")
                return
            print(" ".join(options), result.stdout, sep="\n", flush=True)
            if result.returncode or not out.is_file():
                raise RuntimeError(f"Render failed for {options}")
            image = out.read_bytes()
            if not image.startswith(b"P6") or len(image) < 640 * 360 * 3:
                raise RuntimeError("Incomplete capture")
            return image, result.stdout

        for flag, value in [("--quality", "3"), ("--cloud", "nan"), ("--wetness", "-1"),
                            ("--wind", "6"), ("--progress", "1.1"), ("--elevation", "89")]:
            run(flag, value, error="Invalid numeric option")
        run("--shadows", "stale", error="Choose live, cached or proxy")
        run("--shot", "river", "--film", "1", error="Use --film FPS")
        first = run("--shot", "flight")[0]
        film = run("--shot", "flight", "--film", "1")[0]
        if len(film) != 18 * len(first) or not film.startswith(first) or film.endswith(first):
            raise RuntimeError("Flight capture lost a frame or changed its starting pose")

        # Each --verify draws the original, an exact repeat, a subpixel offset
        # and a later frame. The first three have the same wind clock.
        def ridge(mode, wind, expected):
            image, log = run("--shot", "ridge", "--verify", "--shadows", mode, "--wind", wind)
            if f"Sun shadow updates | near 4, distant {expected}\n" not in log:
                raise RuntimeError(f"Unexpected shadow updates for {mode}, wind {wind}")
            return image

        cached = ridge("cached", "1", 2)
        if cached != ridge("live", "1", 4) or cached != ridge("cached", "0", 1):
            raise RuntimeError("First-frame shadow results disagree at time zero")
        if cached == ridge("proxy", "1", 4):
            raise RuntimeError("Proxy shadows had no effect")
        still = ("--shot", "meadow", "--wind", "0")
        if run(*still)[0] != run(*still, "--time", "16")[0]:
            raise RuntimeError("The meadow moved while wind was frozen")
        for shot, changes in [
            ("ravine", [("--cloud", ".96"), ("--time", "16"), ("--quality", "2"),
                        ("--elevation", "9", "--azimuth", "167"), ("--wetness", "1")]),
            ("river", [("--no-reflections",), ("--fog", "0"), ("--quality", "0")]),
        ]:
            base = run("--shot", shot)[0]
            for change in changes:
                if base == run("--shot", shot, *change)[0]:
                    raise RuntimeError(f"No response to {change} in {shot}")
        # Leave the index order unchanged for the reference. Only skip
        # submitting region ranges after a conservative visibility test.
        for options in [
            ("--shot", "flight", "--progress", ".76", "--time", "13.68", "--verify",
             "--wind", "2", "--elevation", "7"),
            ("--shot", "flight", "--progress", ".53", "--time", "9.54", "--shadows", "proxy"),
            ("--shot", "river", "--quality", "2", "--elevation", "12", "--shadow", "256"),
            ("--shot", "shade", "--azimuth", "-66", "--shadows", "live"),
        ]:
            culled, log = run(*options)
            full, reference = run(*options, "--no-cull")
            def triangles(output):
                line = next(s for s in output.splitlines() if s.startswith("Scene triangles submitted"))
                return int(line.split("|")[1])
            if culled != full or not 0 < triangles(log) < triangles(reference):
                raise RuntimeError(f"Region culling changed the image or saved no triangles for {options}")
    print(f"River Tarn weather and shadow checks passed on {args.api}")


if __name__ == "__main__":
    main()
