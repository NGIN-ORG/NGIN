"""Black-box checks for SurfaceCook.exe. Uses only Python's standard library."""

import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


def fixture(path, width, height, sample):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    header = struct.pack(">2I5B", width, height, 8, 6, 0, 0, 0)
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend(sample(x, y))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def bc7(block):
    data = int.from_bytes(block, "little")
    assert data & 127 == 64, "Expected BC7 mode 6"

    def endpoint(i):
        bit = data >> (63 + i) & 1
        return [((data >> (7 + 7 * i + 14 * c) & 127) * 2 + bit) for c in range(4)]

    left, right = endpoint(0), endpoint(1)
    weights = (0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64)
    for i in range(16):
        w = weights[(data >> (64 + 4 * i) & 15) if i else (data >> 65 & 7)]
        yield tuple(((64 - w) * a + w * b + 32) // 64 for a, b in zip(left, right))


def bc4(block):
    a, b = block[:2]
    palette = [a, b]
    if a > b:
        palette.extend(((7 - i) * a + i * b) / 7 for i in range(1, 7))
    else:
        palette.extend(((5 - i) * a + i * b) / 5 for i in range(1, 5))
        palette.extend([0, 255])
    return palette[block[2] & 7]


def mips(data):
    for size in (256, 128, 64, 32, 16, 8, 4, 2, 1):
        width = max(1, size // 4)
        count = width * width * 16
        assert len(data) >= count
        yield size, data[:count]
        data = data[count:]
    assert not data, "Unexpected header or trailing padding"


def run(exe, scratch):
    target = scratch / "test.bin"

    def cook(mode, *args):
        subprocess.run([exe, target, "256", mode, *args], cwd=scratch, check=True)
        return target.read_bytes()

    # A thin, irregular cutout with a known covered area. The invisible
    # magenta source border must never bleed through the premultiplied mips.
    def leaf(x, y):
        return ((x + y * 3) % 17 < 6)

    fixture(scratch / "leaf.png", 256, 256, lambda x, y: (0, 200, 0, 255) if leaf(x, y) else (255, 0, 255, 255))
    fixture(scratch / "mask.png", 256, 256, lambda x, y: (255 * leaf(x, y), 0, 0, 255))
    first = cook("color", "leaf.png", "mask.png")
    assert cook("color", "leaf.png", "mask.png") == first
    area = sum(leaf(x, y) for y in range(256) for x in range(256)) / 65536
    for size, data in mips(first):
        hits = 0
        for j in range(0, len(data), 16):
            for i, (r, g, b, a) in enumerate(bc7(data[j:j + 16])):
                if size < 4 and (i % 4 >= size or i // 4 >= size):
                    continue
                assert r < 4 and g > 196 and b < 4, "Missing colour dilation"
                if size == 256:
                    x = (j // 16 % 64) * 4 + i % 4
                    y = (j // 16 // 64) * 4 + i // 4
                    assert (a >= 110) == leaf(x, y), "Wrong BC7 selector or alpha"
                hits += a >= 110
        assert abs(hits - area * size * size) <= .5, (size, hits, area)

    fixture(scratch / "mixed.png", 512, 63, lambda x, y: (255 * (x % 2), 128, 64, 255))
    for size, data in mips(cook("color", "mixed.png")):
        r, g, b, a = next(bc7(data[:16]))
        assert 186 <= r <= 190 and abs(g - 128) <= 1 and abs(b - 64) <= 1 and a == 255, "sRGB filtering"
    for size, data in mips(cook("arm", "mixed.png", "-")):
        r, g, b, a = next(bc7(data[:16]))
        assert max(abs(c - 128) for c in (r, g, b)) <= 1 and a == 255, "ARM channel mapping"
    fixture(scratch / "height.png", 53, 117, lambda x, y: (79, 0, 0, 255))
    for size, data in mips(cook("scalar", "-", "-", "height.png")):
        r, g, b, a = next(bc7(data[:16]))
        assert r == 255 and g == 179 and b == 79 and a == 255, "Scalar channels or defaults"

    # Averaging two opposite X slopes leaves a tilted YZ vector with unit length.
    fixture(scratch / "normal.png", 256, 128, lambda x, y: (255 * (x % 2), 200, 200, 255))
    for size, data in mips(cook("normal", "normal.png")):
        x, y = bc4(data[:8]), bc4(data[8:16])
        if size == 256:
            assert x < 42 and y > 170
        else:
            assert abs(x - 127.5) <= 1 and abs(y - 127.5 * (1 + math.sqrt(.5))) <= 1, "GL normal mip"
    for args in (["128", "color", "-"], ["257", "color", "-"], ["8192", "normal", "-"],
                 ["256", "arm", "-"], ["256", "color", "missing.png"]):
        rejected = subprocess.run([exe, target, *args], cwd=scratch, capture_output=True)
        assert rejected.returncode and rejected.stderr, args
    print("SurfaceCook passed block, mip, cutout coverage, filtering, channel, determinism and input checks")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="NGIN cook ") as folder:
        run(Path(sys.argv[1]).resolve(), Path(folder))
