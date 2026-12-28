"""Blender background trial. Run from the folder containing oak.glb and hazel.glb."""
import bpy
import json
from pathlib import Path
from math import radians
from mathutils import Vector

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.world = bpy.data.worlds.new("Sky")
nodes = scene.world.node_tree
sky = nodes.nodes.new("ShaderNodeTexSky")
sky.sun_elevation = radians(33)
sky.sun_rotation = radians(225)
sky.sun_disc = False
nodes.links.new(sky.outputs[0], nodes.nodes.get("Background").inputs[0])
nodes.nodes.get("Background").inputs["Strength"].default_value = 0.35
print("SKY", sky.sky_type)

trees = {}
for name in ["oak", "hazel"]:
    bpy.ops.object.select_all(action="DESELECT")
    bpy.ops.import_scene.gltf(filepath=str(Path(name+".glb").resolve()), merge_vertices=False)
    obs = bpy.context.selected_objects
    meshes = [obj for obj in obs if obj.type == "MESH"]
    for obj in obs:
        if obj.parent is None:
            obj.location.x += -2.35 if name == "oak" else 4.25
    bpy.context.view_layer.update()
    bpy.ops.export_scene.gltf(filepath=str(Path(name+"-back.glb").resolve()),
                              use_selection=True, export_attributes=True,
                              export_format="GLB", export_yup=True)
    record = []
    for obj in meshes:
        mesh = obj.data
        mesh.calc_loop_triangles()
        record.append(dict(mesh=obj.name, triangles=len(mesh.loop_triangles),
                           vertices=len(mesh.vertices), dims=list(obj.dimensions),
                           attributes={a.name:a.data_type for a in mesh.attributes},
                           maps=len([n for n in obj.active_material.node_tree.nodes if n.type=="TEX_IMAGE"])))
    corners = [obj.matrix_world @ Vector(v) for obj in meshes for v in obj.bound_box]
    trees[name] = dict(meshes=record, min=[min(p[i] for p in corners) for i in range(3)],
                       max=[max(p[i] for p in corners) for i in range(3)])

Path("blender.json").write_text(json.dumps(trees, indent=2))

def finish(name, value, roughness, metal=0.0):
    mat = bpy.data.materials.new(name)
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (value, value, value, 1)
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metal
    bpy.context.object.data.materials.append(mat)

bpy.ops.mesh.primitive_plane_add(size=2000, location=(0, 0, 0))
finish("Ground", 0.19, 0.93)
bpy.ops.mesh.primitive_plane_add(size=1, location=(-0.6, -3, 0.5), rotation=(radians(90), 0, 0))
finish("Grey card", 0.18, 1.0)
for i, rough in enumerate([0.04, 0.25, 0.5, 0.75, 1.0]):
    bpy.ops.mesh.primitive_uv_sphere_add(radius=0.25, location=(0.45+0.65*i, -3, 0.25))
    bpy.ops.object.shade_smooth()
    finish("Roughness", 0.65, rough, 1 if i < 4 else 0)

bpy.ops.object.light_add(type="SUN")
sun = bpy.context.object
sun.rotation_euler = Vector((0.59, 0.59, -0.545)).to_track_quat("-Z", "Y").to_euler()
sun.data.energy = 5
sun.data.angle = radians(0.53)
bpy.ops.object.camera_add()
cam = scene.camera = bpy.context.object
scene.render.engine = "CYCLES"
prefs = bpy.context.preferences.addons["cycles"].preferences
prefs.compute_device_type = "OPTIX"
prefs.get_devices()
for dev in prefs.devices:
    dev.use = dev.type == "OPTIX"
scene.cycles.device = "GPU"
scene.cycles.samples = 24
scene.cycles.use_denoising = True
scene.cycles.transparent_max_bounces = 24
scene.view_settings.view_transform = "AgX"
scene.view_settings.exposure = -0.65
scene.render.resolution_x = 1440
scene.render.resolution_y = 900
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = "PNG"
scene.render.image_settings.color_mode = "RGB"

def render(name, eye, target, lens):
    cam.location = eye
    cam.rotation_euler = (Vector(target)-cam.location).to_track_quat("-Z","Y").to_euler()
    cam.data.lens = lens
    scene.render.filepath = str(Path(name+".png").resolve())
    bpy.ops.render.render(write_still=True)

render("trees", (-1, -24, 5), (-1, 0, 4.85), 41)
render("crown", (-0.85, -3.4, 1.65), (-2.35, 0, 3.1), 35)
