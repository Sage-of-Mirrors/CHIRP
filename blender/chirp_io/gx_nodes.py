"""Editable GX TEV stages compiled to shader groups understood by Cycles and EEVEE."""
import hashlib
import json
from pathlib import Path

import bpy
from bpy.props import BoolProperty, EnumProperty

ENUMS = json.loads(Path(__file__).with_name("gx_enums.json").read_text())
REGS = ("Previous", "Reg 0", "Reg 1", "Reg 2")
FIELDS = ("a", "b", "c", "d", "operation", "bias", "scale", "clamp", "destination")
ENUM_TYPES = ("TevOp", "TevBias", "TevScale", None, "TevRegId")


def enum(table, value):
    return ENUMS[table][value] if isinstance(value, str) else value


def spelling(table, value):
    if isinstance(value, str):
        return value
    return next(k for k, v in ENUMS[table].items() if v == value)


def put(tree, socket, value):
    if isinstance(value, bpy.types.NodeSocket):
        tree.links.new(value, socket)
    else:
        if socket.type == "VECTOR" and isinstance(value, (float, int)):
            value = (value,) * 3
        socket.default_value = value


def calc(tree, operation, *args):
    node = tree.nodes.new("ShaderNodeMath")
    node.operation = operation
    for sock, val in zip(node.inputs, args):
        put(tree, sock, val)
    return node.outputs[0]


def xyz(tree, vec):
    if isinstance(vec, (list, tuple)):
        return list(vec[:3])
    if isinstance(vec, (int, float)) or vec.type == "VALUE":
        return [vec] * 3
    node = tree.nodes.new("ShaderNodeSeparateXYZ")
    put(tree, node.inputs[0], vec)
    return list(node.outputs)


def vector(tree, values):
    if all(isinstance(x, (int, float)) for x in values):
        return tuple(values)
    node = tree.nodes.new("ShaderNodeCombineXYZ")
    for sock, val in zip(node.inputs, values):
        put(tree, sock, val)
    return node.outputs[0]


def layout_nodes(tree):
    """Lay out the shader DAG, including independent register paths."""
    deps = {n: [] for n in tree.nodes}
    for link in tree.links:
        deps[link.to_node].append(link.from_node)
    depths, heights = {}, {}

    def depth(node):
        if node not in depths:
            depths[node] = max((depth(n)+1 for n in deps[node]), default=0)
        return depths[node]
    for node in tree.nodes:
        col = depth(node)
        node.location = (col * 245, -heights.get(col, 0))
        heights[col] = heights.get(col, 0) + 115 + 23 * (len(node.inputs) + len(node.outputs))


def byte(tree, x, wrap):
    quantized = calc(tree, "FLOOR", calc(tree, "MULTIPLY_ADD", x, 255, .5))
    return calc(tree, "FLOORED_MODULO", quantized, 256) if wrap else quantized


def matrix_coordinates(tree, coordinate, *, channel, matrix, project):
    """Evaluate a GX texture matrix in its unflipped source coordinate space."""
    if channel in ("Position", "Normal"):
        transform = tree.nodes.new("ShaderNodeVectorTransform")
        transform.vector_type = "POINT" if channel == "Position" else "NORMAL"
        transform.convert_from = "WORLD"
        transform.convert_to = "OBJECT"
        put(tree, transform.inputs[0], coordinate)
        source = xyz(tree, transform.outputs[0])
    else:
        s, t, _ = xyz(tree, coordinate)
        source = [s, calc(tree, "SUBTRACT", 1, t), 1]

    def dot(row):
        value = row[3]
        for weight, component in zip(row, source):
            if weight:
                value = calc(tree, "MULTIPLY_ADD", weight, component, value)
        return value

    u, v = dot(matrix[:4]), dot(matrix[4:8])
    if project:
        q = dot(matrix[8:])
        u = calc(tree, "DIVIDE", u, q)
        v = calc(tree, "DIVIDE", v, q)
    return vector(tree, [u, calc(tree, "SUBTRACT", 1, v), 0])


