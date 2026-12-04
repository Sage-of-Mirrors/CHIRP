import json
import os
from pathlib import Path
from tempfile import NamedTemporaryFile

import bpy

from . import _chirp

ATTRIBUTES = (["PositionMatrixIndex"] + [f"Tex{i}MatrixIndex" for i in range(8)]
              + ["Position", "Normal", "Color0", "Color1"] + [f"TexCoord{i}" for i in range(8)])
PROVIDERS = {}


def attribute(value):
    return ATTRIBUTES[value] if isinstance(value, int) and 0 <= value < len(ATTRIBUTES) else value


def rows(doc, section):
    return doc["sections"].get(section, {}).get("rows", [])


def encode(value, indent=0):
    if isinstance(value, (tuple, list)):
        children = [encode(child, indent + 4) for child in value]
        if sum(map(len, children)) + 2 * len(children) + indent > 100:
            pad = " " * (indent + 4)
            return "(\n" + pad + (",\n" + pad).join(children) + "\n" + " " * indent + ")"
        return "(" + ", ".join(children) + ")"
    return json.dumps(value, ensure_ascii=False, allow_nan=False)


def project_path(root, ref):
    if isinstance(ref, str) and Path(ref).is_absolute():
        return Path(ref)
    if not isinstance(ref, str) or not ref.startswith("$/"):
        raise ValueError(f"Expected a project path, got {ref!r}")
    path = (root / ref[2:]).resolve()
    if not path.is_relative_to(root):
        raise ValueError(f"Path outside CHIRM project: {ref}")
    return path


def set_ints(mesh, name, domain, values):
    data = mesh.attributes.new(name, "INT", domain)
    data.data.foreach_set("value", values)


def source_index(mesh, name, index):
    data = mesh.attributes.get(name)
    return data.data[index].value - 1 if data else -1


def parse_model(source):
    doc = _chirp.parse(source)
    if doc["type"] != "chirp_model":
        raise ValueError(f"Expected chirp_model, got {doc['type']}")
    return doc


def texture_material(name, samples):
    """Build a static texture preview. Each sample explicitly selects its UV layer."""
    material = bpy.data.materials.new(name)
    if samples:
        material.use_nodes = True
        tree = material.node_tree
        color = None
        for image, channel, wrap_s, wrap_t, mag in samples:
            uv = tree.nodes.new("ShaderNodeUVMap")
            uv.uv_map = channel
            sample = tree.nodes.new("ShaderNodeTexImage")
            sample.image = image
            sample.interpolation = "Closest" if mag in (0, "Near") else "Linear"
            wraps = {0: "EXTEND", 1: "REPEAT", 2: "MIRROR", "Clamp": "EXTEND",
                     "Repeat": "REPEAT", "Mirror": "MIRROR"}
            modes = (wraps[wrap_s], wraps[wrap_t])
            vector = uv.outputs["UV"]
            if modes[0] == modes[1]:
                sample.extension = modes[0]
            else:
                split = tree.nodes.new("ShaderNodeSeparateXYZ")
                join = tree.nodes.new("ShaderNodeCombineXYZ")
                tree.links.new(vector, split.inputs[0])
                sample.extension = "REPEAT"
                for axis, mode in enumerate(modes):
                    component = split.outputs[axis]
                    if mode == "MIRROR":
                        mirror = tree.nodes.new("ShaderNodeMath")
                        mirror.operation = "PINGPONG"
                        mirror.inputs[1].default_value = 1
                        tree.links.new(component, mirror.inputs[0])
                        component = mirror.outputs[0]
                    if mode != "REPEAT":
                        clamp = tree.nodes.new("ShaderNodeClamp")
                        half = 0.5 / image.size[axis]
                        clamp.inputs["Min"].default_value = half
                        clamp.inputs["Max"].default_value = 1 - half
                        tree.links.new(component, clamp.inputs["Value"])
                        component = clamp.outputs[0]
                    tree.links.new(component, join.inputs[axis])
                vector = join.outputs[0]
            tree.links.new(vector, sample.inputs["Vector"])
            output = sample.outputs["Color"]
            if color is not None:
                multiply = tree.nodes.new("ShaderNodeMixRGB")
                multiply.blend_type = "MULTIPLY"
                multiply.inputs[0].default_value = 1
                tree.links.new(color, multiply.inputs[1])
                tree.links.new(output, multiply.inputs[2])
                output = multiply.outputs[0]
            color = output
        tree.links.new(color, tree.nodes.get("Principled BSDF").inputs["Base Color"])
    return material


def gx_slot(value, prefix):
    if isinstance(value, int):
        return value
    if value.endswith("_Null"):
        return 255
    if not value.startswith(prefix):
        raise ValueError(f"Invalid texture stage selector {value}")
    return int(value[len(prefix):])


