"""Little-endian image and indexed geometry writer shared by the two offline tools."""

import struct
from pathlib import Path

import numpy as np


def label(name):
    data = name.encode('utf-8')
    if not data or len(data) >= 96 or b'\0' in data:
        raise ValueError(f'Unsupported name {name!r}')
    return data


def write_ahm(path: Path, materials, parts):
    """Emit AHM1 using sRGB base, linear tangent normal, and linear ARM + emission."""
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix('.ahm.tmp')
    try:
        with temporary.open('wb') as out:
            out.write(struct.pack('<4sII', b'AHM1', len(materials), len(parts)))
            for name, base, normal, arm in materials:
                height, width = base.shape[:2]
                out.write(struct.pack('<96sII', label(name), width, height))
                for pixels in (base, normal, arm):
                    if pixels.shape != (height, width, 4) or pixels.dtype != np.uint8:
                        raise ValueError(f'{name} needs three equally sized RGBA8 textures')
                    out.write(pixels.tobytes())
            for name, index, vertices, triangles in parts:
                if (vertices.shape != (len(vertices), 8) or not np.isfinite(vertices).all()
                        or not np.allclose(np.linalg.norm(vertices[:, 3:6], axis=1), 1, atol=1e-4)
                        or triangles.shape != (len(triangles), 3) or triangles.min() < 0
                        or triangles.max() >= len(vertices) or not 0 <= index < len(materials)):
                    raise ValueError(f'Invalid geometry in {name}')
                out.write(struct.pack('<96sIII', label(name), index, len(vertices), triangles.size))
                out.write(vertices.astype('<f4', copy=False).tobytes())
                out.write(triangles.astype('<u4', copy=False).tobytes())
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)
