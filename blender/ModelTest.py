"""Run in background Blender against the built extension."""
from pathlib import Path
from tempfile import TemporaryDirectory
import sys

import bpy

sys.path.insert(0, sys.argv[sys.argv.index("--") + 1])
import chirp_io

chirp_io.register()
assert "chirp_blender_api" not in sys.modules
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
    annotated = path.read_text().replace("%{", "%{  # first field follows\n")
    annotated = annotated.replace("(", "(  # tuple contents\n")
    annotated_sections = chirp_io.model.parse_model(annotated)["sections"]
    for name, section in doc["sections"].items():
        assert annotated_sections[name]["rows"] == section["rows"]
    sections = doc["sections"]
    assert len(sections["meshes"]["rows"]) == 2
    assert {row[1] for row in sections["meshes"]["rows"]} == {"Stone", "Metal"}
    assert bpy.ops.import_scene.chirm(filepath=str(path)) == {"FINISHED"}
    imported = bpy.context.collection
    assert len(imported.objects) == 1
    assert len(imported.objects[0].data.polygons) == 12
    obj = imported.objects[0]
    assert bpy.context.active_object == obj and bpy.context.selected_objects == [obj]
    assert bpy.ops.object.mode_set(mode="EDIT") == {"FINISHED"}
    assert bpy.ops.mesh.select_all(action="SELECT") == {"FINISHED"}
    assert bpy.ops.object.mode_set(mode="OBJECT") == {"FINISHED"}
    assert all(v.select for v in obj.data.vertices)
    obj.data.uv_layers[0].data[0].uv = (.875, .25)
    assert bpy.ops.export_scene.chirm(filepath=str(path)) == {"FINISHED"}
    updated = chirp_io.model.parse_model(path.read_text())["sections"]["meshes"]["rows"]
    assert [(r[0], r[1], r[4]) for r in updated] == [(r[0], r[1], r[4]) for r in sections["meshes"]["rows"]]
    # Keep the model and its project in different directories, just as the
    # import browser can navigate away after selecting a project root.
    project = Path(folder) / "Shared Materials"
    project.mkdir()
    (project / "Materials.chirm").write_text("chirp_material\n")
    nested = Path(folder) / "Models" / "Nested.chirm"
    nested.parent.mkdir()
    nested.write_text(path.read_text().replace("chirp_model", 'chirp_model\n@include("$/Materials.chirm")', 1))
    assert bpy.ops.import_scene.chirm(filepath=str(nested), project_root=str(project)) == {"FINISHED"}
    bpy.ops.wm.save_as_mainfile(filepath=str(Path(folder) / "working.blend"))
    assert bpy.ops.import_scene.chirm(filepath=str(nested), project_root="//Shared Materials") == {"FINISHED"}
    reports = []
    chirp_io.model.import_model(nested, project, report=lambda level, message: reports.append((level, message)))
    assert len(reports) == 1 and reports[0][0] == {"WARNING"} and "placeholder" in reports[0][1]
    try:
        chirp_io.model.import_model(nested, nested.parent)
    except FileNotFoundError as error:
        assert error.filename == str(nested.parent / "Materials.chirm")
    else:
        raise AssertionError("accepted a missing project-root include")
    again = chirp_io.model.import_model(path)
    assert len(again.objects) == 1
    assert tuple(again.objects[0].data.uv_layers[0].data[0].uv) == (.875, .25)
    try:
        chirp_io.model.parse_model("chirp_texture\n")
    except ValueError:
        pass
    else:
        raise AssertionError("accepted a texture document as a model")
chirp_io.unregister()
