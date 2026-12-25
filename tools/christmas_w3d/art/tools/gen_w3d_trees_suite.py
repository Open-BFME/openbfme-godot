"""Original conifers for the W3D Christmas pack, exported as one cutout each.

    blender -b --python-exit-code 1 -P gen_w3d_trees_suite.py
    blender -b -P gen_w3d_trees_suite.py -- --preview LINEUP.png

Blender 5.3 and a system python3 with Pillow (only needed to regenerate art).
The pack builder reads the embedded images and does not run Blender.
"""
import argparse
import json
import random
import struct
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from math import cos, pi, sin, tau
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector


MODELS = Path(__file__).resolve().parents[1] / "assets" / "models"
UP = Vector((0, 0, 1))


@dataclass(frozen=True)
class Tree:
    kind: str
    seed: int
    snow: float
    radii: tuple
    garlands: tuple = ()
    star: bool = False


TREES = (
    Tree("spruce_tall", 191, .41, (3.1, 3, 2.8, 2.48, 2.04, 1.61, 1.24, .83, .51), (1, 4, 6), True),
    Tree("pine_stout", 413, .32, (3.7, 3.84, 3.39, 2.94, 2.58, 2.16, 1.55, .94, .61), (2, 5)),
    Tree("silver_fir", 761, .57, (2.78, 2.61, 2.46, 2.11, 1.91, 1.51, 1.13, .92, .64)),
    Tree("winter_frost", 547, .68, (3.1, 3.21, 2.95, 2.54, 2.25, 1.77, 1.35, .87, .52), (1, 4, 6)),
    Tree("cypress", 811, .32, (2.5, 2.66, 2.53, 2.24, 1.82, 1.26, .8)),
)


def polar(a, r=1, h=0):
    return Vector((r*cos(a), r*sin(a), h))


class Boughs:
    def __init__(self):
        self.xyz = []
        self.faces = []
        self.uv = []
        self.normals = []

    def panel(self, points, rect, normals):
        first = len(self.xyz)
        self.xyz.extend(points)
        self.normals.extend(v.normalized() for v in normals)
        left, top, right, bottom = rect
        self.uv.extend((x/1024, 1-y/512) for x, y in (
            (left, bottom), (right, bottom), (right, top), (left, top)))
        self.faces.extend(((first, first+1, first+2), (first, first+2, first+3)))

    def build(self, spec):
        rng = random.Random(spec.seed)
        # Trunk and spire. Bough length and tip height vary independently inside
        # a tier. Fold some sprays on the main vein to let the outer twigs droop.
        cypress = spec.kind == "cypress"
        for i in range(6):
            a, b = i*tau/6, (i+1)*tau/6
            self.panel([polar(a, .26), polar(b, .26), polar(b, .046, 9.6), polar(a, .046, 9.6)],
                       (784, 12, 1010, 371), [polar(a), polar(b), polar(b), polar(a)])
        for tier, r in enumerate(spec.radii):
            z = 1.24 + tier*1.12 if cypress else 1.43 + tier*.92
            phase = tier*2.4 + rng.uniform(-.18, .18)
            count = 5 if cypress else (8, 8, 7, 7, 6, 6, 5, 5, 5)[tier]
            for i in range(count):
                a = phase + i*tau/count + rng.uniform(-.12, .12)
                w = r * rng.uniform(.40, .54) + .14
                length = r * rng.uniform(.84, 1.12)
                drop = rng.uniform(.32, .6) * r + .26
                tip = polar(a, length, z+rng.uniform(-.34, .34))
                base = polar(a, .03, z+drop)
                x = 256*rng.randrange(3)
                if cypress or (tier+i)%3 != 0:
                    # Blend broad, tilted sprays between finer folded ones.
                    if cypress:
                        base = polar(a, r*.25, z-.94)
                        tip = polar(a, length*.78, z+2.45)
                        w *= 1.38
                    elif tier == 8:
                        base = polar(a, 0, z+drop+.25)
                        tip = polar(a, length*1.33, z-.42)
                        w *= 1.31
                    edge = polar(a+pi/2, w*1.08, w*rng.uniform(-.41, .41))
                    n, e = polar(a-.43, 1, .72), polar(a+.42, 1, .72)
                    self.panel([base-edge*.71, base+edge*.71, tip+edge, tip-edge],
                               (x+2, 1, x+254, 382), [n, e, e, n])
                    continue
                for side in (-1, 1):
                    edge = polar(a+pi/2, w*side, -w*rng.uniform(.31, .67))
                    bend = polar(a, -.12*length, rng.uniform(-.18, .12))
                    # Normals follow the crown, not each flat cutout.
                    n = polar(a, .72, .84)
                    e = polar(a+side*.44, 1, .58)
                    self.panel([base, base+edge*.77, tip+edge+bend, tip],
                               (x+128, 1, x+128+126*side, 382), [n, e, e, n])
            if tier in spec.garlands:
                for i in range(7):
                    a, b = phase + i*tau/7, phase + (i+1)*tau/7
                    p = polar(a, r*.873, z+.36)
                    q = polar(b, r*.873, z+.36)
                    h = UP * (.33*r+.16)
                    x = 384*(i%2)
                    self.panel([p-h, q-h, q+h*.09, p+h*.09], (x+7, 386, x+377, 509), [UP]*4)
        for i in range(3):
            ax = polar(pi*i/3)
            b = UP*7.63
            p = UP*10
            self.panel([b-ax*.79, b+ax*.79, p+ax*.38, p-ax*.38], (257, 1, 510, 382),
                       [ax+UP, -ax+UP, UP, UP])
        if spec.star:
            for i in range(2):
                ax = polar(pi*i/2+.21, .408)
                p, q = UP*9.66, UP*10.53
                self.panel([p-ax, p+ax, q+ax, q-ax], (784, 387, 910, 511), [UP]*4)
        return self

    def create(self, name, palette):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.xyz, [], self.faces)
        mesh.update()
        uv = mesh.uv_layers.new()
        for loop in mesh.loops:
            uv.data[loop.index].uv = self.uv[loop.vertex_index]
        for face in mesh.polygons:
            face.use_smooth = True
        mesh.normals_split_custom_set_from_vertices(self.normals)
        obj = bpy.data.objects.new(name, mesh)
        bpy.context.scene.collection.objects.link(obj)
        mat = bpy.data.materials.new("Winter boughs")
        nodes, links = mat.node_tree.nodes, mat.node_tree.links
        tex = nodes.new("ShaderNodeTexImage")
        tex.image = bpy.data.images.load(str(palette))
        bsdf = nodes["Principled BSDF"].inputs
        bsdf["Roughness"].default_value = .95
        threshold = nodes.new("ShaderNodeMath")
        threshold.operation = 'GREATER_THAN'
        threshold.inputs[1].default_value = .375
        links.new(tex.outputs["Color"], bsdf["Base Color"])
        links.new(tex.outputs["Alpha"], threshold.inputs[0])
        links.new(threshold.outputs[0], bsdf["Alpha"])
        mesh.materials.append(mat)


