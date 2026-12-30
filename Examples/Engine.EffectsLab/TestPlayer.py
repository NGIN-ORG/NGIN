"""Exercise the staged player without a window or an image library."""
import argparse
import pathlib
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--player", type=pathlib.Path, default=pathlib.Path("build/players/Engine.EffectsLab/stage/bin/Engine.EffectsLab.exe"))
parser.add_argument("--backend", choices=["d3d12", "vulkan"], default="d3d12")
parser.add_argument("--validation", action="store_true")
args = parser.parse_args()
base = [str(args.player.resolve()), "--backend", args.backend, "--width", "416", "--height", "234"]
if args.validation:
    base.append("--validation")


def capture(path, *flags, frames=1):
    run = subprocess.run([*base, *flags, "--capture", str(path), "--frames", str(frames)],
                         text=True, capture_output=True, timeout=90)
    if run.returncode or "validation error" in run.stderr.lower():
        raise RuntimeError(run.stdout + run.stderr)
    raw = path.read_bytes()
    header = b"P6\n416 234\n255\n"
    step = len(header) + 416*234*3
    assert len(raw) == step*frames
    assert all(raw[i:i+len(header)] == header for i in range(0, len(raw), step))
    return raw[len(header):]


with tempfile.TemporaryDirectory() as folder:
    image = pathlib.Path(folder)/"test.ppm"
    for scene, tick in [("weld", 112), ("spillway", 93), ("seeds", 172), ("dust", 13), ("burst", 21)]:
        flags = ["--scene", scene, "--tick", str(tick)]
        normal = capture(image, *flags)
        assert normal == capture(image, *flags), scene + " changed on replay"
        assert normal != capture(image, *flags, "--off")
        assert max(normal)-min(normal) > 40
        print(scene, "repeat, disabled and dynamic range OK")
    pole = ["--scene", "spillway", "--pole", "--tick", "104"]
    assert capture(image, *pole) != capture(image, *pole, "--half")
    assert capture(image, *pole, "--off") == capture(image, *pole, "--half", "--off")
    burst = ["--scene", "burst", "--yaw", "1.25", "--volume"]
    shots = [capture(image, *burst, mode, "--tick", "54") for mode in ("sprites","grid","baked","flipbook")]
    assert len(set(shots)) == 4
    for mode in ("grid", "baked"):
        assert capture(image, *burst, mode, "--tick", "56") == capture(image, *burst, "grid", "--tick", "56")
        assert capture(image, *burst, mode, "--tick", "55", frames=2).endswith(capture(image, *burst, mode, "--tick", "56"))
    assert capture(image, *burst, "grid", "--off") == capture(image, *burst, "sprites", "--off")
    print(args.backend, "mixed resolution, orbit, replay and baked key equality OK")
    flat = capture(image, "--2d", "--tick", "60")
    assert flat != capture(image, "--2d", "--tick", "60", "--off")
    assert flat != capture(image, "--tick", "60")
    single = capture(image, "--tick", "112", "--glass")
    assert single != capture(image, "--tick", "112")
    sequence = capture(image, "--tick", "110", "--glass", frames=3)
    assert sequence.endswith(single)
    assert single != capture(image, "--tick", "112", "--glass", "--split")
    assert capture(image, "--tick", "0", "--2d") == capture(image, "--tick", "0", "--2d", "--off")
    print(args.backend, "seek, empty, 2D, glass and split OK")
    workload = ["--sparks", "65539", "--limit", "5249", "--emitters", "256", "--tick", "80", "--stride", "11"]
    capture(image, *workload, "--check-gpu", frames=5)
    fallback = capture(image, *workload, "--no-compute")
    assert fallback == capture(image, *workload, "--provider", "analytic")
    assert fallback != capture(image, "--tick", "80")
    capture(image, "--sparks", "1", "--check-gpu", "--tick", "0")
    print(args.backend, "GPU rank, clipping, compaction, empty and forced CPU fallback OK")
