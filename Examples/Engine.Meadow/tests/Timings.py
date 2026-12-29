"""Audit an existing surface-GI flight or exercise the Windows player's timing and stats controls."""
import argparse
import csv
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[3]
GAME = ROOT / "build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe"


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def audit(path, length, *, world=True, ui=False):
    with path.open(newline="") as stream:
        cpu = list(csv.DictReader(stream))
    require(len(cpu) == length and all(int(row["frame"]) == i and float(row["ms"]) > 0
                                       for i, row in enumerate(cpu)), "Incomplete Present intervals")
    required = {"Uploads", "Near shadow", "Atmosphere", "Direct lighting", "GI surface cache", "Meadow presentation"}
    if world:
        required.update(("Far shadow", "Reflection"))
    if ui:
        required.add("Stats UI")
    frames, points = {}, set()
    with Path(str(path) + ".gpu.csv").open(newline="") as stream:
        for row in csv.DictReader(stream):
            warm, index = int(row["warmup"]), int(row["frame"])
            require(warm in (0, 1) and 0 <= index < (8 if warm else length), "Invalid frame range")
            passes = frames.setdefault((warm, index), set())
            key = int(row["queue"]), int(row["submission"])
            require(key not in points and row["pass"] not in passes, f"Duplicate pass or publication at {index}")
            require(row["gpu_ms"] != "missing", f"Missing {row['pass']} measurement at {index}")
            for name in ("cpu_submit_ms", "gpu_ms"):
                value = float(row[name])
                require(math.isfinite(value) and value >= 0, f"Invalid {name}")
            if not warm:
                require(row["present_ms"] == cpu[index]["ms"], "Submission was attributed to the wrong frame")
            points.add(key)
            passes.add(row["pass"])
    require(len(frames) == length + 8, "Missing frame or warm-up")
    for frame, passes in frames.items():
        require(required <= passes, f"Missing {required - passes} at {frame}")
        require(("Stats UI" in passes) == ui, "Unexpected UI work")
    print(f"{length} measured, 8 warm-up, {len(points)} distinct pass samples and complete Present coverage")


def check_log(result, log):
    require(result == 0 and not re.search(r"validation error|\bERROR:|VUID-|vkAllocateDescriptorSets", log, re.I), log)


def resize(command, folder):
    """Send messages only to the fixture window and check sizes in its own reports."""
    import ctypes
    from ctypes import wintypes as win

    user = ctypes.WinDLL("user32", use_last_error=True)
    user.FindWindowExW.argtypes = [win.HWND, win.HWND, win.LPCWSTR, win.LPCWSTR]
    user.FindWindowExW.restype = win.HWND
    user.GetWindowThreadProcessId.argtypes = [win.HWND, ctypes.POINTER(win.DWORD)]
    user.PostMessageW.argtypes = [win.HWND, win.UINT, win.WPARAM, win.LPARAM]
    user.SetWindowPos.argtypes = [win.HWND, win.HWND, win.INT, win.INT, win.INT, win.INT, win.UINT]
    env = dict(os.environ, NGIN_REPORT_DIR=str(folder), NGIN_REPORT_ON_EXIT="0")
    player = subprocess.Popen([*command, "--stats", "off", "--gpu-timings"], stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, env=env)
    try:
        deadline = time.monotonic() + 40
        hwnd = None
        pid = win.DWORD()

        def ours():
            return (hwnd and user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid)) and pid.value == player.pid
                    and player.poll() is None)

        while not ours():
            require(player.poll() is None and time.monotonic() < deadline, "Missing player window")
            hwnd = user.FindWindowExW(None, hwnd, "NGIN.Platform.Window", None)
            if not hwnd:
                time.sleep(.05)

        def key(code):
            for message in (0x100, 0x101):
                require(ours() and user.PostMessageW(hwnd, message, code, 1), "Could not post key")

        def sample(before=None):
            while time.monotonic() < deadline:
                key(0x73)  # F4 export
                time.sleep(.2)
                reports = sorted(folder.glob("ngin-issue-*.json"))
                if reports:
                    frames = json.loads(reports[-1].read_text())["frames"]
                    if frames and frames[-1]["size"] != before:
                        return frames[-1]["size"]
            raise RuntimeError("The resized player never produced a new frame")

        first = sample()
        key(0x72)  # F3 compact
        time.sleep(.4)
        key(0x72)  # F3 graph
        require(ours() and user.SetWindowPos(hwnd, None, 0, 0, 843, 519, 0x16), "Resize failed")
        second = sample(first)
        time.sleep(.4)
        key(0x72)  # F3 off
        time.sleep(.25)
        require(ours() and user.PostMessageW(hwnd, 0x10, 0, 0), "Cannot close fixture window")
        log, _ = player.communicate(timeout=15)
        check_log(player.returncode, log)
        frames = re.search(r"GPU frames \| (\d+) measured", log)
        ui = re.search(r"Stats UI GPU \| samples (\d+)", log)
        require(ui and frames and 0 < int(ui[1]) < int(frames[1]), f"F3 did not toggle UI submissions\n{log}")
        print(f"F3 modes, F4 export and resize from {first} to {second} passed")
    finally:
        if player.poll() is None:
            player.kill()
            player.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"), nargs="?")
    parser.add_argument("--audit", type=Path, help="Present CSV from a surface-GI Basin flight with GPU timings")
    parser.add_argument("--frames", type=int, default=10000, help="Expected measured frames in --audit")
    args = parser.parse_args()
    if args.audit:
        audit(args.audit, args.frames)
        return
    require(args.api, "Specify d3d12, vulkan or --audit")
    command = [GAME, "--" + args.api, "--demo", "sponza", "--shot", "shadows", "--width", "641",
               "--height", "361", "--validation"]
    with tempfile.TemporaryDirectory(prefix="NGIN frames ") as directory:
        folder = Path(directory)
        for mode, count in (("off", 384), ("graph", 48), ("disabled", 48)):
            trace = folder / f"{mode}.csv"
            flags = ["--no-gpu-timings", "--stats", "graph"] if mode == "disabled" else ["--gpu-timings"]
            if mode == "graph":
                flags.extend(("--stats", "graph"))
            result = subprocess.run([*command, "--benchmark", str(count), "--trace", trace, *flags],
                                    capture_output=True, text=True, timeout=90)
            log = result.stdout + result.stderr
            check_log(result.returncode, log)
            if mode == "disabled":
                require("GPU timings disabled" in log and not Path(str(trace) + ".gpu.csv").exists()
                        and len(trace.read_text().splitlines()) == count + 1, "CPU fallback failed")
                print("Disabled GPU timestamps kept the Present trace")
            else:
                audit(trace, count, world=False, ui=mode == "graph")
                require(f"GPU frames | {count} measured, 8 warm-up, 0 incomplete" in log, log)
                require(f"GI dispatch and composite GPU | samples {count} of {count}" in log, log)
        resize(command, folder)


if __name__ == "__main__":
    main()