class ModelMaterials:
    def __init__(self, doc, root):
        self.root = root
        self.materials = {}
        self.textures = {}
        self.images = {}
        visited = set()

        def collect(document):
            for table, name in ((self.materials, "materials"), (self.textures, "textures")):
                for row in rows(document, name):
                    if row[0] in table:
                        raise ValueError(f"Duplicate {name} entry {row[0]}")
                    table[row[0]] = row
            for ref in document["includes"]:
                path = project_path(root, ref)
                if path not in visited:
                    visited.add(path)
                    collect(_chirp.parse(path.read_text(encoding="utf8")))
        collect(doc)

    def material(self, name):
        samples = []
        if name in self.materials:
            _, stages, textures, generators, *_ = self.materials[name]
            for stage in stages:
                coord, slot, _ = stage[2]
                coord, slot = gx_slot(coord, "TexCoord_"), gx_slot(slot, "TexMap_")
                if coord == 255 or slot == 255:
                    continue
                source = generators[coord][1]
                if isinstance(source, int):
                    channel = source - 4
                elif source.startswith("Tex_"):
                    channel = int(source[4:])
                else:
                    continue
                if not 0 <= channel < 8:
                    continue
                texture = textures[slot]
                if texture not in self.textures:
                    raise ValueError(f"{name}: missing texture {texture}")
                ref = self.textures[texture][-1]
                if isinstance(ref, list):
                    ref = ref[0]
                path = project_path(self.root, ref)
                if path not in self.images:
                    image = bpy.data.images.load(str(path), check_existing=False)
                    if min(image.size) == 0:
                        bpy.data.images.remove(image)
                        raise ValueError(f"Could not decode {path}")
                    image.pack()
                    self.images[path] = image
                definition = self.textures[texture]
                samples.append((self.images[path], f"TexCoord{channel}", definition[7], definition[8], definition[10]))
        return texture_material(name, samples)


