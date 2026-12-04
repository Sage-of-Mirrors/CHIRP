"""CHIRM model projection of the registered binary sections."""

SECTIONS = {
    "ChirpBinaryVat": ("vertex_attributes", "VertexAttribute"),
    "ChirpBinaryGeo": ("meshes", "Mesh"),
}
FIELDS = {
    "VertexAttribute": "attribute:VtxAttribute size:VtxComponentSize type:VtxComponentType exponent:u8 values:f32[][]",
    "Mesh": "name:string material:string minimum:f32[3] maximum:f32[3] attributes:Attribute[] primitives:u16[][][]",
    "Attribute": "attribute:VtxAttribute type:VtxAttributeType",
}
INCLUDES = ("Armature", "Material", "Texture")
SKIN_LIMIT = True
