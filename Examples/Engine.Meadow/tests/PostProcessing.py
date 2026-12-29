"""Run against staged players. Uses the real display shader on a scene-linear test chart."""
import argparse
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
STAGE = ROOT / "build/players"
# 17 columns from -8 to +8 stops around 0.18. Rows in TestChart order.
# AgX and ACES from Blender's 5.3 OCIO scene_linear -> sRGB
# processors, sampled directly, independent of the runtime LUT interpolation.
# Neutral uses the Khronos analytic reference followed by the sRGB OETF.
# Legacy rows from the pre-M8.8.3 channel curve and interior toe.
REFERENCE = {
    "agx": (
        "0000000202020404040a0a0a1515152323233636365252527676769a9a9ab9b9b9d0d0d0e2e2e2f0f0f0fbfbfbffffffffffff"
        "00000000010000040000090101130203200507330c104d1723702746974375b76f9dd097bbe2b7d2f0cfe4fbe1f1ffeffcfffa"
        "000000010000030100090200130600210e003419004e2900723f009e5c01c27e35dba06aedbc95f9d3b6ffe4cefff1e1fffcef"
        "000000000001000103000209000613000e21001935012950043f74155b9e377dc0709fd89abceab9d3f6d1e4ffe3f1fff1fcff"
        "00000001000003000109000313000720010f33031b4d082b7112429e2562c54d86df7ca7f0a2c2fcbfd7ffd5e8ffe6f4fff3fe"
    ),
    "aces2": (
        "0000000000000000000101010303030c0c0c1f1f1f3838385959597e7e7ea4a4a4c5c5c5ddddddedededf6f6f6fbfbfbfdfdfd"
        "000000000000000000000000000200000901011a0406340d13571d2a7f3351a7557fcb7fa9e5a7cbf4c8e2fbe0f1fdeff9fef8"
        "0000000000000000000000000100000502001407002c15014f2b047b470ead6820dc8d3dfcb16affcfa1ffe5cbfff2e5fff9f4"
        "00000000000000000000000000000100010400040f010e260320480c39751e58aa3c7cdf74a3f8a6c4feccdeffe5eefff3f7ff"
        "0000000000000000000000000100000400010f0005260113480429760d46ac1e6ae53891ff6eb1ff9ec9ffc5deffe3eefff3f7"
    ),
    "neutral": (
        "0000000000000000000101010303030a0a0a1e1e1e3f3f3f696969999999d7d7d7f8f8f8fcfcfcfefefefefefeffffffffffff"
        "000200000400000800000f0100190200270301380702500e0a701a1c9b2d3dd74e6af87694fc9bb7febbd3fed5e6ffe7f2fff2"
        "0201000501000903001105001b0b002913003b1e00542d00744100a05c02da8007f89b49fcb382fecaaefedeceffece3fff5f0"
        "00000200010400020900041100081b000f2900193b002653013774024ea00a6dda4a8bf883a7fcaec3fecedafee4eafff0f4ff"
        "0200010400010900031100061b000c2900143b002053002f740144a00260da0a85f84aa1fc83b7feaecdfecee0ffe4edfff0f5"
    ),
    "classic": (
        "0505050707070a0a0a0e0e0e1616162323233939395d5d5d8c8c8cbbbbbbdcdcdcefefeff9f9f9fefefeffffffffffffffffff"
        "020502020703030a04050e0507160809230b0e3910155d1a228c2a38bb445adc6d89ef9db8f9c9dbfee5effff4f9fffbfeffff"
        "0503010704010a05020e0802160b03231004391a065d2a098c440cbb6d13dc9d1eefc931f9e550fef47cfffbadffffd3ffffeb"
        "01020501030702050a02070e030916050e2307153909225d0e388c155abb2289dc38b8ef5adbf989effeb8f9ffdbfeffefffff"
        "0501030701040a02060e020816030c23051139071b5d092c8c0e49bb1573dc22a4ef38cdf95ae7fe89f5ffb8fcffdbffffefff"
    ),
    "interior": (
        "0606060808080c0c0c1212121c1c1c2d2d2d4848486868688c8c8cbbbbbbdcdcdcefefeff9f9f9fefefeffffffffffffffffff"
        "020602030803040b050611070a1a0b102a121a441d25672a258c2d38bb445adc6d89ef9db8f9c9dbfee5effff4f9fffbfeffff"
        "0603010805010b0702100903180e042516073b230b6036118d470fbb6d13dc9d1eefc931f9e550fef47cfffbadffffd3ffffeb"
        "01030602040802060b03080f040b160711210a1b34102a56103a8b155abb2289dc38b8ef5adbf989effeb8f9ffdbfeffefffff"
        "0601030802050b02070f030916040e210715340b205710338b104abb1573dc22a4ef38cdf95ae7fe89f5ffb8fcffdbffffefff"
    ),
}


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("api", choices=("d3d12", "vulkan"))
    args = parser.parse_args()
    w, h = 640, 360
    header = f"P6\n{w} {h}\n255\n".encode()
    stride = len(header) + w*h*3
    with tempfile.TemporaryDirectory(prefix="NGIN exposure ") as folder:
        root = Path(folder)
        path, linear = root / "frame.ppm", root / "raw.pfm"

        def capture(flags, game="Meadow", extra=(), count=1, invalid=False):
            exe = STAGE / f"Engine.{game}/stage/bin/Engine.{game}.exe"
            path.unlink(missing_ok=True)
            result = subprocess.run([exe, "--" + args.api, "--validation", "--width", str(w), "--height", str(h),
                                     "--capture", path, *flags.split(), *extra],
                                    cwd=root, capture_output=True, timeout=90, text=True)
            log = result.stdout + result.stderr
            if invalid:
                require(result.returncode != 0 and not path.exists(), "Accepted " + flags)
                return
            require(result.returncode == 0 and not re.search(r"validation error|\bERROR:|VUID-", log, re.I), log)
            data = path.read_bytes()
            require(len(data) == count*stride and all(data.startswith(header, i*stride) for i in range(count)),
                    f"Malformed capture {flags}")
            return data[len(header):]

        def pixel(image, x, y, frame=0):
            i = frame*stride + (int(y*h)*w+int(x*w))*3
            return image[i:i+3]

        for tone, values in REFERENCE.items():
            flags = "--post-view calibration --tone " + tone
            data = capture(flags)
            samples = b"".join(pixel(data, (col+.5)/17, (row+.5)/7) for row in range(5) for col in range(17))
            error = [abs(a-b) for a,b in zip(samples, bytes.fromhex(values), strict=True)]
            print(tone, "middle grey", tuple(pixel(data, .5, .93)), "max error", max(error),
                  "mean", round(sum(error)/len(error), 3))
            require(max(error) <= 3 and sum(error)/len(error) < .7, "Display mismatch " + tone)
            require(max(pixel(data, .1, .93)) <= 1, "Raised black")
            require(data == capture(flags + " --auto-exposure on --bloom .15 --vignette .5", "Quay"),
                    "Player chart mismatch " + tone)

        source = "--demo sponza --shot arcade --gi direct "
        hdr = ("--capture-hdr", linear)
        base = capture(source + "--ev 1", extra=hdr)
        raw = linear.read_bytes()
        require(raw.startswith(b"PF\n640 360\n-1.0\n") and len(raw.split(b"\n",3)[3]) == w*h*12, "Invalid PFM")
        require(max(v for v, in struct.iter_unpack("<f", raw.split(b"\n",3)[3])) > 1, "Clipped HDR")
        fixed = "--auto-exposure on --min-ev 1 --max-ev 1"
        require(base == capture(source + fixed), "Meter EV differs from manual")
        changed = capture(source + "--tone agx --auto-exposure on --temperature 4200 --tint .2 "
                          "--saturation .8 --contrast 1.1 --bloom .04 --vignette .2", extra=hdr)
        require(changed != base and linear.read_bytes() == raw, "Grade affected the linear source")
        require(base != capture(source + "--ev 1 --bloom .15"), "Missing bloom")
        require(base != capture(source + "--ev 1 --post-view false-color"), "Missing false color")
        debug = "--demo sponza --shot arcade --gi confidence --rays 8"
        require(capture(debug) == capture(debug + " --tone aces2 --auto-exposure on --post-view histogram --bloom .1"),
                "Overrode GI diagnostics")
        for bad in ("--min-ev 3", "--low-percent 90", "--bloom nan", "--vignette 1.1", "--tone aces",
                    "--speed-up 0", "--tint -2", "--post-view bad", "--auto-exposure 1", "--freeze-exposure true"):
            capture(bad, invalid=True)

        def series(flags):
            n = 30
            data = capture("--demo sponza --shot arcade --gi surface --auto-exposure on --max-ev 5 "
                           "--exposure 4 --post-view histogram --turn 110 --sequence 30 " + flags, count=n)

            def marker(frame, y, color):
                row = [x for x in range(int(.03*w), int(.53*w))
                       if max(abs(a-b) for a,b in zip(pixel(data, (x+.5)/w, y, frame), color)) < 3]
                require(len(row) >= 2, "Histogram marker missing")
                return (row[0]+row[-1])*.5

            return [(marker(i, .885, (36,230,255)), marker(i, .785, (255,171,46))) for i in range(n)]

        live = series("")
        held = series("--freeze-exposure on")
        cut = series("--sequence-path cut")
        require(max(abs(x-held[0][0]) for x,_ in held) == 0 and abs(held[-1][1]-held[0][1]) > 5,
                "Freeze also froze target or lost EV")
        require(live[0][0] - live[-1][0] >= 2 and max(abs(a[0]-b[0]) for a,b in zip(live,live[1:])) <= 1,
                "Adaptation stalled or jumped")
        require(abs(cut[15][0]-cut[15][1]) < 1 and abs(cut[14][0]-cut[15][0]) > 5, "Cut missed reset")
        print(args.api, "post processing checks passed")


if __name__ == "__main__":
    main()
