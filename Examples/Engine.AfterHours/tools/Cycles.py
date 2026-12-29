"""Offline reference for the After Hours colour transfer lab, Blender 5.3.

blender --background --factory-startup --threads 3 --python-exit-code 1 --python Examples/Engine.AfterHours/tools/Cycles.py

Outputs are RGB32F (little endian, top row first, linear Rec.709) and Blender
AgX PNG previews. Compare the linear data, since the two display pipelines
have different filters. This is an independent path trace, with spherical
light sampling and no local light range cutoff or post effects.
"""

import argparse
import math
from pathlib import Path
import sys
import tempfile

import bpy
import numpy as np


WIDTH, HEIGHT = 512, 384
EYE = (0, 1.65, 5.25)
FOV = .86
LIGHT = (0, 3.10, .4)
INTENSITY = 12.
WHITE = (214, 214, 214)


def linear(rgb):
    s = np.array(rgb) / 255.
    return np.where(s <= .04045, s / 12.92, ((s + .055) / 1.055) ** 2.4)


def material(name, color, roughness=.82, metal=0.):
    mat = bpy.data.materials.new(name)
    shader = mat.node_tree.nodes['Principled BSDF']
    shader.inputs['Base Color'].default_value = (*linear(color), 1)
    shader.inputs['Metallic'].default_value = metal
    shader.inputs['Roughness'].default_value = roughness
    shader.inputs['IOR'].default_value = 1.5
    return mat


def wall(name, vertices, mat):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], [(0, 1, 2, 3)])
    mesh.materials.append(mat)
    bpy.context.scene.collection.objects.link(bpy.data.objects.new(name, mesh))
    return mesh


def sphere(center, radius, mat):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=128, ring_count=64, radius=radius, location=center)
    obj = bpy.context.object
    obj.data.materials.append(mat)
    bpy.ops.object.shade_smooth()
    return obj


def setup():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.render.threads_mode = 'FIXED'
    scene.render.threads = 3
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'None'
    scene.view_settings.exposure = 0.
    scene.cycles.device = 'CPU'
    scene.cycles.use_denoising = False
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.sample_clamp_direct = 0
    scene.cycles.sample_clamp_indirect = 0
    scene.cycles.blur_glossy = 0
    scene.cycles.seed = 89
    scene.world = bpy.data.worlds.new('Black')
    scene.world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0

    # Keep NGIN's coordinates. The unrotated camera sees -Z with +Y up.
    camera = bpy.data.cameras.new('Lab')
    camera.sensor_fit = 'VERTICAL'
    camera.lens = camera.sensor_height / (2 * math.tan(.5 * FOV))
    scene.camera = bpy.data.objects.new('Lab camera', camera)
    scene.collection.objects.link(scene.camera)
    scene.camera.location = EYE

    lamp = bpy.data.lights.new('White', 'POINT')
    lamp.normalize = True
    lamp.energy = INTENSITY * 4 * math.pi
    lamp.shadow_soft_size = .04
    obj = bpy.data.objects.new('Overhead', lamp)
    scene.collection.objects.link(obj)
    obj.location = LIGHT
    return scene


def render(scene, width, height, samples, bounces):
    scene.render.resolution_x = width
    scene.render.resolution_y = height
    scene.cycles.samples = samples
    scene.cycles.max_bounces = bounces
    scene.cycles.diffuse_bounces = bounces
    scene.cycles.glossy_bounces = bounces
    fmt = scene.render.image_settings
    fmt.file_format = 'OPEN_EXR'
    fmt.color_mode = 'RGB'
    fmt.color_depth = '32'
    fmt.exr_codec = 'ZIP'
    with tempfile.TemporaryDirectory() as folder:
        scene.render.filepath = str(Path(folder) / 'frame.exr')
        bpy.ops.render.render(write_still=True)
        image = bpy.data.images.load(scene.render.filepath)
        pixels = np.empty((height, width, image.channels), np.float32)
        image.pixels.foreach_get(pixels.ravel())
        bpy.data.images.remove(image)
    rgb = pixels[::-1, :, :3].astype('<f4')
    if not np.isfinite(rgb).all() or rgb.max() <= 0:
        raise ValueError('Invalid Cycles render')
    return rgb


