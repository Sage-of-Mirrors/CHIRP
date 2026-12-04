import hashlib
import json

import bpy
from bpy.props import StringProperty
from bpy_extras.io_utils import ExportHelper
from pathlib import Path

from . import gx_lights
from .gx_nodes import GXTevStage, REGS, byte, calc, enum, layout_nodes, put, vector, xyz


def compare(tree, op, value, ref):
    op = enum("Compare", op)
    if op in (0, 7):
        return int(op == 7)
    if op in (2, 5):
        eq = calc(tree, "COMPARE", value, ref, .1)
        return eq if op == 2 else calc(tree, "SUBTRACT", 1, eq)
    test = calc(tree, "LESS_THAN" if op in (1, 6) else "GREATER_THAN", value, ref)
    return calc(tree, "SUBTRACT", 1, test) if op in (3, 6) else test


def alpha_pass(tree, value, state):
    a, ar, logic, b, br = state
    left, right = compare(tree, a, value, ar), compare(tree, b, value, br)
    op = logic if isinstance(logic, int) else ("And", "Or", "Xor", "Xnor").index(logic)
    if op < 2:
        return calc(tree, ("MINIMUM", "MAXIMUM")[op], left, right)
    equal = calc(tree, "COMPARE", left, right, .1)
    return equal if op == 3 else calc(tree, "SUBTRACT", 1, equal)


def display_channel(tree, x):
    # The EFB color is display encoded. Blender emission takes scene-linear RGB.
    v = calc(tree, "DIVIDE", byte(tree, x, True), 255)
    low = calc(tree, "DIVIDE", v, 12.92)
    high = calc(tree, "POWER", calc(tree, "DIVIDE", calc(tree, "ADD", v, .055), 1.055), 2.4)
    return calc(tree, "MULTIPLY_ADD", calc(tree, "GREATER_THAN", v, .04045),
                calc(tree, "SUBTRACT", high, low), low)


def output(tree, rgb, alpha, pixel):
    color = vector(tree, [display_channel(tree, c) for c in xyz(tree, rgb)])
    a = byte(tree, alpha, True)
    coverage = alpha_pass(tree, a, pixel[4])
    cull = pixel[3]
    if cull in (1, 2, 3, "Front", "Back", "All"):
        back = tree.nodes.new("ShaderNodeNewGeometry").outputs["Backfacing"]
        visible = (0 if cull in (3, "All") else back if cull in (1, "Front")
                   else calc(tree, "SUBTRACT", 1, back))
        coverage = calc(tree, "MULTIPLY", coverage, visible)
    mode, src, dst, _ = pixel[5]
    blend = mode in (1, "Blend")
    if blend and enum("BlendFactor", src) == 4:
        coverage = calc(tree, "MULTIPLY", coverage, calc(tree, "DIVIDE", a, 255))
    emission = tree.nodes.new("ShaderNodeEmission")
    put(tree, emission.inputs["Color"], color)
    transparent = tree.nodes.new("ShaderNodeBsdfTransparent")
    shaded = emission.outputs[0]
    if blend and enum("BlendFactor", dst) == 1:
        add = tree.nodes.new("ShaderNodeAddShader")
        put(tree, add.inputs[0], transparent.outputs[0])
        put(tree, add.inputs[1], shaded)
        shaded = add.outputs[0]
    mix = tree.nodes.new("ShaderNodeMixShader")
    put(tree, mix.inputs[0], coverage)
    put(tree, mix.inputs[1], transparent.outputs[0])
    put(tree, mix.inputs[2], shaded)
    return mix.outputs[0]


class GXPixelOutput(bpy.types.ShaderNodeCustomGroup):
    bl_idname = "ShaderNodeCHIRPGXPixelOutput"
    bl_label = "GX Pixel Output"

    def configure(self, pixel):
        key = ".CHIRP GX Pixel " + hashlib.sha256(json.dumps(pixel).encode()).hexdigest()[:24]
        group = bpy.data.node_groups.get(key)
        if group is None:
            group = bpy.data.node_groups.new(key, "ShaderNodeTree")
            for name, kind in (("RGB", "NodeSocketVector"), ("Alpha", "NodeSocketFloat")):
                group.interface.new_socket(name=name, in_out="INPUT", socket_type=kind)
            group.interface.new_socket(name="Surface", in_out="OUTPUT", socket_type="NodeSocketShader")
            inputs = group.nodes.new("NodeGroupInput").outputs
            shader = output(group, inputs["RGB"], inputs["Alpha"], pixel)
            put(group, group.nodes.new("NodeGroupOutput").inputs["Surface"], shader)
            layout_nodes(group)
        self.node_tree = group

    def init(self, context):
        self.configure([True, True, False, "Back", ["Always", 0, "And", "Always", 0],
                        ["Blend", "One", "Zero", "Clear"]])


