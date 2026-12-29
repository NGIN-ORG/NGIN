"""Run after Cook.py to verify production assets and exercise failure paths offline."""

import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest

import numpy as np

from Cook import ASSETS, EXAMPLE, fetch, model_material, parts


class AssetTest(unittest.TestCase):
    def test_occlusion_bindings(self):
        with tempfile.TemporaryDirectory() as root:
            source = Path(root)
            # Red is unused unless a separate glTF occlusion slot binds it.
            maps = {'normal': [127, 128, 255], 'rust_arm': [0, 100, 160], 'ao': [55, 179, 218]}
            for name, rgb in maps.items():
                (source / name).write_bytes(b'P6\n1 1\n255\n' + bytes(rgb))
            gltf = dict(textures=[dict(source=i) for i in range(len(maps))],
                        images=[dict(uri=name) for name in maps])
            pbr = dict(metallicRoughnessTexture=dict(index=1), roughnessFactor=.5, metallicFactor=.25)
            mat = dict(name='bin', pbrMetallicRoughness=pbr, normalTexture=dict(index=0))

            def packed(**slots):
                _, _, normal, arm = model_material(source, {}, gltf, dict(mat, **slots))
                np.testing.assert_array_equal(normal[0, 0], [127, 128, 255, 255])
                return arm[0, 0].tolist()

            self.assertEqual(packed(), [255, 50, 40, 0])
            self.assertEqual(packed(occlusionTexture=dict(index=1)), [0, 50, 40, 0])
            self.assertEqual(packed(occlusionTexture=dict(index=2, strength=.5)), [155, 50, 40, 0])
            self.assertEqual(packed(occlusionTexture=dict(index=2, strength=0)), [255, 50, 40, 0])
            with self.assertRaisesRegex(ValueError, 'occlusion strength'):
                packed(occlusionTexture=dict(index=1, strength=1.1))
            with self.assertRaisesRegex(ValueError, 'UV mapping'):
                packed(occlusionTexture=dict(index=1, texCoord=1))
            with self.assertRaisesRegex(ValueError, 'normal scale'):
                packed(normalTexture=dict(index=0, scale=.5))

    def test_bad_cache(self):
        with tempfile.TemporaryDirectory() as root:
            data = Path(root) / 'source'
            data.write_bytes(b'wrong')
            pin = {'size': 5, 'sha256': hashlib.sha256(b'right').hexdigest()}
            with self.assertRaises(ValueError):
                fetch(data, pin, offline=True)

    def test_mirrored_instance(self):
        # A reflected child must retain the same winding relative to its normals.
        with tempfile.TemporaryDirectory() as root:
            source = Path(root)
            positions = np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0]], dtype='<f4')
            normal = np.array([[0, 0, 1]] * 3, dtype='<f4')
            vertices = np.hstack((positions, normal, positions[:, :2]))
            (source / 'mesh.bin').write_bytes(vertices.tobytes() + bytes([0, 1, 2]))
            gltf = dict(scene=0, scenes=[dict(nodes=[0])], buffers=[dict(uri='mesh.bin')],
                        nodes=[dict(translation=[5, 0, 0], children=[1]),
                               dict(name='mesh', mesh=0, scale=[-2, 1, 1])],
                        bufferViews=[dict(buffer=0, byteStride=32), dict(buffer=0, byteOffset=96)],
                        accessors=[dict(bufferView=0, componentType=5126, count=3, type=k, byteOffset=i)
                                   for k, i in [('VEC3', 0), ('VEC3', 12), ('VEC2', 24)]]
                                  + [dict(bufferView=1, componentType=5121, count=3, type='SCALAR')],
                        meshes=[dict(primitives=[dict(attributes={'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2},
                                                      indices=3, material=0)])])
            _, _, v, tri = next(parts(source, gltf))
            np.testing.assert_array_equal(v[:, 0], [5, 3, 5])
            np.testing.assert_array_equal(v[:, 6:], positions[:, :2])
            a, b, c = v[tri[0], :3]
            self.assertGreater(np.dot(np.cross(b - a, c - a), v[0, 3:6]), 0)

    def test_cooked_set(self):
        assets = EXAMPLE.parents[1] / 'build/m89/assets'
        reports = json.loads((assets / 'bounds.json').read_bytes())
        records = json.loads(ASSETS.read_bytes())
        self.assertEqual(set(reports), set(records))
        for name, info in records.items():
            with self.subTest(asset=name):
                report = reports[name]
                with (assets / (name + '.ahm')).open('rb') as f:
                    magic, materials, meshes = struct.unpack('<4sII', f.read(12))
                    self.assertEqual((magic, materials, meshes),
                                     (b'AHM1', len(report['materials']), len(report['parts'])))
                    self.assertEqual(bool(meshes), 'gltf' in info)
                    for i in range(materials):
                        label, w, h = struct.unpack('<96sII', f.read(104))
                        mat = label.rstrip(b'\0').decode()
                        self.assertEqual(mat, report['materials'][i])
                        self.assertEqual([w, h], report['dimensions'][i])
                        self.assertIn((w, h), [(1024, 1024), (2048, 2048)])
                        maps = np.frombuffer(f.read(w*h*12), dtype=np.uint8).reshape((3, -1, 4))
                        if 'gltf' in info:
                            # No material in the pinned glTF set binds occlusion.
                            self.assertEqual(maps[2, :, 0].min(), 255, mat)
                        elif 'arm' in info:
                            # The standalone materials explicitly specify packed AO.
                            self.assertGreater(np.ptp(maps[2, :, 0]), 0, mat)
                        if name == 'rain_glass' or 'alpha' in info.get('channels', {}).get(mat, {}):
                            self.assertGreater(np.ptp(maps[0, :, 3]), 0)
                        emissive = mat in {'mounted_fluorescent_lights_glass', 'industrial_caged_sconce',
                                           'hanging_industrial_lamp', 'industrial_wall_lamp', 'desk_lamp_arm_01_light'}
                        self.assertEqual(bool(maps[2, :, 3].max()), emissive)
                    for part in report['parts']:
                        label, mid, nv, ni = struct.unpack('<96sIII', f.read(108))
                        self.assertEqual((label.rstrip(b'\0').decode(), mid, ni),
                                         (part['name'], part['material'], part['triangles'] * 3))
                        v = np.frombuffer(f.read(nv*32), dtype='<f4').reshape((nv, 8))
                        triangles = np.frombuffer(f.read(ni*4), dtype='<u4')
                        self.assertLess(triangles.max(), nv)
                        np.testing.assert_allclose(v[:, :3].min(axis=0), part['min'], atol=1e-5)
                        np.testing.assert_allclose(v[:, :3].max(axis=0), part['max'], atol=1e-5)
                    self.assertEqual(f.read(1), b'')

    def test_signs(self):
        for name in ('relay', 'service', 'open'):
            with (EXAMPLE / 'content/signs' / (name + '.ahm')).open('rb') as f:
                magic, mats, parts, _, w, h = struct.unpack('<4sII96sII', f.read(116))
                self.assertEqual((magic, mats, parts, w, h), (b'AHM1', 1, 1, 128, 128))
                f.seek(w*h*12, 1)
                _, _, nv, ni = struct.unpack('<96sIII', f.read(108))
                v = np.frombuffer(f.read(nv*32), dtype='<f4').reshape(nv, 8)
                tri = np.frombuffer(f.read(ni*4), dtype='<u4').reshape((-1, 3))
                np.testing.assert_allclose(np.ptp(v[:, [0, 2]], axis=0), [1, .01], atol=1e-6)
                a, b, c = v[tri.T, :3]
                area = np.cross(b - a, c - a)
                self.assertTrue(((area * v[tri[:, 0], 3:6]).sum(axis=1) > 0).all(), name)


if __name__ == '__main__':
    unittest.main()
