"""Evaluate GX channel lighting on face corners before Blender interpolates raster color."""
import hashlib
import json
import math

import bpy
from bpy.props import EnumProperty, FloatProperty, FloatVectorProperty

from .gx_nodes import calc, enum, layout_nodes, put, vector, xyz

SLOTS = [("SCENE", "Scene Light", "Use Blender color and power", 0)]
SLOTS += [(f"GX{i}", f"GX Light {i}", f"Use GX light mask bit {i}", i + 1) for i in range(8)]
MODIFIER = "CHIRP GX Vertex Lighting"


def supported():
    return bpy.app.version >= (5, 3, 0)


def attribute_name(row):
    digest = hashlib.sha256(json.dumps(row).encode()).hexdigest()[:16]
    return "chirm_gx_light_" + digest


def shader_attribute(tree, row):
    node = tree.nodes.new("ShaderNodeAttribute")
    node.label = "GX Raster Lighting"
    node.attribute_name = attribute_name(row)
    node["chirm_light_channel"] = json.dumps(row)
    return node.outputs["Color"], node.outputs["Alpha"]


def node(tree, kind, *args):
    n = tree.nodes.new(kind)
    for socket, value in zip(n.inputs, args):
        put(tree, socket, value)
    return n.outputs[0]


def vec(tree, op, a, b=None):
    n = tree.nodes.new("ShaderNodeVectorMath")
    n.operation = op
    put(tree, n.inputs[0], a)
    if b is not None:
        put(tree, n.inputs["Scale"] if op == "SCALE" else n.inputs[1], b)
    return n.outputs["Value" if op in ("DOT_PRODUCT", "LENGTH") else "Vector"]


def lamp_value(tree, lamp, path):
    n = tree.nodes.new("ShaderNodeValue")
    n.label = f"{lamp.name} {path}"
    driver = n.outputs[0].driver_add("default_value").driver
    driver.type = "AVERAGE"
    var = driver.variables.new()
    target = var.targets[0]
    target.id_type = "LIGHT"
    target.id = lamp
    target.data_path = path
    return n.outputs[0]


def polynomial(tree, coefficients, x):
    a, b, c = coefficients
    return calc(tree, "MULTIPLY_ADD", calc(tree, "MULTIPLY_ADD", c, x, b), x, a)


def light_fields(tree, obj, position):
    lamp = obj.data
    info = tree.nodes.new("GeometryNodeObjectInfo")
    info.inputs["Object"].default_value = obj
    axis = node(tree, "FunctionNodeTransformDirection", (0, 0, 1), info.outputs["Transform"])
    axis = vec(tree, "NORMALIZE", axis)
    delta = vec(tree, "SUBTRACT", info.outputs["Location"], position)
    distance = vec(tree, "LENGTH", delta)
    direction = axis if lamp.type == "SUN" else vec(tree, "NORMALIZE", delta)
    slot = lamp.chirm_gx_light
    color = [lamp_value(tree, lamp, f"color[{i}]") for i in range(3)]
    if slot != "SCENE":
        rgba = [*color, lamp_value(tree, lamp, "chirm_light_alpha")]
        angular = [lamp_value(tree, lamp, f"chirm_cosine[{i}]") for i in range(3)]
        radial = [lamp_value(tree, lamp, f"chirm_distance[{i}]") for i in range(3)]
        return direction, axis, distance, rgba, angular, radial
    # Map ordinary Blender lamps into preview intensity. Explicit GX slots use
    # the light's RGBA and GX coefficients directly, independent of wattage.
    energy = lamp_value(tree, lamp, "energy")
    strength = calc(tree, "DIVIDE", energy, math.pi if lamp.type == "SUN" else 4 * math.pi**2)
    if lamp.type != "SUN":
        strength = calc(tree, "DIVIDE", strength, calc(tree, "MAXIMUM", calc(tree, "MULTIPLY", distance, distance), .0001))
    if lamp.type == "SPOT":
        cosine = vec(tree, "DOT_PRODUCT", direction, axis)
        width = calc(tree, "MULTIPLY", .5, lamp_value(tree, lamp, "spot_size"))
        outer = calc(tree, "COSINE", width)
        blend = calc(tree, "MULTIPLY", calc(tree, "SUBTRACT", 1, outer), lamp_value(tree, lamp, "spot_blend"))
        ramp = calc(tree, "DIVIDE", calc(tree, "SUBTRACT", cosine, outer), calc(tree, "MAXIMUM", blend, .00001))
        strength = calc(tree, "MULTIPLY", strength, calc(tree, "MINIMUM", 1, calc(tree, "MAXIMUM", 0, ramp)))
    return direction, axis, distance, [calc(tree, "MULTIPLY", c, strength) for c in (*color, 1)], None, None


