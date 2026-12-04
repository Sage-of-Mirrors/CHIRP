"""CHIRM armature projection of the registered binary sections."""

SECTIONS = {
    "ChirpBinaryJoints": ("joints", "Joint"),
    "ChirpBinarySkin": ("skin", "Skin"),
}
FIELDS = {
    "Joint": "name:string parent:u16 children:u16[] flags:u16 position:f32[3] rotation:f32[4] scale:f32[3]",
    "Skin": "bindings:Binding[] matrices:f32[12][]",
    "Binding": "influences:Influence[]",
    "Influence": "joint:u16 weight:f32",
}
SKIN_LIMIT = True
