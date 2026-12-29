"""Bake the SDR view transforms with Blender's bundled Python and OCIO config.

Only needed to regenerate or verify the staged assets. The game has no
OpenColorIO runtime dependency. Ordering matches Color.hlsli (R, B, then G).
"""
import argparse
import hashlib
from pathlib import Path
import struct
import PyOpenColorIO as ocio

VIEWS = {"agx": "AgX", "aces2": "ACES 2.0"}
SIDE = 64


def processor(config, view):
    if config.getColorSpace("scene_linear").getName() != "Linear Rec.709":
        raise RuntimeError("The shaper expects scene-linear Rec.709 primaries")
    transform = ocio.DisplayViewTransform(src="scene_linear", display="sRGB", view=view)
    return config.getProcessor(transform).getDefaultCPUProcessor()


def bake(cpu, edge=SIDE):
    levels = [(2 ** (14 * i / (edge - 1)) - 1) / 128 for i in range(edge)]
    data = bytearray()
    for g in levels:
        for b in levels:
            for r in levels:
                output = cpu.applyRGB([r, g, b])
                data.extend(struct.pack("<4e", *(min(1, max(0, x)) for x in output), 1))
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("config", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    cfg = ocio.Config.CreateFromFile(str(args.config.resolve()))
    folder = Path(__file__).resolve().parents[1] / "data"
    print("OCIO", ocio.__version__, "config", hashlib.sha256(args.config.read_bytes()).hexdigest())
    for name, view in VIEWS.items():
        data = bake(processor(cfg, view))
        dest = folder / (name + ".rgba16f")
        if args.check:
            if data != dest.read_bytes():
                raise RuntimeError(f"Different table for {view}")
        else:
            dest.write_bytes(data)
        print(name, len(data), hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    main()