def channel_color(tree, row, normal, lamps):
    idx = enum("ChannelId", row[0]) % 2
    vertex = tree.nodes.new("GeometryNodeInputNamedAttribute")
    vertex.data_type = "FLOAT_COLOR"
    vertex.inputs["Name"].default_value = f"Color{idx}"
    separate = tree.nodes.new("FunctionNodeSeparateColor")
    put(tree, separate.inputs[0], vertex.outputs["Attribute"])
    def source(selector, registers):
        if enum("ColorSrc", selector) == 1:
            return [calc(tree, "ROUND", calc(tree, "MULTIPLY", v, 255)) for v in separate.outputs]
        return list(registers[idx])

    accum = source(row[1], row[6])
    material = source(row[2], row[7])
    diffuse = ("None", "Sign", "Clamp").index(row[4]) if isinstance(row[4], str) else row[4]
    attenuation = ("Spec", "Spot", "None").index(row[5]) if isinstance(row[5], str) else row[5]
    for slot, (direction, axis, distance, color, angular, radial) in lamps:
        if slot and not (row[3] & (1 << (slot - 1))):
            continue
        cosine = vec(tree, "DOT_PRODUCT", normal, direction)
        factor = 1 if diffuse == 0 else cosine if diffuse == 1 else calc(tree, "MAXIMUM", 0, cosine)
        if angular is not None and attenuation != 2:
            if attenuation == 1:
                x = calc(tree, "MAXIMUM", 0, vec(tree, "DOT_PRODUCT", direction, axis))
                denom = polynomial(tree, radial, distance)
            else:
                x = calc(tree, "MAXIMUM", 0, vec(tree, "DOT_PRODUCT", normal, axis))
                x = calc(tree, "MULTIPLY", x, calc(tree, "COMPARE", calc(tree, "LESS_THAN", cosine, 0), 0, .25))
                coeffs = xyz(tree, vec(tree, "NORMALIZE", vector(tree, radial))) if diffuse else radial
                denom = polynomial(tree, coeffs, x)
            attenuation_value = calc(tree, "DIVIDE", calc(tree, "MAXIMUM", 0, polynomial(tree, angular, x)), denom)
            factor = calc(tree, "MULTIPLY", factor, attenuation_value)
        for i, component in enumerate(color):
            byte = calc(tree, "MULTIPLY", component, 255)
            if slot:
                byte = calc(tree, "ROUND", byte)
            contribution = calc(tree, "ROUND", calc(tree, "MULTIPLY", byte, factor))
            accum[i] = calc(tree, "ADD", accum[i], contribution)
    out = tree.nodes.new("FunctionNodeCombineColor")
    for i, (value, tint) in enumerate(zip(accum, material)):
        value = calc(tree, "MINIMUM", 255, calc(tree, "MAXIMUM", 0, value))
        expanded = calc(tree, "ADD", value, calc(tree, "GREATER_THAN", value, 127))
        byte = calc(tree, "FLOOR", calc(tree, "DIVIDE", calc(tree, "MULTIPLY", tint, expanded), 256))
        put(tree, out.inputs[i], calc(tree, "DIVIDE", byte, 255))
    return out.outputs[0]


def build_group(rows, lights):
    tree = bpy.data.node_groups.new(MODIFIER, "GeometryNodeTree")
    tree.interface.new_socket(name="Geometry", in_out="INPUT", socket_type="NodeSocketGeometry")
    tree.interface.new_socket(name="Geometry", in_out="OUTPUT", socket_type="NodeSocketGeometry")
    geometry = tree.nodes.new("NodeGroupInput").outputs[0]
    transform = tree.nodes.new("GeometryNodeObjectInfo")
    put(tree, transform.inputs["Object"], tree.nodes.new("GeometryNodeSelfObject").outputs[0])
    matrix = transform.outputs["Transform"]
    position = node(tree, "FunctionNodeTransformPoint", node(tree, "GeometryNodeInputPosition"), matrix)
    inverse = node(tree, "FunctionNodeInvertMatrix", matrix)
    normals = node(tree, "FunctionNodeTransposeMatrix", inverse)
    normal = vec(tree, "NORMALIZE", node(tree, "FunctionNodeTransformDirection", node(tree, "GeometryNodeInputNormal"), normals))
    lamps = [(slot, light_fields(tree, ob, position)) for ob, slot in lights]
    for name, row in rows.items():
        store = tree.nodes.new("GeometryNodeStoreNamedAttribute")
        store.domain = "CORNER"
        store.data_type = "FLOAT_COLOR"
        store.inputs["Name"].default_value = name
        put(tree, store.inputs["Geometry"], geometry)
        put(tree, store.inputs["Value"], channel_color(tree, row, normal, lamps))
        geometry = store.outputs[0]
    put(tree, tree.nodes.new("NodeGroupOutput").inputs[0], geometry)
    layout_nodes(tree)
    return tree


