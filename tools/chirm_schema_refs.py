"""Resolve the singular JSONPath member selections emitted by the CHIRM generator."""
import json
import re
from pathlib import Path

MEMBER_PATH = re.compile(r"\$(?:\.[A-Za-z_][A-Za-z_0-9]*)+\Z")


def load_schema(file):
    cache = {}
    root = file.parent.resolve()

    def select(ref):
        path = (root / ref["file"]).resolve()
        expression = ref["jsonPath"]
        if not path.is_relative_to(root) or not MEMBER_PATH.fullmatch(expression):
            raise ValueError(f"{file}: invalid schema reference {ref}")
        if path not in cache:
            cache[path] = json.loads(path.read_text())
        node = cache[path]
        for name in expression[2:].split("."):
            if not isinstance(node, dict) or name not in node:
                raise ValueError(f"{path}: no match for {expression}")
            node = node[name]
        return node

    profile = json.loads(file.read_text())
    result = {"document": profile["document"]}
    for group in ("sections", "records", "enums"):
        definitions = {}
        for ref in profile[group]:
            selected = select(ref)
            if not isinstance(selected, dict) or definitions.keys() & selected.keys():
                raise ValueError(f"{file}: invalid or duplicate {group} at {ref}")
            definitions.update(selected)
        result[group] = definitions
    if "maxSkinBindings" in profile:
        result["maxSkinBindings"] = select(profile["maxSkinBindings"])
    return result