def combiner(tree, args, operation, bias, scale, clamp, compare):
    a, b, c, d = args
    if operation >= 8:
        result = calc(tree, "MULTIPLY_ADD", compare, c, d)
    else:
        factor = calc(tree, "ADD", c, calc(tree, "GREATER_THAN", c, 127))
        lerp = calc(tree, "MULTIPLY_ADD", calc(tree, "SUBTRACT", b, a), factor,
                    calc(tree, "MULTIPLY", a, 256))
        factor = (1, 2, 4, 1)[scale]
        rounded = calc(tree, "MULTIPLY_ADD", lerp, factor,
                       0 if scale == 3 else (127 if operation else 128))
        term = calc(tree, "FLOOR", calc(tree, "DIVIDE", rounded, 256))
        dest = calc(tree, "MULTIPLY", calc(tree, "ADD", d, (0, 128, -128)[bias]), factor)
        result = calc(tree, "SUBTRACT" if operation else "ADD", dest, term)
        if scale == 3:
            result = calc(tree, "FLOOR", calc(tree, "MULTIPLY", result, .5))
    return calc(tree, "DIVIDE", calc(tree, "MINIMUM", 255 if clamp else 1023,
                calc(tree, "MAXIMUM", 0 if clamp else -1024, result)), 255)