def calibration(scene, back):
    # Isolate a Lambertian back wall and check point power against E*rho/pi.
    mat = bpy.data.materials.new('Diffuse control')
    tree = mat.node_tree
    diffuse = tree.nodes.new('ShaderNodeBsdfDiffuse')
    diffuse.inputs['Color'].default_value = (*linear(WHITE), 1)
    diffuse.inputs['Roughness'].default_value = 0
    tree.links.new(diffuse.outputs[0], tree.nodes['Material Output'].inputs['Surface'])
    back.materials[0] = mat
    w, h = 128, 96
    image = render(scene, w, h, 16, 0)
    observed = image[h//2-4:h//2+4, w//2-4:w//2+4].mean()
    pitch = (EYE[2] + 2) * math.tan(.5 * FOV) * 2 / h
    x, y = np.meshgrid((np.arange(8) - 3.5) * pitch, (np.arange(8) - 3.5) * pitch)
    dz = LIGHT[2] + 2
    distance2 = x*x + (LIGHT[1] - EYE[1] - y)**2 + dz*dz
    expected = (linear(WHITE)[0] * INTENSITY * dz / (math.pi * distance2**1.5)).mean()
    print(f'Back wall, 8x8 patch: predicted {expected:.6f}, Cycles {observed:.6f}', flush=True)
    if not math.isclose(observed, expected, rel_tol=.03):
        raise ValueError('Check light normalization and linear readback')


def main():
    if not bpy.app.background:
        raise RuntimeError('Run the reference in a separate Blender --background process')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=Path(__file__).resolve().parents[3] / 'build/m891')
    parser.add_argument('--samples', type=int, default=512)
    args = parser.parse_args(sys.argv[sys.argv.index('--')+1:] if '--' in sys.argv else [])
    if not 1 <= args.samples <= 65536:
        parser.error('Expected 1 to 65536 samples')
    args.out.mkdir(parents=True, exist_ok=True)
    scene = setup()
    white = material('Neutral walls', WHITE)
    back = wall('Back', [(-2, 0, -2), (2, 0, -2), (2, 3.5, -2), (-2, 3.5, -2)], white)
    calibration(scene, back)
    back.materials[0] = white
    wall('Floor', [(-2, 0, -2), (-2, 0, 2), (2, 0, 2), (2, 0, -2)], white)
    wall('Ceiling', [(-2, 3.5, -2), (2, 3.5, -2), (2, 3.5, 2), (-2, 3.5, 2)], white)
    wall('Left', [(-2, 0, -2), (-2, 3.5, -2), (-2, 3.5, 2), (-2, 0, 2)], material('Red wall', (181, 47, 37)))
    wall('Right', [(2, 0, -2), (2, 0, 2), (2, 3.5, 2), (2, 3.5, -2)], material('Green wall', (47, 157, 72)))
    sphere((.88, .55, -.56), .55, material('Polished', (200, 200, 200), .16, 1))
    sphere((-1.11, .40, -1.05), .40, material('Rough', (200, 200, 200), .63, 1))
    red = material('Red sphere', (220, 32, 28))
    ball = sphere((-.52, .62, .48), .62, red)
    for label, mat in [('red', red), ('neutral', material('Neutral sphere', (220, 220, 220)))]:
        ball.data.materials[0] = mat
        prefix = args.out / ('cycles-' + label)
        rgb = render(scene, WIDTH, HEIGHT, args.samples, 8)
        rgb.tofile(prefix.with_suffix('.rgb32f'))
        fmt = scene.render.image_settings
        fmt.file_format = 'PNG'
        fmt.color_depth = '8'
        fmt.color_mode = 'RGB'
        bpy.data.images['Render Result'].save_render(str(prefix.with_suffix('.png')), scene=scene)
        print(f'{label}, {args.samples} spp, linear mean {rgb.mean(axis=(0, 1))}', flush=True)


if __name__ == '__main__':
    main()
