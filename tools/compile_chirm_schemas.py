"""Build the validator's read-only lookup tables from the individual JSON schemas."""
import json
import sys
from pathlib import Path

from chirm_schema_refs import load_schema


def entries(items):
    return "{" + ",\n".join(items) + "}"


def mapping(values, render=json.dumps):
    return entries("{" + json.dumps(key) + ", " + render(value) + "}" for key, value in values.items())


def profile(data):
    sections = {key: section["row"] for key, section in data["sections"].items()}
    records = mapping(data["records"], lambda record: entries(map(json.dumps, record.values())))
    return entries((mapping(sections), records, mapping(data["enums"], mapping)))


def main(output, inputs):
    profiles = {}
    for source in inputs:
        data = load_schema(Path(source))
        name = data["document"]
        if name in profiles:
            raise ValueError("duplicate CHIRM document type " + name)
        profiles[name] = data
    path = Path(output)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(mapping(profiles, profile) + "\n")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2:])
