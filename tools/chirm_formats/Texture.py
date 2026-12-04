"""CHIRM texture projection of the registered binary sections."""

SECTIONS = {
    "ChirpBinaryTextures": ("textures", "Texture"),
}


def add_records(records, members, root):
    entry = members(root / "lib/libchirp/section/ChirpBinaryTextures.cpp", "TextureEntry")
    fields = {key: kind for key, kind in entry.items()
              if not key.endswith(("Offset", "Size")) and key not in ("padding0", "imageFlags")}
    records["Texture"] = {"name": "string", **fields, "file": "path|(path|previous|root|null)[]"}