def configure(obj, lights, mod):
    rows = {}
    for slot in obj.material_slots:
        m = slot.material
        if m and m.node_tree:
            for n in m.node_tree.nodes:
                if "chirm_light_channel" in n:
                    rows[n.attribute_name] = json.loads(n["chirm_light_channel"])
    if not rows:
        if mod:
            obj.modifiers.remove(mod)
        return
    signature = json.dumps([sorted(rows), [(o.session_uid, o.data.session_uid, o.data.type, s) for o, s in lights]])
    if mod and mod.node_group and mod.node_group.get("chirm_light_signature") == signature:
        return
    group = next((g for g in bpy.data.node_groups if g.get("chirm_light_signature") == signature), None)
    if group is None:
        group = build_group(rows, lights)
        group["chirm_light_signature"] = signature
    if mod is None:
        mod = obj.modifiers.new(MODIFIER, "NODES")
    old = mod.node_group
    mod.node_group = group
    if old and old.users == 0 and "chirm_light_signature" in old:
        bpy.data.node_groups.remove(old)


@bpy.app.handlers.persistent
def sync(scene, depsgraph=None):
    if not supported() or (depsgraph and depsgraph.mode == "RENDER"):
        return
    if depsgraph and not any(depsgraph.id_type_updated(t) for t in ("LIGHT", "OBJECT", "MESH", "MATERIAL", "COLLECTION", "SCENE", "NODETREE")):
        return
    scene = scene.original
    lights = []
    for obj in scene.objects:
        if obj.type == "LIGHT" and not obj.hide_render and not obj.hide_viewport:
            slot = obj.data.chirm_gx_light
            lights.append((obj, 0 if slot == "SCENE" else int(slot[2:]) + 1))
    for obj in scene.objects:
        if obj.type != "MESH" or not obj.is_editable:
            continue
        mod = next((m for m in obj.modifiers if m.type == "NODES" and m.node_group
                    and "chirm_light_signature" in m.node_group), None)
        if mod or any(s.material and "chirm_gx_material" in s.material for s in obj.material_slots):
            configure(obj, lights, mod)


class AddGXLight(bpy.types.Operator):
    bl_idname = "object.chirm_add_gx_light"
    bl_label = "GX Light"
    bl_description = "Add a Blender point light assigned to the first available GX slot"
    bl_options = {"REGISTER", "UNDO"}

    def execute(self, context):
        used = {ob.data.chirm_gx_light for ob in context.scene.objects if ob.type == "LIGHT"}
        slot = next((i for i in range(8) if f"GX{i}" not in used), None)
        if slot is None:
            self.report({"ERROR"}, "All eight GX light slots are assigned in this scene")
            return {"CANCELLED"}
        bpy.ops.object.light_add(type="POINT", location=context.scene.cursor.location)
        obj = context.object
        obj.name = obj.data.name = f"GX Light {slot}"
        obj.data.chirm_gx_light = f"GX{slot}"
        return {"FINISHED"}


def draw_add(self, context):
    self.layout.operator(AddGXLight.bl_idname, icon="LIGHT_POINT")


def draw_slot(self, context):
    light = context.light
    self.layout.prop(light, "chirm_gx_light", text="GX Slot")
    if light.chirm_gx_light != "SCENE":
        for prop in ("chirm_light_alpha", "chirm_cosine", "chirm_distance"):
            self.layout.prop(light, prop)


def update_light(light, context):
    light.update_tag()


def register():
    if supported():
        bpy.types.Light.chirm_gx_light = EnumProperty(name="GX Slot", items=SLOTS, update=update_light)
        bpy.types.Light.chirm_light_alpha = FloatProperty(name="GX Alpha", min=0, max=1, default=1, update=update_light)
        bpy.types.Light.chirm_cosine = FloatVectorProperty(name="GX Cosine Attenuation", default=(1, 0, 0), update=update_light)
        bpy.types.Light.chirm_distance = FloatVectorProperty(name="GX Distance Attenuation", default=(1, 0, 0), update=update_light)
        bpy.utils.register_class(AddGXLight)
        bpy.types.VIEW3D_MT_light_add.append(draw_add)
        bpy.types.DATA_PT_EEVEE_light.append(draw_slot)
        bpy.app.handlers.depsgraph_update_post.append(sync)


def unregister():
    if supported():
        bpy.app.handlers.depsgraph_update_post.remove(sync)
        bpy.types.DATA_PT_EEVEE_light.remove(draw_slot)
        bpy.types.VIEW3D_MT_light_add.remove(draw_add)
        bpy.utils.unregister_class(AddGXLight)
        for prop in ("chirm_gx_light", "chirm_light_alpha", "chirm_cosine", "chirm_distance"):
            delattr(bpy.types.Light, prop)
