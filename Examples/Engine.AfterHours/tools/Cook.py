"""Cook the pinned After Hours scene data. See README.md for requirements and examples."""

import argparse
import concurrent.futures
import hashlib
import io
import json
from pathlib import Path
import tempfile
import urllib.request
import zipfile

import numpy as np
from PIL import Image

from AHM import write_ahm


EXAMPLE = Path(__file__).resolve().parents[1]
ASSETS = EXAMPLE / 'content' / 'source' / 'Assets.json'
USER_AGENT = 'NGIN-AfterHours/1.0 (NGIN-ORG/NGIN; model cook)'


def fetch(path, entry, offline):
    """Match pin and size on every run, even offline. Never replace a file with bad data."""
    digest = 'sha256' if 'sha256' in entry else 'md5'

    def valid(data):
        return (len(data) == entry['size']
                and hashlib.new(digest, data, usedforsecurity=False).hexdigest() == entry[digest])

    if path.exists() and valid(path.read_bytes()):
        return
    if offline:
        raise ValueError(f'Missing or corrupt offline source {path}')
    request = urllib.request.Request(entry['url'], headers={'User-Agent': USER_AGENT})
    with urllib.request.urlopen(request, timeout=90) as response:
        payload = response.read(entry['size'] + 1)
    if not valid(payload):
        raise ValueError(f"Size or {digest} mismatch for {entry['url']}")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(payload)


