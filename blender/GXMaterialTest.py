"""Exercise GX integer combiner results in a rendered, editable material."""
import json
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

import bpy

sys.path.insert(0, sys.argv[sys.argv.index("--") + 1])

import chirp_io
from chirp_io import gx_material, gx_nodes

bpy.ops.wm.read_factory_settings(use_empty=True)
chirp_io.register()
bpy.ops.mesh.primitive_plane_add()
plane = bpy.context.object
scene = bpy.context.scene
scene.camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
scene.collection.objects.link(scene.camera)
scene.camera.location.z = 2
scene.camera.data.type = "ORTHO"
scene.camera.data.ortho_scale = 1
scene.render.engine = "CYCLES"
scene.cycles.samples = 1
scene.cycles.use_denoising = False
scene.render.film_transparent = True
scene.render.dither_intensity = 0
scene.view_settings.view_transform = "Raw"
scene.render.resolution_x = scene.render.resolution_y = 8
scene.render.resolution_percentage = 100

# Stage one stores -64 without clamping. Stage two reads its low byte as 192.
colors = json.loads(json.dumps(gx_nodes.DEFAULT_COLORS))
colors[4][0] = [64, 64, 64, 200]
color = ["Color_Prev", "Zero", "Zero", "Zero", "Sub", "Bias_0", "Scale_1", False, "TevReg_1"]
alpha = ["Zero", "Zero", "Zero", "Alpha_Prev", "Add", "Bias_0", "Scale_1", True, "TevReg_2"]
lookup = ["TexCoord_Null", "TexMap_Null", "ColorNull"]
stages = [[color, alpha, lookup, colors],
          [["Color_1", "Zero", "Zero", "Zero", "Add", "Bias_0", "Scale_1", True, "TevPrev"],
           ["Zero", "Zero", "Zero", "Alpha_2", "Add", "Bias_0", "Scale_1", True, "TevPrev"],
           lookup, colors]]
pixel = [True, True, False, "Back", ["Equal", 200, "And", "Always", 0],
         ["Blend", "One", "Zero", "Clear"]]
mat = chirp_io.MaterialRenderer().gx_material("Registers", ["Registers", stages, [], [], [], [], [], pixel],
                                              [None, None])
plane.data.materials.append(mat)
stage = next(n for n in mat.node_tree.nodes if n.get("chirm_stage") == 1)
links = len(mat.node_tree.links)
with TemporaryDirectory() as temp:
    def render(value):
        scene.render.filepath = str(Path(temp) / "probe.exr")
        scene.render.image_settings.file_format = "OPEN_EXR"
        bpy.ops.render.render(write_still=True)
        image = bpy.data.images.load(scene.render.filepath, check_existing=False)
        rgb, alpha = image.pixels[0], image.pixels[3]
        bpy.data.images.remove(image)
        expected = ((value / 255 + .055) / 1.055) ** 2.4 if value > 10 else value / (255 * 12.92)
        assert abs(rgb - expected) < .001 and abs(alpha - 1) < .001, (rgb, alpha, expected)

    render(192)
    stage.color_scale = "Scale_2"
    assert len(mat.node_tree.links) == links
    assert gx_material.material_row(mat)[1][1][0][6] == "Scale_2"
    render(255)
    stage.color_a = "Color_1"
    stage.color_b = "Color_One"
    stage.color_c = "Color_Half"
    stage.color_operation = "CompR8Greater"
    render(0)
    stage.color_b = "Zero"
    render(128)

# Read back channel lighting before TEV. Use two colored suns to distinguish
# accumulated scene lighting from a single lamp or a constant raster color.
light_mat = bpy.data.materials.new("Scene Lighting Probe")
light_mat.use_nodes = True
plane.data.materials[0] = light_mat
tree = light_mat.node_tree
tree.nodes.clear()
channels = [["ColorAlpha_0", "Register", "Register", 255, "Clamp", "Spot",
             [[0, 0, 0, 255]] * 2, [[255, 255, 255, 128]] * 2]]
rgb, alpha = gx_material.raster(tree, "ColorAlpha_0", channels)
native = bpy.app.version >= (5, 3, 0)
if native:
    light_mat["chirm_gx_material"] = json.dumps(["Probe", [], [], [], [], channels])
