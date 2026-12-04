"""Generate the CHIRM row catalog from the registered CHIRB section types."""
import argparse
import importlib
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADERS = ROOT / "include/libchirp"
def source(path):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", path.read_text(), flags=re.S)


def members(path, kind):
    body = re.search(rf"struct {kind} \{{(.*?)\n\}};", source(path), re.S)[1]
    result = {}
    for declaration in body.split(";"):
        if not declaration.strip():
            continue
        field = re.fullmatch(r"\s*(?:gx::|math::|chirp::gx::)?(\w+) m_(\w+)(\[\d+\])?(?:\{[^}]*\})?\s*", declaration)
        if not field:
            raise ValueError(f"{kind}: unrecognized declaration {declaration.strip()}")
        type_name, name, extent = field.groups()
        type_name = {"ChirpMatrix3x4": "f32[12]", "ChirpColor": "u8[4]",
                     "BlendMode": "GXBlendMode"}.get(type_name, type_name)
        result[name] = type_name + (extent or "")
    return result


def catalog(format_name):
    records, tables = {}, {}
    if format_name == "Common":
        records["UserEntry"] = {"key": "string", "value": "keyValue"}
        tables["ChirpBinaryUserdata"] = ("userdata", "UserEntry")
    else:
        profile = importlib.import_module("chirm_formats." + format_name)
        tables.update(profile.SECTIONS)
        for name, fields in getattr(profile, "FIELDS", {}).items():
            records[name] = dict(pair.split(":") for pair in fields.split())
        if hasattr(profile, "add_records"):
            profile.add_records(records, members, ROOT)

    enums = {}
    for name, body in re.findall(r"enum (?:class )?(\w+)\s*:\s*u\d+\s*\{([^}]+)\}", source(HEADERS / "gx/GXEnum.hpp")):
        values = {}
        value = -1
        for entry in filter(None, map(str.strip, body.split(","))):
            key, sep, explicit = map(str.strip, entry.partition("="))
            value = (values[explicit] if explicit in values else int(explicit, 0)) if sep else value + 1
            values[key] = value
        enums["GXBlendMode" if name == "BlendMode" else name] = values

    registrations = re.findall(r'RegisterSection\(FourCC\("(\w{4})"\),\s*binary::(\w+)::', source(ROOT / "lib/libchirp/libchirp.cpp"))
    registered = {cls for _, cls in registrations}
    if missing := tables.keys() - registered:
        raise ValueError(f"unregistered CHIRB sections: {missing}")
    sections = {}
    for fourcc, cls in registrations:
        if cls not in tables:
            continue
        table, record = tables[cls]
        header = next(p for p in (HEADERS / "section").glob("*.hpp") if f"class {cls} :" in source(p))
        chunks = re.search(r"enum class ChunkId\s*:\s*u8\s*\{([^}]+)\}", source(header))[1]
        sections[table] = {"fourcc": fourcc, "row": record, "chunks": [s.strip() for s in chunks.split(",")]}
    used = {t if "|" in t else t.split("[")[0] for fields in records.values() for t in fields.values()}
    primitives = {"u8", "u16", "s8", "s16", "bool", "f32", "string", "path", "path|(path|previous|root|null)[]", "keyValue"}
    if unknown := used - records.keys() - enums.keys() - primitives:
        raise ValueError(f"unknown field types: {unknown}")
    result = {"document": "chirp_" + format_name.lower(), "sections": sections, "records": records,
              "enums": {k: v for k, v in enums.items() if k in used}}
    if format_name == "Armature":
        header = source(HEADERS / "section/ChirpBinarySkin.hpp")
        result["maxSkinBindings"] = int(re.search(r"kMaxSkinBindCount\{(\d+)\}", header)[1])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    formats = sorted(p.stem for p in (ROOT / "tools/chirm_formats").glob("[A-Z]*.py"))
    parser.add_argument("--format", choices=formats, action="append",
                        help="generate this format (repeatable, defaults to checked-in schemas)")
    parser.add_argument("--check", action="store_true", help="verify without rewriting the schemas")
    parser.add_argument("--catalog-dir", type=Path, default=ROOT / "schemas")
    args = parser.parse_args()
    names = args.format or formats
    outputs = {}
    def domains_for(name):
        profile = importlib.import_module("chirm_formats." + name)
        return ["Common", name, *getattr(profile, "INCLUDES", ())]

    for domain in dict.fromkeys(domain for name in names for domain in domains_for(name)):
        definitions = catalog(domain)
        del definitions["document"]
        outputs[Path("types") / (domain + ".json")] = definitions
    for name in names:
        domains = domains_for(name)
        def reference(domain, key):
            return {"file": "types/" + domain + ".json", "jsonPath": "$." + key}
        document = {"document": "chirp_" + name.lower()}
        for key in ("sections", "records", "enums"):
            document[key] = [reference(domain, key) for domain in domains]
        if "Armature" in domains:
            document["maxSkinBindings"] = reference("Armature", "maxSkinBindings")
        outputs[Path(name + ".json")] = document
    for relative, obj in outputs.items():
        path = args.catalog_dir / relative
        content = json.dumps(obj, indent=2) + "\n"
        if args.check:
            if not path.exists() or path.read_text() != content:
                parser.exit(1, f"{path} needs regeneration\n")
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content)



if __name__ == "__main__":
    main()