def transform(node):
    if 'matrix' in node:
        return np.asarray(node['matrix'], dtype=np.float64).reshape(4,4).T
    x,y,z,w = node.get('rotation', [0.,0.,0.,1.])
    mat = np.eye(4)
    mat[:3, :3] = np.asarray([
        [1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
        [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
        [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]) * node.get('scale', [1.,1.,1.])
    mat[:3,3] = node.get('translation', [0.,0.,0.])
    return mat


def parts(source, gltf):
    buffers = [(source / b['uri']).read_bytes() for b in gltf['buffers']]

    def read(index, count, formats):
        acc = gltf['accessors'][index]
        if 'sparse' in acc or acc['type'] != {1:'SCALAR', 2:'VEC2', 3:'VEC3'}[count]:
            raise ValueError('Expected dense glTF vertex or scalar index data')
        view = gltf['bufferViews'][acc['bufferView']]
        fmt = formats[acc['componentType']]
        start = view.get('byteOffset', 0) + acc.get('byteOffset', 0)
        size = np.dtype(fmt).itemsize
        stride = view.get('byteStride', size * count)
        return np.ndarray((acc['count'],count), dtype=fmt, buffer=buffers[view['buffer']],
                          offset=start, strides=(stride, size))

    def visit(i, parent):
        node = gltf['nodes'][i]
        matrix = parent @ transform(node)
        linear = matrix[:3,:3]
        if 'mesh' in node:
            mesh = gltf['meshes'][node['mesh']]
            for prim in mesh['primitives']:
                if prim.get('mode', 4) != 4:
                    raise ValueError('Only glTF triangles are supported')
                a = prim['attributes']
                pos = read(a['POSITION'], 3, {5126:'<f4'}) @ linear.T + matrix[:3,3]
                # Row vectors, hence inverse transpose becomes the right-hand inverse.
                norm = read(a['NORMAL'], 3, {5126:'<f4'}) @ np.linalg.inv(linear)
                norm /= np.maximum(1e-8, np.linalg.norm(norm, axis=1, keepdims=True))
                uv = read(a['TEXCOORD_0'], 2, {5126:'<f4'})
                vertices = np.hstack((pos,norm,uv)).astype('<f4')
                indices = read(prim['indices'], 1, {5121:'u1',5123:'<u2',5125:'<u4'}).astype('<u4').reshape(-1,3)
                # A mirrored instance changes triangle winding.
                if np.linalg.det(linear) < 0:
                    indices = indices[:, ::-1]
                yield node['name'], prim['material'], vertices, indices
        for child in node.get('children', []):
            yield from visit(child, matrix)

    for idx in gltf['scenes'][gltf['scene']]['nodes']:
        yield from visit(idx, np.eye(4))


def rounded(a):
    return [round(float(x), 5) for x in a]


def describe(geometry):
    ranges = []
    for name, material, v, indices in geometry:
        lo, hi = v[:,:3].min(axis=0), v[:,:3].max(axis=0)
        ranges.append(dict(name=name, material=material, triangles=len(indices), min=rounded(lo),
                           max=rounded(hi), size=rounded(hi-lo)))
    positions = np.vstack([v[:,:3] for _,_,v,_ in geometry])
    lo, hi = positions.min(axis=0), positions.max(axis=0)
    return dict(min=rounded(lo), max=rounded(hi), size=rounded(hi-lo), parts=ranges)


def rgba(image):
    return np.array(image.convert('RGBA'))


def mask(image):
    # Pillow's I;16 to L conversion clips rather than scaling.
    if image.mode.startswith('I;16'):
        return (np.asarray(image) >> 8).astype(np.uint8)
    return np.asarray(image.convert('L'))


def model_material(source, record, gltf, mat):
    """Resolve the glTF bindings used by the shop into the runtime's packed maps."""
    name = mat['name']
    pbr = mat['pbrMetallicRoughness']
    channels = record.get('channels', {}).get(name, {})

    def pixels(image):
        if name in record.get('halfSize', ()):
            image = image.reduce(2)
        return rgba(image)

    def texture(slot):
        if slot.get('texCoord', 0) != 0 or 'KHR_texture_transform' in slot.get('extensions', {}):
            raise ValueError(f'{name} requires unsupported UV mapping')
        info = gltf['textures'][slot['index']]
        return pixels(Image.open(source / gltf['images'][info['source']]['uri']))

    # Some glTF exports omit the speaker normal and every JPEG lacks an alpha
    # channel. Read the corresponding original maps from Poly Haven in those cases.
    if 'normal' in channels:
        normal = pixels(Image.open(source / channels['normal']))
    else:
        if mat['normalTexture'].get('scale', 1.) != 1.:
            raise ValueError(f'Unsupported normal scale in {name}')
        normal = texture(mat['normalTexture'])
    h, w = normal.shape[:2]
    factor = pbr.get('baseColorFactor', [1., 1., 1., 1.])
    if 'baseColorTexture' in pbr:
        base = texture(pbr['baseColorTexture'])
        if factor[:3] != [1, 1, 1]:
            raise ValueError(f'Unsupported tinted base map in {name}')
    else:
        # The hanging light cover uses a constant linear base in the source.
        color = [round(255 * (12.92 * v if v <= .0031308 else 1.055 * v**(1/2.4) - .055))
                 for v in factor[:3]]
        base = np.full((h, w, 4), [*color, 255], np.uint8)
    if 'alpha' in channels:
        alpha = Image.fromarray(mask(Image.open(source / channels['alpha'])))
        base[:, :, 3] = np.asarray(alpha.resize((w, h), Image.Resampling.BOX))
    base[:, :, 3] = np.rint(base[:, :, 3] * factor[3])
    if 'metallicRoughnessTexture' in pbr:
        arm = texture(pbr['metallicRoughnessTexture'])
    else:
        arm = np.full((h, w, 4), 255, np.uint8)
    # glTF only binds G and B for metallicRoughnessTexture. Even a file
    # named "_arm" may contain a completely black, unused red channel.
    if 'occlusionTexture' in mat:
        slot = mat['occlusionTexture']
        strength = slot.get('strength', 1.)
        if not 0 <= strength <= 1:
            raise ValueError(f'Invalid occlusion strength in {name}')
        red = texture(slot)[:, :, 0]
        if red.shape != (h, w):
            red = np.asarray(Image.fromarray(red).resize((w, h), Image.Resampling.BOX))
        arm[:, :, 0] = np.rint(255. + strength * (red.astype(np.float32) - 255.))
    else:
        arm[:, :, 0] = 255
    arm[:, :, 1] = np.rint(arm[:, :, 1] * pbr.get('roughnessFactor', 1.))
    arm[:, :, 2] = np.rint(arm[:, :, 2] * pbr.get('metallicFactor', 1.))
    if 'emissiveTexture' in mat:
        # Preserve the spatial pattern for runtime tinting of each lamp.
        srgb = texture(mat['emissiveTexture'])[:, :, :3].max(axis=2) / 255.
        linear = np.where(srgb <= .04045, srgb / 12.92, ((srgb + .055) / 1.055)**2.4)
        arm[:, :, 3] = np.rint(255 * linear)
    else:
        arm[:, :, 3] = round(255 * max(mat.get('emissiveFactor', [0.])))
    return name, base, normal, arm


def droplets(source, record):
    """Use ambientCG's relief as a window wetness mask, not a metallic surface."""
    archive = source / record['droplets']
    with zipfile.ZipFile(archive) as data:
        def channel(key):
            return Image.open(io.BytesIO(data.read(f'{archive.stem}_{key}.png')))

        base = rgba(channel('Color'))
        displacement = np.asarray(channel('Displacement'), dtype=np.float32)
        base[:, :, 3] = np.rint(displacement * (255. / displacement.max()))
        # At this strength the nearly flat 8-bit normals introduce banding.
        # Differentiate 16-bit relief instead. Wrap at tile edges. A positive
        # OpenGL tangent-space Y points against increasing texture row.
        dx = np.roll(displacement, -1, 1) - np.roll(displacement, 1, 1)
        dy = np.roll(displacement, -1, 0) - np.roll(displacement, 1, 0)
        n = np.dstack((-dx, dy, np.full_like(displacement, 1360.)))
        n /= np.linalg.norm(n, axis=2, keepdims=True)
        normal = np.full_like(base, 255)
        normal[:, :, :3] = np.rint(n * 127.5 + 127.5)
        arm = np.full_like(base, (255, 0, 0, 0))
        arm[:, :, 1] = mask(channel('Roughness'))
        return base, normal, arm


def cook(name, record, source, output):
    if 'gltf' in record:
        gltf = json.loads((source / record['gltf']).read_bytes())
        geometry = list(parts(source, gltf))
        materials = [model_material(source, record, gltf, m) for m in gltf['materials']]
        report = describe(geometry)
    else:
        geometry = []
        if 'droplets' in record:
            maps = droplets(source, record)
        else:
            maps = [rgba(Image.open(source / record[k])) for k in ('base', 'normal', 'arm')]
            maps[2][:, :, 3] = 0
        materials = [(name, *maps)]
        report = {'parts': []}
        if 'tileMetres' in record:
            report['tileMetres'] = record['tileMetres']
    write_ahm(output / (name + '.ahm'), materials, geometry)
    report['materials'] = [m[0] for m in materials]
    report['dimensions'] = [[m[1].shape[1], m[1].shape[0]] for m in materials]
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cache', type=Path, default=Path(tempfile.gettempdir()) / 'NGIN-m89-assets')
    parser.add_argument('--out', type=Path, default=EXAMPLE.parents[1] / 'build/m89/assets')
    parser.add_argument('--offline', action='store_true', help='require all sources in the cache')
    parser.add_argument('--only', nargs='+', help='rebuild only the named assets')
    args = parser.parse_args()
    records = json.loads(ASSETS.read_bytes())
    selection = args.only or records.keys()
    for name in selection:
        if name not in records:
            parser.error(f'Unknown asset {name}')
    report_path = args.out / 'bounds.json'
    reports = json.loads(report_path.read_bytes()) if args.only and report_path.exists() else {}
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for name in selection:
            record = records[name]
            source = args.cache / name
            print(f'Cooking {name}', flush=True)
            tasks = [pool.submit(fetch, source / key, pin, args.offline)
                     for key, pin in record['files'].items()]
            for task in tasks:
                task.result()
            reports[name] = cook(name, record, source, args.out)
    report_path.write_text(json.dumps(reports, indent=2) + '\n', encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
