from functools import partial
import json
import os
from pathlib import Path
from tempfile import NamedTemporaryFile

import bpy

from . import _chirp, gx_nodes
from .renderer import MaterialRenderer, TextureStage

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
    """Compatibility API for providers using five-element texture tuples."""
    return MaterialRenderer().material(name, [TextureStage(*sample) for sample in samples])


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
            _, stages, textures, generators, matrices, *_ = self.materials[name]
            for stage in stages:
                coord, slot, _ = stage[2]
                coord, slot = gx_slot(coord, "TexCoord_"), gx_slot(slot, "TexMap_")
                if coord == 255 or slot == 255:
                    samples.append(None)
                    continue
                kind, source, matrix_id = generators[coord]
                source = gx_nodes.spelling("TexGenSrc", source)
                kind = gx_nodes.enum("TexGenType", kind)
                if kind not in (0, 1):
                    raise ValueError(f"{name}: unsupported GX texgen type {kind}")
                if source.startswith("Tex_"):
                    channel = "TexCoord" + source[4:]
                elif source in ("Normal", "Position"):
                    channel = source
                else:
                    raise ValueError(f"{name}: unsupported GX texgen source {source}")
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
                    image.colorspace_settings.name = "Non-Color"
                    image.alpha_mode = "CHANNEL_PACKED"
                    image.pack()
                    self.images[path] = image
                definition = self.textures[texture]
                transform = None
                matrix_id = gx_nodes.enum("TexMtx", matrix_id)
                if matrix_id != 60 or channel in ("Position", "Normal"):
                    matrix = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
                    if matrix_id != 60:
                        matrix_type, matrix = matrices[(matrix_id - 30) // 3]
                        if gx_nodes.enum("TexMtxType", matrix_type) == 1:
                            matrix = (*matrix[:8], 0, 0, 0, 1)
                    transform = partial(gx_nodes.matrix_coordinates, channel=channel,
                                        matrix=matrix, project=kind == 0)
                samples.append(TextureStage(self.images[path], channel, definition[7], definition[8],
                                            definition[10], transform))
            return MaterialRenderer().gx_material(name, self.materials[name], samples)
        return MaterialRenderer().material(name, samples)


def import_object(collection, name, ordinals, geometry, arrays, bindings_source, provider, materials):
    mesh = bpy.data.meshes.new(name)
    obj = bpy.data.objects.new(name, mesh)
    collection.objects.link(obj)
    obj["chirm_meshes"] = ordinals
    positions = []
    faces = []
    sources, primitives, material_indices = [], [], []
    slots, columns = {}, {}
    set_names = getattr(bindings_source, "set_names", ())
    for ordinal in ordinals:
        row_name, default, _, _, descriptors, batches = geometry[ordinal]
        attrs = sorted((attribute(a) for a, _ in descriptors), key=ATTRIBUTES.index)
        pos = attrs.index("Position")
        # The uncooker owns seam welding. Keep each source row's topology intact.
        local_vertices = {}
        first_loop = 3 * len(faces)
        for a in attrs:
            if a != "Position" and a not in columns:
                columns[a] = [0] * first_loop
        for prim, corners in enumerate(batches):
            if len(corners) % 3 or any(len(v) != len(attrs) for v in corners):
                raise ValueError(f"{row_name}: invalid triangle list")
            if not corners:
                continue
            binding = provider.binding(ordinal, prim, default) if provider else default
            if binding not in materials:
                variants = materials[binding] = []
                for index in range(max(1, len(set_names))):
                    mat = (bindings_source.material_for_set(binding, index) if set_names
                           else bindings_source.material(binding))
                    mat["chirm_binding"] = binding
                    variants.append(mat)
            if binding not in slots:
                slots[binding] = len(mesh.materials)
                mesh.materials.append(materials[binding][0])
            for mat in materials[binding]:
                if mat.use_nodes:
                    for node in mat.node_tree.nodes:
                        if node.type == "UVMAP" and node.uv_map not in attrs:
                            raise ValueError(f"{row_name}: missing {node.uv_map} for {mat.name}")
            for start in range(0, len(corners), 3):
                face = []
                for v in corners[start:start+3]:
                    for a, idx in zip(attrs, v):
                        if not isinstance(idx, int) or idx < 0 or (a in arrays and idx >= len(arrays[a])):
                            raise ValueError(f"{row_name}: invalid {a} index {idx}")
                        if a != "Position":
                            columns[a].append(idx + 1)
                    idx = v[pos]
                    if idx not in local_vertices:
                        local_vertices[idx] = len(positions)
                        positions.append(idx)
                    face.append(local_vertices[idx])
                faces.append(face)
                sources.append(ordinal + 1)
                primitives.append(prim + 1)
                material_indices.append(slots[binding])
        for a, indices in columns.items():
            if a not in attrs:
                indices.extend([0] * (3 * len(faces) - first_loop))

    coords = [tuple(arrays["Position"][i]) for i in positions]
    mesh.from_pydata([(*v, 0) if len(v) == 2 else v for v in coords], [], faces)
    mesh.update()
    set_ints(mesh, "chirm_position", "POINT", [i + 1 for i in positions])
    set_ints(mesh, "chirm_surface", "FACE", sources)
    set_ints(mesh, "chirm_primitive", "FACE", primitives)
    mesh.polygons.foreach_set("material_index", material_indices)
    for a, indices in columns.items():
        set_ints(mesh, "chirm_" + a, "CORNER", indices)
        if a.startswith("TexCoord"):
            layer = mesh.uv_layers.new(name=a)
            for loop, index in zip(layer.data, indices):
                if index:
                    loop.uv = blender_uv(arrays[a][index - 1])
        if a in ("Color0", "Color1"):
            layer = mesh.color_attributes.new(name=a, type="FLOAT_COLOR", domain="CORNER")
            for loop, index in zip(layer.data, indices):
                if index:
                    rgba = arrays[a][index-1]
                    loop.color = tuple(v/255 for v in rgba) + (1,) * (4-len(rgba))
        if a == "Normal" and arrays[a] and len(arrays[a][0]) == 3:
            for face in mesh.polygons:
                face.use_smooth = bool(indices[face.loop_start])
            mesh.normals_split_custom_set([arrays[a][i-1] if i else (0, 0, 0) for i in indices])


def project_directory(path, root):
    if root:
        root = os.fspath(root)
        if root.startswith("//") and not bpy.data.filepath:
            raise ValueError("Save the .blend before using a // project root, or select an absolute project folder")
        root = (path.parent / Path(bpy.path.abspath(root)).expanduser()).resolve()
    else:
        root = path.parent
    if not root.is_dir():
        raise ValueError(f"CHIRM project root is not a directory: {root}")
    return root


def import_model(path, root=None, *, report=None):
    path = Path(bpy.path.abspath(os.fspath(path))).resolve()
    root = project_directory(path, root)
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
        # A game adapter may partition an area document into several model definitions.
        group_models = getattr(provider, "model_groups", None)
        groups = group_models(path.stem) if group_models else None
        if groups is None:
            groups = {path.stem: list(range(len(geometry)))}
        for name, ordinals in groups.items():
            import_object(collection, name, ordinals, geometry, arrays, bindings_source, provider, materials)
        names = getattr(bindings_source, "set_names", ())
        if len(names) > 1:
            # Blender ID properties retain material references through save and reload.
            collection["chirm_material_sets"] = {
                str(i): {"name": label, "slots": {str(j): variants[i]
                           for j, variants in enumerate(materials.values())}}
                for i, label in enumerate(names)}
            collection["chirm_active_set"] = 0
        missing = [] if provider else [name for name in materials if name not in bindings_source.materials]
        if report and missing:
            namespaces = ", ".join(doc["namespaces"])
            detail = f" Enable the game extension for @{namespaces}." if namespaces else ""
            report({"WARNING"}, f"{path.name}: imported geometry with placeholder materials "
                   f"({', '.join(map(str, missing))}).{detail} Project root: {root}")
        elif report:
            variants = {mat for group in materials.values() for mat in group}
            images = {node.image for mat in variants if mat.node_tree for node in mat.node_tree.nodes
                      if node.type == "TEX_IMAGE" and node.image}
            report({"INFO"}, f"{path.name}: imported {len(collection.objects)} mesh object(s), "
                   f"{len(variants)} material(s), {len(images)} image(s). Project root: {root}")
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
        for variants in materials.values():
            for mat in variants:
                if not mat.users:
                    bpy.data.materials.remove(mat)
        raise


# Positional rows use a legend at section scope, where the CHIRM grammar accepts comments.
ROW_GUIDES = {
    "meshes": "Surface name, material slot, minimum and maximum XYZ bounds, vertex descriptors, primitive batches.",
    "vertex_attributes": "Attribute semantic, component layout, storage type, fractional bits, ordered vertex values.",
    "joints": "Joint name, parent index, child indices, flags, local XYZ translation, XYZW rotation, XYZ scale.",
    "skin": "Vertex bindings (joint index and weight for each influence), then inverse bind matrices in joint order.",
    "userdata": "Namespace key and its ordered list of named values.",
    "materials": "Name, TEV stages, texture bindings, coordinate generators, texture matrices, lighting channels, indirect stages, pixel state.",
}


def write_sections(source, doc, updates):
    data = source.encode("utf8")
    spans = []
    for name, records in updates.items():
        old = doc["sections"].get(name, {})
        first, end = old.get("span", (len(data), len(data)))
        props = old.get("properties", {})
        comments = list(old.get("comments", ()))
        guide = ROW_GUIDES.get(name)
        if guide and not any(guide in comment for comment in comments):
            comments.insert(0, " " + guide)
        if "version" in props and not any(c.lstrip().startswith("version:") for c in comments):
            comments.append(" version: Major and minor binary section revision.")
        if not any(c.lstrip().startswith("count:") for c in comments):
            comments.append(" count: Number of following rows.")
        body = ["%" + name + "%", *("#" + c for c in comments),
                *(f"{k} = {encode(v)}" for k, v in props.items()), f"count {len(records)}"]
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


def export_surfaces(objects):
    surfaces = []
    for obj in objects:
        if obj.type != "MESH":
            continue
        mesh = obj.data
        mesh.calc_loop_triangles()
        ordinals = obj.get("chirm_meshes")
        if ordinals is None:
            # Older blend files store a single source row on the object.
            surfaces.append((obj.get("chirm_mesh"), obj, list(mesh.loop_triangles)))
            continue
        batches = {ordinal: [] for ordinal in ordinals}
        for tri in mesh.loop_triangles:
            ordinal = source_index(mesh, "chirm_surface", tri.polygon_index)
            if ordinal == -1 and len(ordinals) == 1:
                ordinal = ordinals[0]
            if ordinal not in batches:
                raise ValueError(f"{obj.name}: face {tri.polygon_index} needs a source surface")
            batches[ordinal].append(tri)
        surfaces.extend((ordinal, obj, tris) for ordinal, tris in batches.items())
    return sorted(surfaces, key=lambda item: item[0] if item[0] is not None else 1 << 30)


def export_model(path, objects, collection=None):
    source = collection.get("chirm_source", "chirp_model\n\n") if collection else "chirp_model\n\n"
    doc = parse_model(source)
    key = collection.get("chirm_provider", "") if collection else ""
    if key and key not in PROVIDERS:
        raise ValueError(f"Enable the {key} extension to export this model")
    provider = PROVIDERS.get(key)
    arrays = VertexArrays(doc)
    geometry, ranges = [], []
    surfaces = export_surfaces(objects)
    if not surfaces:
        raise ValueError("No mesh objects to export")
    for ordinal, obj, triangles in surfaces:
        mesh = obj.data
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
        if not triangles and ordinal is not None:
            row = list(rows(doc, "meshes")[ordinal])
            row[5] = []
            geometry.append(row)
            continue
        batches = {}
        for tri in triangles:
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
