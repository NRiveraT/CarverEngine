"""Small, offline tests. They never launch an engine or read the user's levels."""
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

from levels import Level, load_doc, shape_type
from native import editor_check, image_matches, metrics, render_options


class TestWorkflow(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.project = Path(tmp.name)
        folder = self.project / "levels"
        folder.mkdir()
        self.scene = folder / "demo.scene.json"
        self.scene.write_text('{"objects":[{"id":1,"name":"Block"}]}')
        self.layout = folder / "demo.carver.json"
        self.layout.write_text('{"shapes":[{"id":1,"name":"Gate","mode":"Fill",'
                               '"terrain":{"kind":"Landmass","depth":3.2},"layer":{"visible":false}}]}')

    def read(self):
        return Level("levels/demo.scene.json", self.project)

    def test_inspect_hidden(self):
        before = self.layout.read_bytes()
        item = self.read().inspect("shape:1")
        self.assertTrue(item["guidesHidden"])
        self.assertEqual(item["type"], "Landmass")
        self.assertEqual(item["authored"]["terrain"]["depth"], 3.2)
        self.assertEqual(before, self.layout.read_bytes())

    def test_identity_and_paging(self):
        level = self.read()
        self.assertEqual(level.listing("gate", 0, 1)["matched"], 1)
        self.assertEqual(level.listing("", 0, 1)["nextOffset"], 1)
        self.assertEqual(level.listing("", 1, 0)["rows"][0]["key"], "object:1")
        self.assertRaises(ValueError, level.inspect, "1")

    def test_revision(self):
        old = self.read().revision
        self.scene.write_text("{}")
        self.assertNotEqual(old, self.read().revision)
        old = self.read().revision
        self.layout.write_text("{}")
        self.assertNotEqual(old, self.read().revision)

    def test_unsafe_paths(self):
        for value in ("../outside", str(self.scene), "levels/../../other"):
            self.assertRaises(ValueError, Level, value, self.project)

    def test_missing_pair(self):
        self.assertRaises(FileNotFoundError, Level, "absent", self.project)

    def test_bad_json(self):
        for data in (b'{"id":1,"id":2}', b'{"v":NaN}', b'[]'):
            self.assertRaises(ValueError, load_doc, data)

    def test_duplicate_ids(self):
        self.scene.write_text('{"objects":[{"id":1},{"id":1}]}')
        self.assertRaises(ValueError, self.read)

    def test_types(self):
        self.assertEqual(shape_type({"mode":"Carve"}), "Subtractive")
        self.assertEqual(shape_type({"mode":"Fill"}), "Additive")
        self.assertEqual(shape_type({"primitives":[{"relax":[1]}]}), "Smooth")
        self.assertEqual(shape_type({"terrain":{"kind":"SurfacePath"}}), "Surface path")

    def test_undo_script(self):
        view = self.read()
        self.assertRaises(ValueError, editor_check, view, "shape:1")
        script = editor_check(view, "object:1")[-1]
        for token in ("expect undo=1", "key Ctrl+Z", "expect objects=1"):
            self.assertIn(token, script)

    def test_missing_or_invalid_capture(self):
        self.assertFalse(image_matches(self.scene, "960x540"))
        self.assertFalse(image_matches(self.project / "no.bmp", "960x540"))

    def test_metrics(self):
        data = metrics("CPU Frame interval median 5.100 ms, p95 6.000 ms\n"
                       "GPU samples 61 after 8 warmup, median 2.101 ms, mean 2.305 ms, p95 3.999 ms")
        self.assertEqual(data["gpu"]["samples"], 61)
        self.assertEqual(data["frame"]["p95Ms"], 6.0)
        self.assertEqual(metrics("incomplete"), {})

    def test_measurement_requires_warmup(self):
        self.assertRaises(ValueError, render_options, SimpleNamespace(command="benchmark", frames=2))


class TestAnimationProbe(unittest.TestCase):
    """Exercise the shipped skill on a temporary two-key GLB, never an authored clip."""

    def probe(self, *required, end=(0, 0, 0, -1), duplicate=False):
        names = ["spine", "root", "spine"] if duplicate else ["spine", "root"]
        data = struct.pack("<10f", 0, 1, 0, 0, 0, 1, *end)
        model = json.dumps({
            "asset": {"version": "2.0"}, "nodes": [{"name": n} for n in names],
            "buffers": [{"byteLength": len(data)}],
            "bufferViews": [{"buffer": 0, "byteLength": 8},
                            {"buffer": 0, "byteOffset": 8, "byteLength": 32}],
            "accessors": [{"bufferView": i, "count": 2, "componentType": 5126, "type": t}
                          for i, t in enumerate(("SCALAR", "VEC4"))],
            "animations": [{"samplers": [{"input": 0, "output": 1}],
                            "channels": [{"sampler": 0, "target": {"node": 0, "path": "rotation"}}]}]
        }).encode()
        model += b" " * (-len(model) % 4)
        blob = (struct.pack("<4sIII4s", b"glTF", 2, 28 + len(model) + len(data), len(model), b"JSON")
                + model + struct.pack("<I4s", len(data), b"BIN\0") + data)
        tool = Path(__file__).resolve().parents[2] / ".agents/skills/carver-animation/scripts/inspect_clip.py"
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "sample.glb"
            source.write_bytes(blob)
            args = [flag for name in required for flag in ("--require-node", name)]
            result = subprocess.run([sys.executable, "-B", tool, *args, source],
                                    capture_output=True, text=True, timeout=10)
            self.assertEqual(source.read_bytes(), blob)
            return result

    def test_static_and_absent_channels(self):
        result = self.probe("spine", "root")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["scope"], "source_clip")
        nodes = report["verified_nodes"]
        self.assertEqual(nodes["spine"]["max_local_rotation_deg_from_first_key"], 0)
        self.assertIsNone(nodes["root"]["max_local_rotation_deg_from_first_key"])

    def test_rotation_angle(self):
        result = self.probe("spine", end=(0.5**0.5, 0, 0, 0.5**0.5))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertAlmostEqual(json.loads(result.stdout)["max_local_degrees_from_first_key"]["spine"], 90)

    def test_missing_and_ambiguous_nodes(self):
        for name, duplicate in [("Spine", False), ("spine", True)]:
            with self.subTest(name=name):
                result = self.probe(name, duplicate=duplicate)
                self.assertEqual(result.returncode, 1)
                self.assertIn(name, result.stderr)
                self.assertEqual(result.stdout, "")


if __name__ == "__main__":
    unittest.main()
