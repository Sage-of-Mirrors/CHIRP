import os

import bpy
from bpy.props import IntProperty, StringProperty
from bpy_extras.io_utils import ImportHelper, ExportHelper

from . import gx_lights, gx_nodes, model
from .gx_material import ExportGXMaterial, GXPixelOutput, upgrade_lighting
from .renderer import MaterialRenderer, TextureStage


def register_provider(name, provider):
    if name in model.PROVIDERS:
        raise ValueError(f"CHIRM provider already registered: {name}")
    model.PROVIDERS[name] = provider


def unregister_provider(name):
    model.PROVIDERS.pop(name, None)


class UseCurrentProjectFolder(bpy.types.Operator):
    bl_idname = "chirm.use_current_project_folder"
    bl_label = "Use Current Folder as Project Root"
    bl_description = "Resolve $/ references from the folder displayed in this file browser"
    bl_options = {"INTERNAL"}

    @classmethod
    def poll(cls, context):
        space = context.space_data
        return (space and space.type == "FILE_BROWSER" and space.params
                and isinstance(space.active_operator, ImportModel))

    def execute(self, context):
        space = context.space_data
        space.active_operator.project_root = os.fsdecode(space.params.directory)
        return {"FINISHED"}


class ImportModel(bpy.types.Operator, ImportHelper):
    bl_idname = "import_scene.chirm"
    bl_label = "Import CHIRM model"
    bl_options = {"UNDO"}
    filename_ext = ".chirm"
    filter_glob: StringProperty(default="*.chirm", options={"HIDDEN"})
    project_root: StringProperty(
        name="Project Root",
        description="Directory for $/ references. Leave empty to use the CHIRM file’s folder",
        options={"SKIP_SAVE"},
    )

    def draw(self, context):
        self.layout.prop(self, "project_root")
        self.layout.operator(UseCurrentProjectFolder.bl_idname, icon="FILE_FOLDER")

    def execute(self, context):
        try:
            collection = model.import_model(self.filepath, self.project_root, report=self.report)
            context.view_layer.active_layer_collection = context.view_layer.layer_collection.children[collection.name]
            if context.mode == "OBJECT" and collection.objects:
                for obj in context.selected_objects:
                    obj.select_set(False)
                for obj in collection.objects:
                    obj.select_set(True)
                context.view_layer.objects.active = collection.objects[0]
            return {"FINISHED"}
        except Exception as error:
            # Operator errors must reach Blender's Info editor even when raised by
            # a game extension or by a version-specific Blender RNA property.
            self.report({"ERROR"}, f"CHIRM import failed for {self.filepath} "
                        f"(project root: {self.project_root or os.path.dirname(self.filepath)}): {error}")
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


class SelectMaterialSet(bpy.types.Operator):
    bl_idname = "chirm.select_material_set"
    bl_label = "Select CHIRM Material Set"
    bl_options = {"UNDO"}
    collection: StringProperty()
    index: IntProperty(min=0)

    def execute(self, context):
        owner = bpy.data.collections.get(self.collection)
        sets = owner.get("chirm_material_sets", {}) if owner else {}
        if str(self.index) not in sets:
            self.report({"ERROR"}, "Material set is unavailable")
            return {"CANCELLED"}
        slots = sets[str(self.index)]["slots"].values()
        variants = {m["chirm_binding"]: m for m in slots}
        for obj in owner.objects:
            for slot in obj.material_slots:
                binding = slot.material.get("chirm_binding") if slot.material else None
                if binding in variants:
                    slot.material = variants[binding]
        owner["chirm_active_set"] = self.index
        return {"FINISHED"}


class MaterialSetsPanel(bpy.types.Panel):
    bl_label = "CHIRM Material Sets"
    bl_idname = "COLLECTION_PT_chirm_material_sets"
    bl_space_type = "PROPERTIES"
    bl_region_type = "WINDOW"
    bl_context = "collection"

    @classmethod
    def poll(cls, context):
        return context.collection and "chirm_material_sets" in context.collection

    def draw(self, context):
        owner = context.collection
        sets = owner["chirm_material_sets"]
        for i in range(len(sets)):
            op = self.layout.operator(SelectMaterialSet.bl_idname, text=sets[str(i)]["name"],
                                      depress=i == owner["chirm_active_set"])
            op.collection = owner.name
            op.index = i


def import_menu(self, context):
    self.layout.operator(ImportModel.bl_idname, text="CHIRM Model (.chirm)")


def export_menu(self, context):
    self.layout.operator(ExportModel.bl_idname, text="CHIRM Model (.chirm)")
    self.layout.operator(ExportGXMaterial.bl_idname, text="CHIRM GX Material (.chirm)")


def register():
    gx_lights.register()
    bpy.utils.register_class(GXPixelOutput)
    bpy.utils.register_class(gx_nodes.GXTevStage)
    bpy.types.NODE_MT_add.append(gx_nodes.draw_add)
    bpy.utils.register_class(ExportGXMaterial)
    bpy.utils.register_class(ImportModel)
    bpy.utils.register_class(UseCurrentProjectFolder)
    bpy.utils.register_class(ExportModel)
    bpy.utils.register_class(SelectMaterialSet)
    bpy.utils.register_class(MaterialSetsPanel)
    bpy.types.TOPBAR_MT_file_import.append(import_menu)
    bpy.types.TOPBAR_MT_file_export.append(export_menu)
    bpy.app.handlers.load_post.append(upgrade_lighting)
    bpy.app.timers.register(upgrade_lighting)


def unregister():
    bpy.app.handlers.load_post.remove(upgrade_lighting)
    if bpy.app.timers.is_registered(upgrade_lighting):
        bpy.app.timers.unregister(upgrade_lighting)
    gx_lights.unregister()
    bpy.types.TOPBAR_MT_file_import.remove(import_menu)
    bpy.types.TOPBAR_MT_file_export.remove(export_menu)
    bpy.utils.unregister_class(MaterialSetsPanel)
    bpy.utils.unregister_class(SelectMaterialSet)
    bpy.utils.unregister_class(ExportModel)
    bpy.utils.unregister_class(UseCurrentProjectFolder)
    bpy.utils.unregister_class(ImportModel)
    bpy.utils.unregister_class(ExportGXMaterial)
    bpy.types.NODE_MT_add.remove(gx_nodes.draw_add)
    bpy.utils.unregister_class(gx_nodes.GXTevStage)
    bpy.utils.unregister_class(GXPixelOutput)