else:
    assert abs(alpha - 128 / 255) < 1e-6
emission = tree.nodes.new("ShaderNodeEmission")
tree.links.new(rgb, emission.inputs[0])
tree.links.new(emission.outputs[0], tree.nodes.new("ShaderNodeOutputMaterial").inputs[0])
scene.world = None
for name, color in (("Red", (1, 0, 0)), ("Green", (0, 1, 0))):
    lamp = bpy.data.lights.new(name, "SUN")
    lamp.color = color
    lamp.energy = 1
    scene.collection.objects.link(bpy.data.objects.new(name, lamp))

with TemporaryDirectory() as tmp:
    def probe():
        scene.render.filepath = str(Path(tmp) / "lit.exr")
        bpy.ops.render.render(write_still=True)
        image = bpy.data.images.load(scene.render.filepath, check_existing=False)
        pixel = tuple(image.pixels[:3])
        bpy.data.images.remove(image)
        return pixel

    scene.render.engine = "BLENDER_EEVEE" if bpy.app.version >= (5, 0, 0) else "BLENDER_EEVEE_NEXT"
    scene.eevee.taa_render_samples = 1
    if native:
        gx_material.gx_lights.sync(scene)
    r, g, b = probe()
    assert .25 < r < .4 and .25 < g < .4 and b < .001, (r, g, b)
    saved = str(Path(tmp) / "scene-lights.blend")
    bpy.ops.wm.save_as_mainfile(filepath=saved)
    bpy.ops.wm.open_mainfile(filepath=saved)
    scene = bpy.context.scene
    tree = bpy.data.materials["Scene Lighting Probe"].node_tree
    bpy.data.lights["Red"].energy = 0
    r, g, b = probe()
    assert r < .001 and g > .25 and b < .001, (r, g, b)
    bpy.data.lights["Green"].energy = 0
    assert max(probe()) < .001
    scene.render.engine = "CYCLES"
    fallback = probe()
    if native:
        assert max(fallback) < .001, fallback
    else:
        assert min(fallback) > .99, fallback

if native:
    from chirp_io import gx_lights

    # Measure evaluated corner attributes independently of the render engine.
    plane = bpy.data.objects["Plane"]
    lamp = bpy.data.lights["Red"]
    lamp.chirm_gx_light = "GX0"
    bpy.data.lights["Green"].chirm_gx_light = "GX1"
    channels[0][3] = 1
    rgb, _ = gx_material.raster(tree, "ColorAlpha_0", channels)
    name = rgb.node.attribute_name
    gx_lights.sync(scene)
    def sample():
        bpy.context.view_layer.update()
        mesh = plane.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
        return tuple(mesh.color_attributes[name].data[0].color)
    r, g, b, a = sample()
    assert r > .99 and max(g, b) < .001 and abs(a - 128/255) < .001, (r, g, b, a)
    lamp.chirm_distance = (2, 0, 0)
    r, g, b, a = sample()
    assert .49 < r < .51 and max(g, b) < .001, (r, g, b, a)
    bpy.data.objects["Red"].rotation_euler.x = 3.14159
    assert max(sample()[:3]) < .001
    assert bpy.ops.object.chirm_add_gx_light() == {"FINISHED"}
    point = bpy.context.object
    assert point.data.chirm_gx_light == "GX2"
    point.location = (-1, -1, 1)
    point.data.chirm_distance = (0, 0, 1)
    point.data.color = (0, 0, 1)
    channels[0][3] = 4
    rgb, _ = gx_material.raster(tree, "ColorAlpha_0", channels)
    name = rgb.node.attribute_name
    gx_lights.sync(scene)
    bpy.context.view_layer.update()
    mesh = plane.evaluated_get(bpy.context.evaluated_depsgraph_get()).data
    values = [v.color[2] for v in mesh.color_attributes[name].data]
    assert min(values) < .05 and max(values) > .99, values

channels[0][3] = 0
rgb, alpha = gx_material.raster(tree, "ColorAlpha_0", channels)
assert rgb == (1, 1, 1) and alpha == 128 / 255
chirp_io.unregister()
