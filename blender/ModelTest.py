"""Run in background Blender against the built extension."""
from pathlib import Path
from tempfile import TemporaryDirectory
import sys

import bpy

sys.path.insert(0, sys.argv[sys.argv.index("--") + 1])
import chirp_io

chirp_io.register()
with TemporaryDirectory() as folder:
    path = Path(folder) / "Cube.chirm"
    cube = bpy.context.active_object
    cube.data.materials.clear()
    for name in ("Stone", "Metal"):
        cube.data.materials.append(bpy.data.materials.new(name))
    for poly in cube.data.polygons:
        poly.material_index = poly.index % 2
    assert bpy.ops.export_scene.chirm(filepath=str(path)) == {"FINISHED"}
    doc = chirp_io.model.parse_model(path.read_text())
    sections = doc["sections"]
    assert len(sections["meshes"]["rows"]) == 2
    assert {row[1] for row in sections["meshes"]["rows"]} == {"Stone", "Metal"}
    assert bpy.ops.import_scene.chirm(filepath=str(path)) == {"FINISHED"}
    imported = bpy.context.collection
    assert sum(len(obj.data.polygons) for obj in imported.objects) == 12
    obj = imported.objects[0]
    obj.data.uv_layers[0].data[0].uv = (.875, .25)
    assert bpy.ops.export_scene.chirm(filepath=str(path)) == {"FINISHED"}
    again = chirp_io.model.import_model(path)
    assert tuple(again.objects[0].data.uv_layers[0].data[0].uv) == (.875, .25)
    try:
        chirp_io.model.parse_model("chirp_texture\n")
    except ValueError:
        pass
    else:
        raise AssertionError("accepted a texture document as a model")
chirp_io.unregister()
