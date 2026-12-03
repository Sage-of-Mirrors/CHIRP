"""CHIRM material projection of the registered binary sections."""

SECTIONS = {
    "ChirpBinaryMaterials": ("materials", "Material"),
}
FIELDS = {
    "Material": "name:string stages:Stage[] textures:string[] texGens:TexCoordGen[] texMatrices:TexCoordMatrix[] lights:Light[] indirect:Indirect[] pixel:Pixel",
    "Stage": "color:TevColorCombiner alpha:TevAlphaCombiner order:TevOrder colors:StageColors",
    "StageColors": "konstColor:TevKColorSel konstAlpha:TevKAlphaSel konstSwap:TevSwapSel texSwap:TevSwapSel registers:s16[4][4] konst:u8[4][4] swaps:TevColorChan[4][4]",
    "Light": "channel:ChannelId ambient:ColorSrc material:ColorSrc mask:u8 diffuse:DiffuseFn attenuation:AttenuationFn ambientColors:u8[4][2] materialColors:u8[4][2]",
    "Indirect": "directStage:u8 indirectStage:u8 format:IndTexFormat bias:IndTexBiasSel matrix:IndTexMtxId wrapS:IndTexWrap wrapT:IndTexWrap addPrevious:bool lod:bool alpha:IndTexAlphaSel texCoord:TexCoordId texMap:TexMapId scaleS:IndTexScale scaleT:IndTexScale exponent:s8 transform:f32[12]",
    "Pixel": "colorWrites:bool alphaWrites:bool dithering:bool cull:CullMode alpha:AlphaCompare blend:BlendMode fog:Fog z:ZMode",
}


def add_records(records, members, root):
    components = root / "include/libchirp/gx/material/component"
    for file, names in {
        "Combiner": ("TevColorCombiner", "TevAlphaCombiner", "TevOrder"),
        "Texture": ("TexCoordGen", "TexCoordMatrix"),
        "PixelEngine": ("AlphaCompare", "BlendMode", "Fog", "ZMode"),
    }.items():
        for name in names:
            records[name] = members(components / (file + "Component.hpp"), name)
