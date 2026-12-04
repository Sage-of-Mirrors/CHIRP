from collections.abc import Callable
from dataclasses import dataclass

import bpy


@dataclass
class TextureStage:
    image: bpy.types.Image
    channel: str
    wrap_s: str | int
    wrap_t: str | int
    mag: str | int
    # Optional game callback returning a shader vector socket before sampler wrapping.
    transform: Callable | None = None


class MaterialRenderer:
    """Build Blender shader nodes from an ordered list of CHIRM texture stages."""

    def gx_material(self, name, row, stages):
        from .gx_material import build
        return build(self, name, row, stages)

    def raster(self, tree, channel, lights):
        from .gx_material import raster
        return raster(tree, channel, lights)

    def coordinates(self, tree, stage):
        if stage.channel in ("Normal", "Position"):
            geom = tree.nodes.new("ShaderNodeNewGeometry")
            socket = geom.outputs[stage.channel]
            return stage.transform(tree, socket) if stage.transform else socket
        uv = tree.nodes.new("ShaderNodeUVMap")
        uv.uv_map = stage.channel
        vector = uv.outputs["UV"]
        return stage.transform(tree, vector) if stage.transform else vector

    def sample(self, tree, stage):
        image = stage.image
        sample = tree.nodes.new("ShaderNodeTexImage")
        sample.image = image
        sample.interpolation = "Closest" if stage.mag in (0, "Near") else "Linear"
        wraps = {0: "EXTEND", 1: "REPEAT", 2: "MIRROR", "Clamp": "EXTEND",
                 "Repeat": "REPEAT", "Mirror": "MIRROR"}
        modes = (wraps[stage.wrap_s], wraps[stage.wrap_t])
        vector = self.coordinates(tree, stage)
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
        return sample.outputs["Color"]

    def combine(self, tree, previous, sampled, stage):
        if previous is None:
            return sampled
        multiply = tree.nodes.new("ShaderNodeMixRGB")
        multiply.blend_type = "MULTIPLY"
        multiply.inputs[0].default_value = 1
        tree.links.new(previous, multiply.inputs[1])
        tree.links.new(sampled, multiply.inputs[2])
        return multiply.outputs[0]

    def material(self, name, samples):
        material = bpy.data.materials.new(name)
        try:
            if samples:
                material.use_nodes = True
                tree = material.node_tree
                color = None
                for stage in samples:
                    color = self.combine(tree, color, self.sample(tree, stage), stage)
                tree.links.new(color, tree.nodes.get("Principled BSDF").inputs["Base Color"])
            return material
        except Exception:
            bpy.data.materials.remove(material)
            raise
