import sys

import bpy
from bpy.props import StringProperty
from bpy_extras.io_utils import ImportHelper, ExportHelper

from . import model


def register_provider(name, provider):
    if name in model.PROVIDERS:
        raise ValueError(f"CHIRM provider already registered: {name}")
    model.PROVIDERS[name] = provider


def unregister_provider(name):
    model.PROVIDERS.pop(name, None)


class ImportModel(bpy.types.Operator, ImportHelper):
    bl_idname = "import_scene.chirm"
    bl_label = "Import CHIRM model"
    bl_options = {"UNDO"}
    filename_ext = ".chirm"
    filter_glob: StringProperty(default="*.chirm", options={"HIDDEN"})
    project_root: StringProperty(name="Project Root", subtype="DIR_PATH")

    def execute(self, context):
        try:
            collection = model.import_model(self.filepath, self.project_root)
            context.view_layer.active_layer_collection = context.view_layer.layer_collection.children[collection.name]
            return {"FINISHED"}
        except (ValueError, OSError, KeyError, IndexError, RuntimeError) as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}


class ExportModel(bpy.types.Operator, ExportHelper):
    bl_idname = "export_scene.chirm"
    bl_label = "Export CHIRM model"
    filename_ext = ".chirm"
    filter_glob: StringProperty(default="*.chirm", options={"HIDDEN"})

    def execute(self, context):
        try:
            collection = context.collection
            if "chirm_source" not in collection and context.active_object:
                collection = next((c for c in context.active_object.users_collection if "chirm_source" in c), collection)
            imported = "chirm_source" in collection
            model.export_model(self.filepath, collection.objects if imported else context.selected_objects,
                               collection if imported else None)
            return {"FINISHED"}
        except (ValueError, OSError, KeyError, IndexError, RuntimeError) as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}


def import_menu(self, context):
    self.layout.operator(ImportModel.bl_idname, text="CHIRM Model (.chirm)")


def export_menu(self, context):
    self.layout.operator(ExportModel.bl_idname, text="CHIRM Model (.chirm)")


def register():
    bpy.utils.register_class(ImportModel)
    bpy.utils.register_class(ExportModel)
    bpy.types.TOPBAR_MT_file_import.append(import_menu)
    bpy.types.TOPBAR_MT_file_export.append(export_menu)
    sys.modules["chirp_blender_api"] = sys.modules[__name__]


def unregister():
    sys.modules.pop("chirp_blender_api", None)
    bpy.types.TOPBAR_MT_file_import.remove(import_menu)
    bpy.types.TOPBAR_MT_file_export.remove(export_menu)
    bpy.utils.unregister_class(ExportModel)
    bpy.utils.unregister_class(ImportModel)
