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
chirp_io.unregister()