def import_model(path, root=None):
    path = Path(path).resolve()
    root = Path(root or path.parent).resolve()
    source = path.read_text(encoding="utf8")
    doc = parse_model(source)
    providers = [(key, p) for key, p in PROVIDERS.items() if p.accepts(doc)]
    if len(providers) > 1:
        raise ValueError("Multiple game extensions claim this CHIRM")
    key, adapter = providers[0] if providers else ("", None)
    provider = adapter.open(doc, root) if adapter else None
    bindings_source = provider or ModelMaterials(doc, root)
    arrays = {attribute(row[0]): row[4] for row in rows(doc, "vertex_attributes")}
    geometry = rows(doc, "meshes")
    if not geometry:
        raise ValueError("Model has no local mesh rows")
    collection = bpy.data.collections.new(path.stem)
    materials = {}
    try:
        for ordinal, (name, default, _, _, descriptors, primitives) in enumerate(geometry):
            attrs = sorted((attribute(a) for a, _ in descriptors), key=ATTRIBUTES.index)
            pos = attrs.index("Position")
            corners, primitive_ids, bindings = [], [], []
            for prim, vertices in enumerate(primitives):
                if len(vertices) % 3 or any(len(v) != len(attrs) for v in vertices):
                    raise ValueError(f"{name}: invalid triangle list")
                binding = provider.binding(ordinal, prim, default) if provider else default
                corners.extend(vertices)
                primitive_ids.extend([prim + 1] * (len(vertices) // 3))
                bindings.extend([binding] * (len(vertices) // 3))
            positions = {}
            for v in corners:
                for a, idx in zip(attrs, v):
                    if not isinstance(idx, int) or idx < 0 or (a in arrays and idx >= len(arrays[a])):
                        raise ValueError(f"{name}: invalid {a} index {idx}")
                positions.setdefault(v[pos], len(positions))
            mesh = bpy.data.meshes.new(name)
            obj = bpy.data.objects.new(name, mesh)
            collection.objects.link(obj)
            obj["chirm_mesh"] = ordinal
            coords = [tuple(arrays["Position"][i]) for i in positions]
            mesh.from_pydata([(*v, 0) if len(v) == 2 else v for v in coords], [],
                             [[positions[v[pos]] for v in corners[i:i+3]] for i in range(0, len(corners), 3)])
            mesh.update()
            set_ints(mesh, "chirm_position", "POINT", [i + 1 for i in positions])
            set_ints(mesh, "chirm_primitive", "FACE", primitive_ids)
            slots = {}
            for face, binding in zip(mesh.polygons, bindings):
                if binding not in materials:
                    mat = bindings_source.material(binding)
                    materials[binding] = mat
                    mat["chirm_binding"] = binding
                if binding not in slots:
                    slots[binding] = len(mesh.materials)
                    mesh.materials.append(materials[binding])
                face.material_index = slots[binding]
            for column, a in enumerate(attrs):
                if a == "Position":
                    continue
                indices = [v[column] for v in corners]
                set_ints(mesh, "chirm_" + a, "CORNER", [i + 1 for i in indices])
                if a.startswith("TexCoord"):
                    layer = mesh.uv_layers.new(name=a)
                    for loop, idx in zip(layer.data, indices):
                        uv = arrays[a][idx]
                        loop.uv = (uv[0], 1 - (uv[1] if len(uv) > 1 else 0))
                if a == "Normal" and indices and len(arrays[a][indices[0]]) == 3:
                    for face in mesh.polygons:
                        face.use_smooth = True
                    mesh.normals_split_custom_set([arrays[a][i] for i in indices])
            for mat in mesh.materials:
                if mat.use_nodes:
                    for node in mat.node_tree.nodes:
                        if node.type == "UVMAP" and node.uv_map not in mesh.uv_layers:
                            raise ValueError(f"{mesh.name}: missing {node.uv_map} for {mat.name}")
        collection["chirm_source"] = source
        collection["chirm_provider"] = key
        bpy.context.scene.collection.children.link(collection)
        return collection
    except Exception:
        for obj in list(collection.objects):
            mesh = obj.data
            bpy.data.objects.remove(obj, do_unlink=True)
            bpy.data.meshes.remove(mesh)
        bpy.data.collections.remove(collection)
        for mat in materials.values():
            if not mat.users:
                bpy.data.materials.remove(mat)
        raise


def write_sections(source, doc, updates):
    data = source.encode("utf8")
    spans = []
    for name, records in updates.items():
        old = doc["sections"].get(name, {})
        first, end = old.get("span", (len(data), len(data)))
        props = old.get("properties", {})
        body = ["%" + name + "%", *(f"{k} = {encode(v)}" for k, v in props.items()),
                f"count {len(records)}"]
        for record in records:
            body.append("%{\n    " + ",\n    ".join(encode(v, 4) for v in record) + "\n}%")
        spans.append((first, end, ("\n".join(body) + "\n\n").encode("utf8")))
    for first, end, body in sorted(spans, reverse=True):
        prefix = b"\n" if first and data[first-1:first] != b"\n" else b""
        data = data[:first] + prefix + body + data[end:]
    return data.decode("utf8")


class VertexArrays:
    def __init__(self, doc):
        self.rows = rows(doc, "vertex_attributes")
        self.data = {attribute(r[0]): r[4] for r in self.rows}
        self.lookup = {a: {tuple(v): i for i, v in enumerate(values)}
                       for a, values in self.data.items() if a != "Position"}
        self.skinned = bool(rows(doc, "skin"))
        self.positions = {}
        self.new_points = {}

    def ensure(self, name, size):
        if name not in self.data:
            self.data[name] = []
            self.lookup[name] = {}
            self.rows.append([name, size, "Float", 0, self.data[name]])

    def intern(self, name, value):
        value = tuple(value)
        if value not in self.lookup[name]:
            self.lookup[name][value] = len(self.data[name])
            self.data[name].append(value)
        return self.lookup[name][value]

    def position(self, obj, vertex):
        mesh = obj.data
        value = tuple(obj.matrix_world @ mesh.vertices[vertex].co)
        idx = source_index(mesh, "chirm_position", vertex)
        if idx >= 0:
            value = value[:len(self.data["Position"][idx])]
            if idx not in self.positions or self.positions[idx] == value:
                self.positions[idx] = value
                self.data["Position"][idx] = value
                return idx
        if self.skinned:
            raise ValueError(f"{obj.name}: vertex {vertex} needs a distinct CHIRM skin binding")
        point = (obj.as_pointer(), vertex)
        if point not in self.new_points:
            self.new_points[point] = len(self.data["Position"])
            self.data["Position"].append(value)
        return self.new_points[point]

    def corner(self, obj, loop, name, uv_layers):
        mesh = obj.data
        if name == "Position":
            return self.position(obj, mesh.loops[loop].vertex_index)
        old = source_index(mesh, "chirm_" + name, loop)
        if name in uv_layers:
            uv = mesh.uv_layers[uv_layers[name]].data[loop].uv
            if old >= 0 and tuple(uv) == blender_uv(self.data[name][old]):
                return old
            width = len(self.data[name][old]) if old >= 0 else 2
            return self.intern(name, (uv.x, 1 - uv.y)[:width])
        if name == "Normal" and (old < 0 or not obj.matrix_world.is_identity):
            normal = obj.matrix_world.to_3x3().inverted_safe().transposed() @ mesh.corner_normals[loop].vector
            return self.intern(name, normal.normalized())
        if old < 0:
            raise ValueError(f"{obj.name}: new corner has no {name} value")
        return old


def export_model(path, objects, collection=None):
    source = collection.get("chirm_source", "chirp_model\n\n") if collection else "chirp_model\n\n"
    doc = parse_model(source)
    key = collection.get("chirm_provider", "") if collection else ""
    if key and key not in PROVIDERS:
        raise ValueError(f"Enable the {key} extension to export this model")
    provider = PROVIDERS.get(key)
    arrays = VertexArrays(doc)
    geometry, ranges = [], []
    objects = sorted((o for o in objects if o.type == "MESH"), key=lambda o: o.get("chirm_mesh", 1 << 30))
    if not objects:
        raise ValueError("No mesh objects to export")
    for obj in objects:
        mesh = obj.data
        ordinal = obj.get("chirm_mesh")
        if ordinal is None:
            if provider or arrays.skinned:
                raise ValueError("New meshes require explicit game bindings or skin weights")
            uv_layers = {f"TexCoord{i}": layer.name for i, layer in enumerate(mesh.uv_layers)}
            if len(mesh.uv_layers) > 8:
                raise ValueError("GX supports eight texture coordinates")
            desc = [["Position", "Index16"], ["Normal", "Index16"]]
            desc += [[f"TexCoord{i}", "Index16"] for i in range(len(mesh.uv_layers))]
            for (a, _), size in zip(desc, ["PositionXyz", "NormalXyz"] + ["TexCoordSt"]*8):
                arrays.ensure(a, size)
            name, default = obj.name, ""
        else:
            name, default, _, _, desc, _ = rows(doc, "meshes")[ordinal]
            uv_layers = {a: a for a in (attribute(d[0]) for d in desc) if a.startswith("TexCoord")}
        descriptors = sorted(desc, key=lambda d: ATTRIBUTES.index(attribute(d[0])))
        mesh.calc_loop_triangles()
        batches = {}
        for tri in mesh.loop_triangles:
            poly = mesh.polygons[tri.polygon_index]
            mat = mesh.materials[poly.material_index] if len(mesh.materials) > poly.material_index else None
            binding = mat.get("chirm_binding", mat.name) if mat else default
            original = source_index(mesh, "chirm_primitive", poly.index)
            group = None if provider else binding
            prims = batches.setdefault(group, [])
            if not prims or prims[-1][:2] != (original, binding):
                prims.append((original, binding, []))
            corners = prims[-1][2]
            for li in tri.loops:
                indices = [arrays.corner(obj, li, attribute(a), uv_layers) for a, _ in descriptors]
                if any(i < 0 or i >= 65536 for i in indices):
                    raise ValueError(f"{obj.name}: vertex index outside GX range")
                corners.append(indices)
        for group, prims in batches.items():
            prim_rows = []
            desc_out = [list(d) for d in descriptors]
            for original, binding, corners in prims:
                for start in range(0, len(corners), 65535):
                    batch = corners[start:start+65535]
                    ranges.append((ordinal, original, len(geometry), len(prim_rows), binding))
                    prim_rows.append(batch)
                    for i, d in enumerate(desc_out):
                        if d[1] in (2, "Index8") and any(v[i] > 255 for v in batch):
                            d[1] = "Index16"
            pos = [attribute(d[0]) for d in desc_out].index("Position")
            coords = [arrays.data["Position"][v[pos]] for p in prim_rows for v in p]
            xyz = list(zip(*(tuple(v) + (0,) * (3-len(v)) for v in coords)))
            mesh_name = name if len(batches) == 1 else f"{name}.{group}"
            geometry.append([mesh_name, group if group is not None else str(prims[0][1]),
                             list(map(min, xyz)), list(map(max, xyz)), desc_out, prim_rows])
    updates = {"meshes": geometry, "vertex_attributes": arrays.rows}
    if provider:
        provider.export_ranges(doc, ranges, updates)
    text = write_sections(source, doc, updates)
    parse_model(text)
    path = Path(path)
    with NamedTemporaryFile(mode="w", encoding="utf8", dir=path.parent, delete=False) as output:
        tmp = output.name
        try:
            output.write(text)
            output.close()
            os.replace(tmp, path)
        finally:
            Path(tmp).unlink(missing_ok=True)


def blender_uv(value):
    # Blender stores each UV component as a float, including after the V-axis flip.
    from mathutils import Vector
    return tuple(Vector((value[0], 1 - (value[1] if len(value) > 1 else 0))))