def scene_lighting(tree, material, ambient):
    name = ".CHIRP GX Accumulated Diffuse"
    group = bpy.data.node_groups.get(name)
    if group is None:
        group = bpy.data.node_groups.new(name, "ShaderNodeTree")
        for label in ("Material RGB", "Ambient RGB"):
            group.interface.new_socket(name=label, in_out="INPUT", socket_type="NodeSocketVector")
        group.interface.new_socket(name="Raster RGB", in_out="OUTPUT", socket_type="NodeSocketVector")
        inputs = group.nodes.new("NodeGroupInput").outputs
        diffuse = group.nodes.new("ShaderNodeBsdfDiffuse")
        diffuse.inputs["Color"].default_value = (1, 1, 1, 1)
        light = group.nodes.new("ShaderNodeShaderToRGB")
        put(group, light.inputs["Shader"], diffuse.outputs[0])
        irradiance = xyz(group, light.outputs["Color"])
        ambient_rgb = xyz(group, inputs["Ambient RGB"])
        material_rgb = xyz(group, inputs["Material RGB"])
        result = []
        for direct, world, tint in zip(irradiance, ambient_rgb, material_rgb):
            factor = calc(group, "MINIMUM", calc(group, "ADD", direct, world), 1)
            # An opaque diffuse closure has alpha one in EEVEE, even in darkness.
            # Cycles drops the unsupported link and uses the destination default.
            factor = calc(group, "MULTIPLY_ADD", light.outputs["Alpha"],
                          calc(group, "SUBTRACT", factor, 1), 1)
            factor.node.inputs[0].default_value = 0.0
            result.append(calc(group, "MULTIPLY", tint, factor))
        put(group, group.nodes.new("NodeGroupOutput").inputs["Raster RGB"], vector(group, result))
        layout_nodes(group)

    node = tree.nodes.new("ShaderNodeGroup")
    node.node_tree = group
    node.label = "GX Raster Lighting"
    put(tree, node.inputs["Material RGB"], material)
    put(tree, node.inputs["Ambient RGB"], ambient)
    return node.outputs["Raster RGB"]


def raster(tree, channel, lights):
    idx = enum("ChannelId", channel)
    if idx >= 6:
        return (0, 0)
    rgba = [1, 1]
    vertex = None

    def source(selector, colors):
        nonlocal vertex
        if enum("ColorSrc", selector) == 1:
            if vertex is None:
                vertex = tree.nodes.new("ShaderNodeVertexColor")
                vertex.layer_name = f"Color{idx % 2}"
            return vertex.outputs["Color"], vertex.outputs["Alpha"]
        c = colors[idx % 2]
        return tuple(v / 255 for v in c[:3]), c[3] / 255

    for row in lights:
        chan = enum("ChannelId", row[0])
        if chan % 2 != idx % 2:
            continue
        rgb, alpha = source(row[2], row[7])
        if row[3] and gx_lights.supported():
            rgb, alpha = gx_lights.shader_attribute(tree, row)
        if chan in (0, 1, 4, 5):
            if row[3] and not gx_lights.supported():
                ambient, _ = source(row[1], row[6])
                rgb = scene_lighting(tree, rgb, ambient)
            rgba[0] = rgb
        if chan in (2, 3, 4, 5):
            rgba[1] = alpha
    return rgba


@bpy.app.handlers.persistent
def upgrade_lighting(_file=None):
    if not gx_lights.supported():
        return
    legacy = bpy.data.node_groups.get(".CHIRP GX Accumulated Diffuse")
    if legacy:
        for mat in bpy.data.materials:
            if not mat.is_editable or not mat.node_tree or "chirm_gx_material" not in mat:
                continue
            tree = mat.node_tree
            row = json.loads(mat["chirm_gx_material"])
            for node in list(tree.nodes):
                if node.type != "GROUP" or node.node_tree != legacy:
                    continue
                links = list(node.outputs["Raster RGB"].links)
                if not links or any("chirm_stage" not in l.to_node or l.to_socket.name != "Raster RGB" for l in links):
                    continue
                stages = [l.to_node for l in links]
                channel = row[1][stages[0]["chirm_stage"]][2][2]
                rgb, alpha = raster(tree, channel, row[5])
                for stage in stages:
                    put(tree, stage.inputs["Raster RGB"], rgb)
                    if not stage.inputs["Raster A"].is_linked:
                        put(tree, stage.inputs["Raster A"], alpha)
                rgb.node.location = node.location
                tree.nodes.remove(node)
    if bpy.context.scene:
        gx_lights.sync(bpy.context.scene)