def generate(spec, output):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    path = output / f"w3d_tree_{spec.kind}.glb"
    with tempfile.TemporaryDirectory() as tmp:
        palette = Path(tmp) / "Evergreen.png"
        subprocess.run(["python3", str(Path(__file__).with_name("tree_palette.py")), str(palette),
                        str(spec.snow), spec.kind], check=True)
        model = Boughs().build(spec)
        model.create(spec.kind, palette)
        bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', export_yup=True,
                                  export_cameras=False, export_lights=False, export_animations=False)
    data = path.read_bytes()
    doc = json.loads(data[20:20+struct.unpack_from("<I", data, 12)[0]])
    material, = doc["materials"]
    mesh, = doc["meshes"]
    prim, = mesh["primitives"]
    assert material["alphaMode"] == "MASK" and material["doubleSided"]
    assert len(doc["images"]) == 1 and "bufferView" in doc["images"][0]
    assert doc["accessors"][prim["indices"]]["count"] == len(model.faces)*3
    print(spec.kind, len(model.faces), "triangles", path)
    return path


def rgb(code):
    return np.array(tuple(bytes.fromhex(code)), dtype=float)


def linear(code):
    c = rgb(code) / 255
    return (*np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055)**2.4), 1.0)


def preview(paths, output, width=3200, samples=16):
    """Render the exported meshes at a common scale, in their original order."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    spacing = 7.16
    span = spacing*len(paths)
    for i, path in enumerate(paths):
        bpy.ops.import_scene.gltf(filepath=str(path))
        obj, = bpy.context.selected_objects
        obj.location.x = (i - (len(paths)-1)/2)*spacing
        obj.rotation_mode = 'XYZ'
        obj.rotation_euler.z = (-.21, .21, -.22, -.28, .19)[i]

    scene.render.engine = 'CYCLES'
    scene.cycles.samples = samples
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 4
    scene.cycles.diffuse_bounces = 2
    scene.render.resolution_x = width
    scene.render.resolution_y = round(width*12.65/span)
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGB'
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.exposure = -.49
    scene.view_settings.look = 'AgX - Medium High Contrast'
    scene.world = bpy.data.worlds.new("Winter sky")
    sky = scene.world.node_tree.nodes["Background"].inputs
    sky["Color"].default_value = linear("B3D3FF")
    sky["Strength"].default_value = .42

    camera = bpy.data.objects.new("Lineup", bpy.data.cameras.new("Camera"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = 'ORTHO'
    camera.data.ortho_scale = max(span, 12.65)
    target = UP*4.95
    camera.location = target + Vector((0, -40, 10))
    camera.rotation_euler = (target - camera.location).to_track_quat('-Z', 'Y').to_euler()

    def softbox(x, y, z, power, size, color):
        light = bpy.data.lights.new("Softbox", 'AREA')
        light.shape = 'DISK'
        light.size = size
        light.color = color
        light.energy = power
        obj = bpy.data.objects.new("Softbox", light)
        obj.location = Vector((x, y, z))
        obj.rotation_euler = (target - obj.location).to_track_quat('-Z', 'Y').to_euler()
        scene.collection.objects.link(obj)

    for x in (-13, 0, 13):
        softbox(x-6, -9, 14, 1460, 7, (1, .85, .68))
        softbox(x+4, 4, 12, 1820, 5, (.45, .69, 1))
        softbox(x+5, -9, 6, 385, 5, (.72, .89, 1))

    # A curved cyclorama fades from cold ground to midnight blue velvet.
    profile = [(-30, 0), (3.5, 0)] + [
        (3.5 + 4*sin(i*pi/24), 4 - 4*cos(i*pi/24)) for i in range(1, 13)] + [(7.5, 30)]
    backdrop = bpy.data.meshes.new("Winter studio")
    backdrop.from_pydata([(x, y, z) for y, z in profile for x in (-40, 40)], [],
                         [(i, i+1, i+3, i+2) for i in range(0, 2*len(profile)-2, 2)])
    backdrop.shade_smooth()
    scene.collection.objects.link(bpy.data.objects.new("Backdrop", backdrop))
    floor = bpy.data.materials.new("Blue hour")
    backdrop.materials.append(floor)
    nodes, links = floor.node_tree.nodes, floor.node_tree.links
    surface = nodes["Principled BSDF"].inputs
    surface["Roughness"].default_value = 1
    surface["Specular IOR Level"].default_value = .06
    pos = nodes.new("ShaderNodeNewGeometry")
    axes = nodes.new("ShaderNodeSeparateXYZ")
    blend = nodes.new("ShaderNodeMapRange")
    blend.inputs["From Max"].default_value = 7
    shade = nodes.new("ShaderNodeValToRGB")
    shade.color_ramp.elements[0].color = linear("7396B4")
    shade.color_ramp.elements.new(.17).color = linear("2E5175")
    shade.color_ramp.elements[-1].color = linear("091B37")
    links.new(pos.outputs["Position"], axes.inputs[0])
    links.new(axes.outputs["Z"], blend.inputs[0])
    links.new(blend.outputs[0], shade.inputs[0])
    links.new(shade.outputs[0], surface["Base Color"])

    comp = bpy.data.node_groups.new("Starlight", 'CompositorNodeTree')
    scene.compositor_effects.new("Bloom").node_group = comp
    comp.interface.new_socket(name="Image", in_out='OUTPUT', socket_type='NodeSocketColor')
    source = comp.nodes.new("CompositorNodeRLayers")
    glow = comp.nodes.new("CompositorNodeGlare")
    glow.inputs["Type"].default_value = 'Fog Glow'
    glow.inputs["Quality"].default_value = 'High'
    glow.inputs["Size"].default_value = .59
    glow.inputs["Threshold"].default_value = 1.45
    glow.inputs["Strength"].default_value = 2.25
    out = comp.nodes.new("NodeGroupOutput")
    comp.links.new(source.outputs["Image"], glow.inputs["Image"])
    comp.links.new(glow.outputs["Image"], out.inputs["Image"])
    output.parent.mkdir(parents=True, exist_ok=True)
    scene.render.filepath = str(output.resolve())
    bpy.ops.render.render(write_still=True)

    # Cycles writes wall-clock timestamps and per-layer timings even without
    # a visible stamp. Keep the PNG pixels, colour profile and resolution.
    png = output.read_bytes()
    clean = bytearray(png[:8])
    offset = 8
    while offset < len(png):
        size, kind = struct.unpack_from(">I4s", png, offset)
        end = offset + size + 12
        if kind not in (b"tEXt", b"iTXt", b"zTXt", b"tIME"):
            clean.extend(png[offset:end])
        offset = end
    output.write_bytes(clean)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview", type=Path)
    parser.add_argument("--out", type=Path, default=MODELS)
    parser.add_argument("--only", choices=[spec.kind for spec in TREES])
    args = parser.parse_args(sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else [])
    args.out.mkdir(exist_ok=True, parents=True)
    paths = [generate(t, args.out) for t in TREES if args.only in (None, t.kind)]
    if args.preview:
        preview(paths, args.preview)


if __name__ == "__main__":
    main()