def compare(tree, op, a, b):
    if op < 8:
        return [0] * 3

    def test(x, y):
        return calc(tree, "COMPARE", x, y, .1) if op & 1 else calc(tree, "GREATER_THAN", x, y)
    if op >= 14:
        return [test(x, y) for x, y in zip(a, b)]

    def packed(v):
        k = v[0]
        for n in range(1, (op-8)//2+1):
            k = calc(tree, "MULTIPLY_ADD", v[n], 256**n, k)
        return k
    return [test(packed(a), packed(b))] * 3


def konst(code, colors, alpha):
    if code < 8:
        return ((255 if code == 0 else 256-32*code)/255.,) * 3
    if 12 <= code < 16 and not alpha:
        return tuple(x / 255 for x in colors[code-12][:3])
    if 16 <= code < 32:
        return (colors[code % 4][(code-16)//4] / 255.,) * 3
    raise ValueError(f"Invalid GX konst selector {code}")


def swizzle(tree, rgba, order):
    channels = xyz(tree, rgba[0]) + [rgba[1]]
    v = [channels[enum("TevColorChan", i)] for i in order]
    return vector(tree, v[:3]), v[3]


def build_stage(tree, state):
    color, alpha, settings = state
    for direction, names in (("INPUT", (*REGS, "Texture", "Raster")), ("OUTPUT", (*REGS, "Result"))):
        for name in names:
            for suffix, kind in ((" RGB", "NodeSocketVector"), (" A", "NodeSocketFloat")):
                sock = tree.interface.new_socket(name=name+suffix, in_out=direction, socket_type=kind)
                sock.hide_value = False
    ins = tree.nodes.new("NodeGroupInput").outputs
    outs = tree.nodes.new("NodeGroupOutput").inputs
    regs = [(ins[n+" RGB"], ins[n+" A"]) for n in REGS]
    ks, ka, rs, ts, _, kvals, swaps = settings
    args = {f"{key}_{suffix}": reg[n] for suffix, reg in zip(("Prev", "0", "1", "2"), regs)
            for n, key in enumerate(("Color", "Alpha"))}
    for name, sel in (("Texture", ts), ("Raster", rs)):
        rgb, a = swizzle(tree, (ins[name+" RGB"], ins[name+" A"]), swaps[enum("TevSwapSel", sel)])
        prefix = "Tex" if name == "Texture" else name
        args[prefix+"Color"], args[prefix+"Alpha"] = rgb, a
    args.update(Color_One=1, Color_Half=128/255, Zero=0,
                KonstColor=konst(enum("TevKColorSel", ks), kvals, False),
                KonstAlpha=konst(enum("TevKAlphaSel", ka), kvals, True)[0])
    # Mask A/B/C to their low byte. D retains the signed register value.
    color_args = [[byte(tree, x, j < 3) for x in xyz(tree, args[spelling("TevColorArg", k)])]
                  for j, k in enumerate(color[:4])]
    alpha_args = [byte(tree, args[spelling("TevAlphaArg", k)], j < 3) for j, k in enumerate(alpha[:4])]

    def flags(c):
        return enum("TevOp", c[4]), enum("TevBias", c[5]), enum("TevScale", c[6]), c[7]
    cop, aop = enum("TevOp", color[4]), enum("TevOp", alpha[4])
    cc = compare(tree, cop, *color_args[:2])
    ac = compare(tree, aop, *([alpha_args[:1], alpha_args[1:2]] if aop >= 14 else color_args[:2]))[0]
    rgb = vector(tree, [combiner(tree, vals, *flags(color), cc[i])
                 for i, vals in enumerate(zip(*color_args))])
    a = combiner(tree, alpha_args, *flags(alpha), ac)
    for i, name in enumerate(REGS):
        put(tree, outs[name+" RGB"], rgb if i == enum("TevRegId", color[8]) else regs[i][0])
        put(tree, outs[name+" A"], a if i == enum("TevRegId", alpha[8]) else regs[i][1])
    put(tree, outs["Result RGB"], rgb)
    put(tree, outs["Result A"], a)
    layout_nodes(tree)


SWAPS = [["Red", "Green", "Blue", "Alpha"] for _ in range(4)]
DEFAULT_COLORS = [0, 0, 0, 0, [[0]*4 for _ in range(4)], [[255]*4 for _ in range(4)], SWAPS]


class GXTevStage(bpy.types.ShaderNodeCustomGroup):
    bl_idname = "ShaderNodeCHIRPGXTevStage"
    bl_label = "GX TEV Stage"
    bl_width_default = 220

    def state(self):
        return [[getattr(self, side+"_"+key) for key in FIELDS] for side in ("color", "alpha")]

    def rebuild(self, context=None):
        if self.get("configuring"):
            return
        state = [*self.state(), json.loads(self.get("stage_colors", json.dumps(DEFAULT_COLORS)))]
        key = ".CHIRP GX TEV " + hashlib.sha256(json.dumps(state).encode()).hexdigest()[:24]
        group = bpy.data.node_groups.get(key)
        if group is None:
            group = bpy.data.node_groups.new(key, "ShaderNodeTree")
            build_stage(group, state)
        self.node_tree = group

    def init(self, context):
        self.rebuild()

    def configure(self, stage):
        self["configuring"] = True
        try:
            for side, row in zip(("color", "alpha"), stage[:2]):
                types = ["TevColorArg" if side == "color" else "TevAlphaArg"]*4+list(ENUM_TYPES)
                for key, table, val in zip(FIELDS, types, row):
                    setattr(self, side+"_"+key, spelling(table, val) if table else bool(val))
            self["stage_colors"] = json.dumps(stage[3])
        finally:
            del self["configuring"]
        self.rebuild()

    def draw_buttons(self, context, layout):
        layout.label(text=f"RGB {self.color_operation}   ·   Alpha {self.alpha_operation}")

    def draw_buttons_ext(self, context, layout):
        for side in ("color", "alpha"):
            box = layout.box()
            box.label(text=side.title()+" combiner")
            for key in FIELDS:
                box.prop(self, side+"_"+key, text=key.title())


GXTevStage.__annotations__ = {}
for side in ("color", "alpha"):
    tables = ["TevColorArg" if side == "color" else "TevAlphaArg"]*4+list(ENUM_TYPES)
    defaults = ["Zero", "Zero", "Zero", "TexColor" if side == "color" else "TexAlpha",
                "Add", "Bias_0", "Scale_1", True, "TevPrev"]
    for name, table, default in zip(FIELDS, tables, defaults):
        prop = (EnumProperty(items=[(s, s, "") for s in ENUMS[table] if "Max" not in s],
                             default=default, update=GXTevStage.rebuild) if table
                else BoolProperty(default=default, update=GXTevStage.rebuild))
        GXTevStage.__annotations__[side+"_"+name] = prop


def draw_add(menu, context):
    if context.space_data.tree_type == "ShaderNodeTree":
        from .gx_material import GXPixelOutput
        for cls in (GXTevStage, GXPixelOutput):
            op = menu.layout.operator("node.add_node", text=cls.bl_label)
            op.type = cls.bl_idname
            op.use_transform = True