def build(renderer, name, row, samples):
    if len(samples) != len(row[1]):
        raise ValueError("Expected one texture binding per GX stage")
    if row[6]:
        raise ValueError(f"{name}: indirect GX texture stages require an indirect coordinate provider")
    mat = bpy.data.materials.new(name)
    try:
        mat.use_nodes = True
        tree = mat.node_tree
        tree.nodes.clear()
        prev = None
        rasters = {}
        for i, (stage, sample) in enumerate(zip(row[1], samples)):
            node = tree.nodes.new(GXTevStage.bl_idname)
            node.configure(stage)
            node["chirm_stage"] = i
            node.label = f"GX TEV {i}   ·   {stage[2][1]}"
            for j, reg in enumerate(REGS):
                c = stage[3][4][j]
                put(tree, node.inputs[reg+" RGB"], prev.outputs[reg+" RGB"]
                    if prev else tuple(v/255 for v in c[:3]))
                put(tree, node.inputs[reg+" A"], prev.outputs[reg+" A"] if prev else c[3]/255)
            texture = (1, 1)
            if sample:
                tex = renderer.sample(tree, sample)
                texture = (tex, tex.node.outputs["Alpha"])
            channel = stage[2][2]
            if channel not in rasters:
                rasters[channel] = renderer.raster(tree, channel, row[5])
            ras = rasters[channel]
            for label, pair in (("Texture", texture), ("Raster", ras)):
                put(tree, node.inputs[label+" RGB"], pair[0])
                put(tree, node.inputs[label+" A"], pair[1])
            prev = node
        if prev is None:
            raise ValueError("GX material has no TEV stages")
        pixel = tree.nodes.new(GXPixelOutput.bl_idname)
        pixel.configure(row[7])
        put(tree, pixel.inputs["RGB"], prev.outputs["Result RGB"])
        put(tree, pixel.inputs["Alpha"], prev.outputs["Result A"])
        put(tree, tree.nodes.new("ShaderNodeOutputMaterial").inputs["Surface"], pixel.outputs["Surface"])
        mat["chirm_gx_material"] = json.dumps(row)
        layout_nodes(tree)
        return mat
    except Exception:
        bpy.data.materials.remove(mat)
        raise


def material_row(material):
    row = json.loads(material["chirm_gx_material"])
    stages = sorted((n for n in material.node_tree.nodes if n.bl_idname == GXTevStage.bl_idname),
                    key=lambda n: n.get("chirm_stage", -1))
    if [n.get("chirm_stage") for n in stages] != list(range(len(row[1]))):
        raise ValueError("GX stage order is incomplete")
    for n, stage in zip(stages, row[1]):
        stage[:2] = n.state()
        stage[3] = json.loads(n["stage_colors"])
    return row


class ExportGXMaterial(bpy.types.Operator, ExportHelper):
    bl_idname = "export_scene.chirm_gx_material"
    bl_label = "Export CHIRM GX Material"
    filename_ext = ".chirm"
    filter_glob: StringProperty(default="*.chirm", options={"HIDDEN"})

    @classmethod
    def poll(cls, context):
        m = context.active_object.active_material if context.active_object else None
        return m is not None and "chirm_gx_material" in m

    def execute(self, context):
        from . import model
        try:
            row = material_row(context.active_object.active_material)
            path = Path(self.filepath)
            source = path.read_text(encoding="utf8") if path.is_file() else "chirp_material\n"
            doc = model.parse_document(source)
            if doc["type"] != "chirp_material":
                raise ValueError("Choose a CHIRM material document")
            rows = model.rows(doc, "materials")
            if rows:
                idx = next((i for i, r in enumerate(rows) if r[0] == row[0]), None)
                if idx is None:
                    if len(rows) != 1:
                        raise ValueError("Choose a file containing the selected material")
                    idx = 0
                row[0] = rows[idx][0]
                rows[idx] = row
            else:
                rows = [row]
            text = model.write_sections(source, doc, {"materials": rows})
            model.parse_document(text)
            from tempfile import NamedTemporaryFile
            with NamedTemporaryFile(mode="w", encoding="utf8", dir=path.parent, delete=False) as f:
                f.write(text)
                tmp = Path(f.name)
            try:
                tmp.replace(path)
            finally:
                tmp.unlink(missing_ok=True)
            return {"FINISHED"}
        except (ValueError, OSError, RuntimeError) as e:
            self.report({"ERROR"}, str(e))
            return {"CANCELLED"}
