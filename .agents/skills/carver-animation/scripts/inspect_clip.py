"""Inspect the original sampled rotation keys of Carver moves. No engine, no writes."""

import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import struct
import sys


def key_summary(path, threshold, required=()):
    blob = path.read_bytes()
    magic, version, total = struct.unpack_from("<4sII", blob)
    if (magic, version, total) != (b"glTF", 2, len(blob)):
        raise ValueError("expected a complete binary glTF 2 file")
    json_size, kind = struct.unpack_from("<I4s", blob, 12)
    if kind != b"JSON":
        raise ValueError("missing JSON chunk")
    doc = json.loads(blob[20:20 + json_size])
    size, kind = struct.unpack_from("<I4s", blob, 20 + json_size)
    start = 28 + json_size
    if (kind != b"BIN\0" or start + size > len(blob) or len(doc["buffers"]) != 1
            or "uri" in doc["buffers"][0]):
        raise ValueError("expected one embedded binary buffer")
    if len(doc.get("animations", [])) != 1 or not doc["animations"][0].get("channels"):
        raise ValueError("expected one animation per Carver move")
    anim = doc["animations"][0]
    names = Counter(node.get("name") for node in doc["nodes"])
    verified = {}
    for name in required:
        if not name or names[name] != 1:
            raise ValueError(f"expected one node named {name!r}, found {names[name]}")
        verified[name] = {"tracks": [], "max_local_rotation_deg_from_first_key": None}

    def entry(items, i):
        if type(i) is not int or not 0 <= i < len(items):
            raise ValueError(f"invalid glTF index {i!r}")
        return items[i]

    def read(index, shape):
        acc = entry(doc["accessors"], index)
        if acc["type"] != shape or acc["componentType"] != 5126 or "sparse" in acc:
            raise ValueError("expected dense floats for " + shape)
        view = entry(doc["bufferViews"], acc["bufferView"])
        row = struct.Struct({"SCALAR": "<f", "VEC3": "<3f", "VEC4": "<4f"}[shape])
        stride = view.get("byteStride", row.size)
        offset = view.get("byteOffset", 0)
        first = acc.get("byteOffset", 0)
        count = acc["count"]
        if (view["buffer"] != 0 or "extensions" in view or min(offset, first) < 0
                or stride < row.size or count < 1 or offset + view["byteLength"] > size
                or first + (count - 1) * stride + row.size > view["byteLength"]):
            raise ValueError("unsupported or out-of-bounds data")
        for i in range(count):
            v = row.unpack_from(blob, start + offset + first + stride * i)
            if not all(map(math.isfinite, v)):
                raise ValueError("nonfinite key")
            yield v

    def normalize(q):
        n = math.hypot(*q)
        if n < 1e-9:
            raise ValueError("zero quaternion")
        return tuple(i / n for i in q)

    def degrees(a, b):
        # Equivalent quaternions q and -q must have zero angular separation.
        d = abs(sum(x * y for x, y in zip(a, b)))
        return math.degrees(2 * math.acos(min(d, 1.0)))

    active, translation, scale = {}, [], []
    seen = set()
    rotations = 0
    last = 0.0
    for ch in anim["channels"]:
        target = ch["target"]
        node = entry(doc["nodes"], target["node"])
        name = node.get("name")
        if not isinstance(name, str) or not name or names[name] != 1:
            raise ValueError(f"missing or ambiguous animated node name {name!r}")
        sampler = entry(anim["samplers"], ch["sampler"])
        if sampler.get("interpolation", "LINEAR") not in ("LINEAR", "STEP"):
            raise ValueError("only linear and stepped tracks are supported")
        times = [x for x, in read(sampler["input"], "SCALAR")]
        if times[0] < 0 or any(b <= a for a, b in zip(times, times[1:])):
            raise ValueError("invalid key times")
        last = max(last, times[-1])
        prop = target["path"]
        if prop not in ("rotation", "translation", "scale"):
            raise ValueError("only skeletal transforms are supported")
        if (name, prop) in seen:
            raise ValueError(f"duplicate {prop} channel for {name!r}")
        seen.add((name, prop))
        if name in verified:
            verified[name]["tracks"].append(prop)
        keys = list(read(sampler["output"], "VEC4" if prop == "rotation" else "VEC3"))
        if len(keys) != len(times):
            raise ValueError("mismatched key counts")
        if prop != "rotation":
            if any(k != keys[0] for k in keys):
                (translation if prop == "translation" else scale).append(name)
            continue
        rotations += 1
        keys = [normalize(k) for k in keys]
        peak = max(degrees(keys[0], k) for k in keys)
        if name in verified:
            verified[name]["max_local_rotation_deg_from_first_key"] = round(peak, 6)
        if peak > threshold:
            active[name] = round(peak, 6)

    return dict(scope="source_clip", clip=path.name, sha256=hashlib.sha256(blob).hexdigest(),
                verified_nodes=verified,
                end_seconds=round(last, 6), rotation_tracks=rotations,
                threshold_deg=threshold, changed_rotation_tracks=len(active),
                max_local_degrees_from_first_key=active,
                translated_nodes=translation, scaled_nodes=scale)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clips", nargs="+", type=Path)
    parser.add_argument("--require-node", action="append", default=[], metavar="NAME",
                        help="require one exact match in each GLB and report its tracks, repeat as needed")
    parser.add_argument("--threshold-deg", type=float, default=0.001,
                        help="omit rotations at or below this difference from the first key")
    options = parser.parse_args()
    if not math.isfinite(options.threshold_deg) or not 0 <= options.threshold_deg <= 180:
        parser.error("threshold must be from 0 to 180 degrees")
    try:
        for path in options.clips:
            print(json.dumps(key_summary(path, options.threshold_deg, options.require_node), sort_keys=True))
    except (OSError, ValueError, KeyError, IndexError, TypeError, AttributeError, struct.error) as exc:
        print(f"{path}: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
