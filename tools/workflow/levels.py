"""Read the authored pair. No recovery, serialization or write access to source assets."""
from __future__ import annotations

from collections import Counter
import hashlib
import json
from pathlib import Path

from common import ROOT, inside


def invalid(value):
    raise ValueError(f"Non-finite JSON number {value}")


def unique_fields(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate JSON field {key}")
        result[key] = value
    return result


def load_doc(data):
    value = json.loads(data.decode("utf-8-sig"), parse_constant=invalid, object_pairs_hook=unique_fields)
    if not isinstance(value, dict):
        raise ValueError("Expected a JSON object at document root")
    return value


def shape_type(obj):
    # Keep aligned with LevelSelection::ShapeType and Shape::IsSmooth.
    kind = obj.get("terrain", {}).get("kind", "None")
    if kind in ("Landmass", "SurfacePath"):
        return "Landmass" if kind == "Landmass" else "Surface path"
    if kind != "None":
        return "Unknown terrain"
    parts = obj.get("primitives", [])
    if parts and parts[0].get("relax"):
        return "Smooth"
    return {"Fill": "Additive", "Carve": "Subtractive"}.get(obj.get("mode"), "Unknown shape")


def item_type(kind, obj):
    if kind == "shape":
        return shape_type(obj)
    return obj.get("brushType") or obj.get("type") or obj.get("asset") or kind.capitalize()


def list_index(scene, layout):
    groups = (("shape", layout, "shapes"), ("chamber", layout, "chambers"),
              ("passage", layout, "passages"), ("object", scene, "objects"),
              ("actor", scene, "actors"), ("light", scene, "lights"),
              ("fog", scene.get("render", {}), "fogZones"))
    index = {}
    for kind, parent, field in groups:
        entries = parent.get(field, [])
        if not isinstance(entries, list):
            raise ValueError(f"Expected an array in {field}")
        for obj in entries:
            if not isinstance(obj, dict) or type(obj.get("id")) is not int or obj["id"] <= 0:
                raise ValueError(f"Missing or invalid authored ID in {field}")
            key = f"{kind}:{obj['id']}"
            if key in index:
                raise ValueError(f"Ambiguous object ID {key}")
            index[key] = obj
    return index


class Level:
    def __init__(self, name, project=ROOT):
        self.root = Path(project).resolve(strict=True)
        if not (self.root / "levels").is_dir():
            raise ValueError("Select a project containing levels/")
        rel = Path(name)
        if rel.is_absolute() or rel.drive or ".." in rel.parts or not rel.name:
            raise ValueError("Use a project-relative level name")
        if rel.parts[0].lower() == "levels":
            rel = Path(*rel.parts[1:])
        stem = rel.as_posix().removesuffix(".scene.json").removesuffix(".carver.json")
        if not stem or ":" in stem or stem == ".":
            raise ValueError("Missing or invalid level name")
        self.path = "levels/" + stem
        base = inside(self.root, self.root / "levels")
        self.files = {}
        self.hashes = {}
        docs = []
        for suffix in (".scene.json", ".carver.json"):
            file = self.path + suffix
            path = inside(base, self.root / file)
            data = path.read_bytes()
            self.files[file] = path
            self.hashes[file] = hashlib.sha256(data).hexdigest()
            docs.append(load_doc(data))
        self.scene, self.layout = docs
        self.revision = hashlib.sha256("".join(self.hashes.values()).encode("ascii")).hexdigest()
        self.index = list_index(*docs)

    def context(self):
        return dict(project=str(self.root), level=self.path, revision=self.revision)

    def row(self, key):
        obj = self.index[key]
        kind = key.split(":")[0]
        layer = obj.get("layer", {})
        row = dict(key=key, name=obj.get("name", ""), type=item_type(kind, obj))
        if layer.get("locked"):
            row["layerLocked"] = True
        if layer.get("visible") is False:
            row["guidesHidden"] = True
        return row

    def summary(self):
        return {**self.context(), "objects": len(self.index), "units": "m",
                "types": dict(Counter(self.row(k)["type"] for k in self.index)),
                "start": self.scene.get("playerStart"), "readOnly": True}

    def inspect(self, key):
        if key not in self.index:
            raise ValueError("Unknown key. Use list-objects to get a typed ID.")
        return {**self.context(), **self.row(key), "units": "m", "readOnly": True,
                "authored": self.index[key]}

    def listing(self, match, offset, limit):
        if min(offset,limit) < 0:
            raise ValueError("Offset and limit must be nonnegative")
        rows = [self.row(k) for k in self.index]
        if match:
            rows = [row for row in rows if match.casefold() in
                    f"{row['key']} {row['name']} {row['type']}".casefold()]
        page = rows[offset:offset+limit] if limit else rows[offset:]
        return {**self.context(), "matched": len(rows), "rows": page,
                "nextOffset": offset+len(page) if offset+len(page) < len(rows) else None}
