"""Run in Blender 5.3 with --background --factory-startup --python-exit-code 1 --python."""

import hashlib
from pathlib import Path
import struct
import sys
import urllib.request

import bpy
import numpy as np

EXAMPLE = Path(__file__).resolve().parents[1]
BUILD = EXAMPLE.parents[1] / 'build/m89'
sys.path.insert(0, str(EXAMPLE / 'tools'))
sys.dont_write_bytecode = True
from AHM import write_ahm


def font():
    path = BUILD / 'TiltNeon.ttf'
    if path.exists():
        data = path.read_bytes()
    else:
        url = 'https://raw.githubusercontent.com/google/fonts/main/ofl/tiltneon/TiltNeon%5BXROT%2CYROT%5D.ttf'
        with urllib.request.urlopen(url, timeout=60) as response:
            data = response.read()
    if hashlib.sha256(data).hexdigest() != 'c22333dfd1cd14c2a612b36ea1c50ea13e5e9244181e5129a63c944a165823a0':
        raise ValueError('Tilt Neon source changed')
    if not path.exists():
        path.write_bytes(data)
    return bpy.data.fonts.load(str(path))


def housing():
    with (BUILD / 'assets/metal_plate.ahm').open('rb') as src:
        magic, count, parts, _, w, h = struct.unpack('<4sII96sII', src.read(116))
        if (magic, count, parts, w, h) != (b'AHM1', 1, 0, 2048, 2048):
            raise ValueError('Run Cook.py for metal_plate first')
        maps = np.frombuffer(src.read(), dtype=np.uint8).reshape((3, 128, 16, 128, 16, 4))
        maps = np.rint(maps.mean(axis=(2, 4))).astype(np.uint8)
        maps[2, :, :, 3] = 255
        return ('Metal Plate', *maps)


def build(text, face):
    shape = bpy.data.curves.new(text, 'FONT')
    shape.font = face
    shape.body = text
    shape.space_character = 1.08
    shape.resolution_u = 1
    shape.fill_mode = 'BOTH'
    obj = bpy.data.objects.new(text, shape)
    bpy.context.collection.objects.link(obj)
    bpy.context.view_layer.update()
    # A wider bevel folds in on the narrow corners of RADIO SERVICE.
    shape.extrude = .00475 * obj.dimensions.x
    shape.bevel_depth = .00025 * obj.dimensions.x
    shape.bevel_resolution = 0
    bpy.context.view_layer.update()
    mesh = obj.to_mesh()
    mesh.calc_loop_triangles()
    points = np.array([v.co[:] for v in mesh.vertices])
    extent = points.max(axis=0) - points.min(axis=0)
    # Centre the lettering, one metre wide, .01 m deep. Text faces +Z.
    positions = (points - points.min(axis=0) - extent / 2.) / extent[0]
    positions[:, 2] *= .01 * extent[0] / extent[2]
    unique = {}
    indices = []
    for tri in mesh.loop_triangles:
        for i in tri.loops:
            pos = positions[mesh.loops[i].vertex_index]
            n = mesh.corner_normals[i].vector
            vertex = (*pos, *n, pos[0] + .5, .5 - pos[1])
            indices.append(unique.setdefault(vertex, len(unique)))
    obj.to_mesh_clear()
    vertices = np.asarray(list(unique), dtype='<f4')
    triangles = np.array(indices, dtype='<u4').reshape(-1, 3)
    print(text, 'height', round(extent[1]/extent[0], 5), 'triangles', len(triangles), flush=True)
    return text, 0, vertices, triangles


material = housing()
typeface = font()
for key, text in [('relay', 'RELAY'), ('service', 'RADIO SERVICE'), ('open', 'OPEN')]:
    write_ahm(EXAMPLE / 'content/signs' / (key + '.ahm'), [material], [build(text, typeface)])
