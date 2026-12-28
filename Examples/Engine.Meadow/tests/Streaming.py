"""Verify the staged Alder Basin player on one mesh-shader capable Windows API."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[3]
GAME = ROOT / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"
MIB = 1024 * 1024
HEADER = b"P6\n800 450\n255\n"


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def statistics(log, world, budget, mesh):
    def fields(pattern):
        match = re.search(pattern, log, re.M)
        check(match, f"Missing diagnostics for {pattern}")
        return tuple(map(int, match.groups()))

    width, length, stems, pages, selected, visible, individual, proxies, groups = fields(
        r"^Area (\d+)x(\d+) m, logical stems (\d+) \| resident (\d+), selected (\d+), visible (\d+), "
        r"submitted stems (\d+), proxies (\d+), mesh groups (\d+)$")
    resident, peak, uploaded, batch = fields(
        r"^Streaming bytes (\d+), peak (\d+), upload (\d+), largest batch (\d+)$")
    loads, evictions, denied, pending, jobs, fallback = fields(
        r"^Loads (\d+), evictions (\d+), stale \d+, denied (\d+), pending (\d+), "
        r"peak pending (\d+), parent fallback (\d+),")
    shadows = fields(r"^Sun shadow updates \| near (\d+), distant (\d+)$")
    triangles, = fields(r"^Scene triangles submitted per frame across all views \| (\d+)$")
    check((width, length) == ((1024, 1024) if world == "sector" else (3072, 5120)), "Wrong world size")
    if world == "stress":
        check(stems == 10_000_000, "Synthetic population changed")
    else:
        check(20_000 < stems < 60_000 if world == "sector" else 300_000 < stems < 700_000,
              "Unexpected authored population")
    check(0 < visible <= selected <= pages == loads - evictions, "Invalid page accounting")
    check(0 < proxies <= stems and individual <= stems, "Invalid submitted population")
    check(0 < resident <= peak <= budget * MIB and peak <= uploaded, "Residency exceeds budget")
    check(0 < batch <= 12 * MIB and batch <= uploaded, "Invalid upload batch")
    check(0 < jobs <= 12 and denied == pending == fallback == 0, "Stream failed to settle")
    check(bool(groups) == mesh, "Requested mesh path unavailable or unexpected mesh dispatch")
    check(shadows == (4, 4) and "Identical repeat image" in log, "Missing verification views or shadows")
    surfaces, grass = fields(r"^Surface bytes (\d+), grass triangles (\d+)$")
    check(0 < surfaces <= 164 * MIB and grass <= triangles, "Bad surface or field accounting")
    return stems, selected, visible, triangles, surfaces, grass


def compare(reference, actual, label):
    if reference == actual:
        return
    changed = [i for i in range(0, len(actual), 3) if reference[i:i+3] != actual[i:i+3]]
    peak = max(abs(a - b) for a, b in zip(reference, actual))
    y, x = divmod(changed[0] // 3, 800)
    raise RuntimeError(f"{label} changed {len(changed)} pixels, first at ({x}, {y}), peak channel delta {peak}")


def check_silhouettes(capture):
    # Sample inside each silhouette and a little farther onto the same face.
    # A view-facing normal flip used to turn both rims nearly black.
    def mean_rgb(image, x, y, width, height):
        rows = (3 * (row * 800 + x) for row in range(y, y + height))
        total = sum(sum(image[i:i + 3 * width]) for i in rows)
        return total / (3 * width * height)

    trail, _ = capture("reach", "cluster", "--at", "-88", "92.4", "1.65", "80", "-24")
    ridge, _ = capture("reach", "cluster", "--at", "-1220", "947", "12", "0", "-36")
    stone_edge = mean_rgb(trail, 390, 280, 8, 12)
    stone_face = mean_rgb(trail, 410, 280, 8, 12)
    crest = mean_rgb(ridge, 307, 206, 10, 5)
    slope = mean_rgb(ridge, 307, 217, 10, 5)
    # Keep the actual tree shadow across the sunlit boulder.
    shade = mean_rgb(trail, 464, 295, 8, 12)
    sun = mean_rgb(trail, 433, 295, 8, 12)
    print(f"Stone edge/face {stone_edge:.1f}/{stone_face:.1f}, ridge crest/slope {crest:.1f}/{slope:.1f}, "
          f"tree shadow/sun {shade:.1f}/{sun:.1f}")
    check(stone_edge > 0.5 * stone_face and crest > 0.5 * slope, "Dark rim on stone or terrain")
    check(shade < 0.5 * sun, "Lost the tree shadow across the boulder")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    args = parser.parse_args()
    backend = "D3D12" if args.api == "d3d12" else "Vulkan"
    with tempfile.TemporaryDirectory(prefix="NGIN Basin ") as folder:
        out = Path(folder) / "view.ppm"

        def capture(world, crowns, *flags, budget=768):
            out.unlink(missing_ok=True)
            options = ["--" + args.api, "--validation", "--verify", "--world", world, "--crowns", crowns,
                       "--budget", str(budget), "--width", "800", "--height", "450", *flags]
            result = subprocess.run([GAME, *options, "--capture", out], stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, text=True, timeout=90)
            print(" ".join(options), result.stdout, sep="\n", flush=True)
            check(result.returncode == 0 and out.is_file(), f"Capture failed for {options}")
            check(f" | {backend} | " in result.stdout, "Wrong API")
            check(not re.search(r"validation error|\bERROR:", result.stdout, re.I), "Graphics validation failed")
            image = out.read_bytes()
            check(image.startswith(HEADER) and len(image) == len(HEADER) + 800 * 450 * 3, "Incomplete RGB capture")
            return image[len(HEADER):], statistics(result.stdout, world, budget, "--mesh" in flags)

        check_silhouettes(capture)

        # Compare final RGB, including the live near and distant sun shadows.
        # The reach pose is off the flight path and outside the inner sector.
        for world, mode, camera in [
                ("sector", "cluster", ("--shot", "lookout")),
                ("reach", "impostor", ("--at", "783", "-936", "33", "-127", "-19")),
                ("stress", "voxel", ("--shot", "alpine"))]:
            base, stats = capture(world, mode, *camera)
            mesh, mesh_stats = capture(world, mode, *camera, "--mesh")
            full, full_stats = capture(world, mode, *camera, "--no-cull")
            compare(base, mesh, f"{world} mesh shading")
            compare(base, full, f"{world} page culling")
            check(stats == mesh_stats and stats[:2] == full_stats[:2], "Draw path changed the selected tiles")
            check(stats[2] < full_stats[2] == stats[1] and 0 < stats[3] < full_stats[3],
                  "Page culling did not reduce submissions")

        # Isolate the representation choice. Keep camera, budget, clock and population fixed.
        samples = [capture("sector", mode, "--shot", "alpine", budget=256)
                   for mode in ("cluster", "impostor", "voxel")]
        check(len({stats[0] for _, stats in samples}) == 1, "Proxy mode changed the population")
        check(len({pixels for pixels, _ in samples}) == 3, "Proxy mode had no visible effect")

        # Isolate grass, surface mips and geometry selection independently.
        # At 65 m the old grass shader had already removed every blade.
        for height in ("1.55", "65"):
            pose = ("--at", "0", "16", height, "0", "-47")
            lit, state = capture("reach", "cluster", *pose)
            bare, off = capture("reach", "cluster", *pose, "--grass", "0")
            check(lit != bare and state[5] > 0 == off[5], f"No grass response at {height} m")
            check(state[:3] == off[:3] and state[4] == off[4], "Grass changed other budgets")
            if height == "1.55":
                low, compact = capture("reach", "cluster", *pose, "--textures", "12")
                check(0 < compact[4] <= 12 * MIB < state[4] and low != lit,
                      "Top mip budget had no effect")
                check(state[:4] == compact[:4] and state[5] == compact[5], "Mip cap changed geometry")

        pose = ("--shot", "trail", "--textures", "24", "--grass", "0.8")
        before, a = capture("sector", "cluster", *pose, "--profile", "ultra")
        after, b = capture("sector", "cluster", "--profile", "ultra", *pose)
        check(a == b and a[4] <= 24 * MIB and a[5], "Profile overrode explicit options")
        compare(before, after, "Profile argument order")
        for key, value in [("--textures", "7"), ("--grass", "nan"), ("--profile", "unknown")]:
            invalid = subprocess.run([GAME, "--world", "sector", key, value, "--frames", "1"],
                                     capture_output=True, timeout=30)
            check(invalid.returncode != 0, f"Accepted {key} {value}")
    print(f"Alder Basin streaming, culling and mesh checks passed on {args.api}")


if __name__ == "__main__":
    main()
