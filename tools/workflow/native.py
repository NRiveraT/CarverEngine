"""Drive the existing engine in a private project. Never invoke the editor on user content."""
from __future__ import annotations

import math
import os
import re
import shutil
import struct
import tempfile
from pathlib import Path

from builds import check_build, profile_path
from common import ROOT, OUT, checked_dir, digest, inside, write_json


def copy_inputs(source, dest, *, assets=False):
    """Copy regular files, never hard-link authored assets into writable fixtures."""
    if source.is_symlink() or source.is_junction() or not source.is_dir():
        raise ValueError(f"Expected a real directory at {source}")
    dest.mkdir(parents=True)
    for p in source.iterdir():
        if p.name in {".git", ".svn", ".cache", "__pycache__"}:
            continue
        if p.is_symlink() or p.is_junction():
            raise ValueError(f"Redirected input: {p}")
        if assets and (p.name.endswith((".bak", ".partial", ".old")) or ".recovery-" in p.name
                       or p.name == "incoming" and p.parent.name == "catalog"):
            continue
        if p.is_dir():
            copy_inputs(p, dest / p.name, assets=assets)
        elif p.is_file():
            shutil.copyfile(p, dest / p.name)
        else:
            raise ValueError(f"Unsupported input: {p}")


def stage_binary(folder, build, tools):
    check_build(build, tools)
    # Compatibility with Paths.cpp. This directory is unique and never a source project.
    (folder / "CMakeLists.txt").write_text("# Carver isolated runtime root\n", encoding="ascii")
    bin_dir = folder / "bin"
    bin_dir.mkdir()
    for file in ("CarverEngine.exe", "SDL3.dll"):
        shutil.copyfile(build / "bin" / file, bin_dir / file)
    for directory in (["shaders", "fonts"] if tools else ["shaders"]):
        copy_inputs(build / "bin" / directory, bin_dir / directory)
    return bin_dir / "CarverEngine.exe"


def stage(folder, build, level, tools):
    exe = stage_binary(folder, build, tools)
    copy_inputs(level.root / "assets", folder / "assets", assets=True)
    for rel, src in level.files.items():
        dst = folder / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
        if digest(dst) != level.hashes[rel]:
            raise RuntimeError(f"Changed during staging: {rel}")
    for suffix in (".ground.json", ".land.txt", ".land", ".scene.json.lighting",
                   ".scene.json.probegi", ".scene.json.probegi.reflections", ".scene.json.lighttiles"):
        rel = level.path + suffix
        src = inside(level.root / "levels", level.root / rel)
        if src.is_file():
            shutil.copyfile(src, folder / rel)
    return exe


def world(run, args, folder):
    status, log = run.process("world", [*args, "--check-world"], **folder)
    match = re.search(r"World check completed with (\d+) errors and (\d+) warnings across (\d+) terrain chunks", log)
    if not match:
        return 2, {"error": "World check incomplete", "detail": log.strip()[-235:]}
    errors, warnings, chunks = map(int, match.groups())
    facts = dict(errors=errors, warnings=warnings, terrainChunks=chunks)
    if errors or status:
        facts["firstIssue"] = next((ln[:240] for ln in log.splitlines() if ln.startswith("Error")), "")
    return int(bool(errors or status)), facts


def cook(run, args, folder):
    status, log = run.process("cook", [*args, "--cook-regions"], timeout=600, **folder)
    artifact = Path(str(args[1]) + ".regions")
    matched = re.search(r"Verified (\d+) Carver regions", log)
    if status or not matched or not artifact.is_file() or not artifact.stat().st_size:
        return 1 if status == 6 else 2, {"error": "Cook did not verify", "detail": log.strip()[-220:]}
    info = dict(regions=int(matched[1]), cookedBytes=artifact.stat().st_size, sha256=digest(artifact))
    run.result["cook"] = info
    return 0, info


def render_options(a):
    bench = a.command == "benchmark"
    frames = a.frames if a.frames is not None else (90 if bench else 16)
    if frames < 1 or bench and frames < 10:
        raise ValueError("Supply a positive frame count and allow 8 warmup frames for benchmarks.")
    if not re.fullmatch(r"[0-9]+x[0-9]+", a.size):
        raise ValueError("Expected a size such as 1280x720.")
    camera = []
    if a.camera is not None:
        camera = [float(x) for x in a.camera.split(",")]
        if len(camera) != 5 or not all(math.isfinite(x) for x in camera):
            raise ValueError("Expected finite x,y,z,yaw,pitch values")
    return dict(renderer="vulkan", size=a.size, frames=frames, quality=a.quality,
                texturePoolMiB=a.texture_mib, camera=camera, play=a.play)


def metrics(text):
    result = {}
    for label, key in (("Frame interval", "frame"), ("Game", "game"), ("Render submit", "submit")):
        m = re.search(rf"CPU {label} median ([\d.]+) ms, p95 ([\d.]+) ms", text)
        if m:
            result[key] = dict(medianMs=float(m[1]), p95Ms=float(m[2]))
    gpu = re.search(r"GPU samples (\d+) after 8 warmup, median ([\d.]+) ms, mean ([\d.]+) ms, p95 ([\d.]+) ms", text)
    if gpu:
        result["gpu"] = dict(samples=int(gpu[1]), medianMs=float(gpu[2]), p95Ms=float(gpu[4]))
    for pattern, names in ((r"Draws (\d+), triangles (\d+)", ["draws", "triangles"]),
                           (r"Process memory (\d+) MiB, peak (\d+) MiB", ["processMiB", "peakMiB"])):
        match = re.search(pattern, text)
        if match:
            result.update(zip(names, map(int, match.groups())))
    return result


def image_matches(path, size):
    if not path.is_file() or path.stat().st_size < 54:
        return False
    with path.open("rb") as f:
        head = f.read(54)
    width, height = struct.unpack_from("<ii", head, 18)
    declared = struct.unpack_from("<I", head, 2)[0]
    return (head[:2] == b"BM" and f"{width}x{abs(height)}" == size and
            declared == path.stat().st_size and declared >= width * abs(height) * 3)


def editor_check(level, key):
    item = level.inspect(key)
    if not key.startswith("object:") or not item["name"] or item.get("layerLocked") or item.get("guidesHidden"):
        raise ValueError("Use an editable named scene object for the undo check.")
    if sum(o.get("name") == item["name"] for o in level.index.values()) != 1:
        raise ValueError("Ambiguous editor selection. No edit attempted.")
    count = len(level.scene["objects"])
    script = (f"2 expect objects={count}; 2 expect selected=1; 2 expect undo=0; 3 key Ctrl+D; "
              f"6 expect objects={count+1}; 6 expect undo=1; 7 key Ctrl+Z; "
              f"10 expect objects={count}; 10 expect undo=0")
    return ["--select", item["name"], "--script", script]


def render(run, args, folder, a, level, *, label="view", extra=()):
    cfg = render_options(a)
    run.result["settings"] = cfg
    bmp = run.path / (label+".bmp")
    options = ["--renderer", "vulkan", "--offscreen", "--offscreen-size", cfg["size"],
               "--quality", cfg["quality"], "--texture-memory", cfg["texturePoolMiB"],
               "--frames", cfg["frames"], "--screenshot", bmp]
    if a.command == "undo-smoke":
        if cfg["play"] or cfg["frames"] < 12:
            raise ValueError("The editor test needs at least 12 frames in edit mode.")
        options += editor_check(level, a.key)
        run.result["editorScript"] = options[-1]
    else:
        options.append("--hide-ui")
    if cfg["camera"]:
        options += ["--camera", a.camera]
    if cfg["play"]:
        options.append("--play")
    if a.command == "benchmark":
        options += ["--bench", "--no-vsync"]
    code, stdout = run.process(label, [*args, *options, *extra], **folder)
    render_log = Path(str(bmp)+".render.txt")
    text = render_log.read_text("utf8", errors="replace") if render_log.is_file() else ""
    if code or not image_matches(bmp, cfg["size"]):
        return 2, {"error": f"{label} incomplete. Native exit {code}.", "detail": (stdout+text).strip()[-260:]}
    samples = metrics(text)
    run.result[label] = {"imageSha256": digest(bmp), "metrics": samples}
    if a.command == "benchmark" and ("frame" not in samples or not samples.get("gpu", {}).get("samples")):
        return 2, {"error": "Missing CPU or GPU samples", "measured": samples}
    return 0, {"image": str(bmp.relative_to(ROOT)), "texturePoolMiB": cfg["texturePoolMiB"], **samples}


def package(run, folder, level, args, cwd, a):
    # The tools-off executable uses a temporary legacy root marker until project descriptors land.
    name = level.path + ".scene.json"
    if not re.fullmatch(r"[\w ./-]+", name):
        raise ValueError("This level name is unsafe in a Windows launcher.")
    code, facts = cook(run, args, cwd)
    if code:
        return code, facts
    # Prove ordinary and streamed launch independently. A successful frame is not a grounding test.
    for label, mode in (("ordinary", []), ("streamed", ["--stream-regions"])):
        code, image = render(run, args, cwd, a, level, label=label, extra=mode)
        if code:
            return code, image
    # Discard profile, recovery data and test-created assets. Package only the inputs and verified cook.
    clean = run.path / "staging"
    clean.mkdir()
    exe = stage(clean, profile_path("runtime"), level, False)
    if digest(exe) != run.result["exeSha256"]:
        raise RuntimeError("Runtime changed during the smoke test.")
    rel = name+".regions"
    shutil.copyfile(folder/rel, clean/rel)
    if digest(clean/rel) != facts["sha256"]:
        raise RuntimeError("Cooked file changed during staging.")
    script = ('@echo off\nsetlocal DisableDelayedExpansion\ncd /d "%~dp0" || exit /b 1\n'
              f'bin\\CarverEngine.exe "{name}" --play --stream-regions\nexit /b %errorlevel%\n')
    (clean / "Play.cmd").write_text(script, encoding="utf8")
    files = {p.relative_to(clean).as_posix(): digest(p) for p in sorted(clean.rglob("*")) if p.is_file()}
    write_json(clean/"package.json", {**level.context(), "project": ".", "files": files,
                                     "format": "local smoke package", "groundingVerified": False})
    dest = run.path / "game"
    clean.rename(dest)
    return 0, {"folder": str(dest.relative_to(ROOT)), "files": len(files),
               "type": "local loose-assets smoke package", "groundingVerified": False}


def drive(run, level, a):
    profile = a.profile
    build = profile_path(profile)
    run.result.update(level.context(), profile=profile, sourceHashes=level.hashes)
    if getattr(a, "revision", None) and a.revision != level.revision:
        raise ValueError("Stale level revision. Inspect the pair again before running.")
    with tempfile.TemporaryDirectory(prefix="carver-check-") as tmp:
        temp = Path(tmp).resolve()
        if temp.is_relative_to(level.root) or temp.is_relative_to(ROOT):
            raise RuntimeError("Use a temporary directory outside the selected project and engine.")
        folder = temp / "project"
        folder.mkdir()
        exe = stage(folder, build, level, profile != "runtime")
        run.result["exeSha256"] = digest(exe)
        local = temp / "profile"
        local.mkdir()
        cwd = dict(cwd=folder, env=dict(os.environ, APPDATA=str(local), LOCALAPPDATA=str(local)))
        args = [exe, folder / (level.path + ".scene.json")]
        if a.command == "validate-assets":
            result = world(run, args, cwd)
        elif a.command == "cook":
            code, facts = cook(run, args, cwd)
            if not code:
                dest = run.path / (args[1].name+".regions")
                shutil.copyfile(Path(str(args[1])+".regions"), dest)
                facts["output"] = str(dest.relative_to(ROOT))
            result = code, facts
        elif a.command == "package":
            result = package(run, folder, level, args, cwd, a)
        else:
            result = render(run, args, cwd, a, level)
        for rel, path in level.files.items():
            if digest(path) != level.hashes[rel]:
                raise RuntimeError(f"Source level changed during the run: {rel}")
        return result


def grounding(run):
    """The only solid in this loose package is a Carver box. No saved region exists for the first launch."""
    build = profile_path("runtime")
    with tempfile.TemporaryDirectory(prefix="carver-ground-") as tmp:
        temp = Path(tmp).resolve()
        if temp.is_relative_to(ROOT):
            raise RuntimeError("The floor test needs a temporary directory outside the engine.")
        root, local = temp / "game", temp / "profile"
        local.mkdir()
        (root / "levels").mkdir(parents=True)
        (root / "assets").mkdir()
        exe = stage_binary(root, build, False)
        run.result.update(profile="runtime", exeSha256=digest(exe))
        cwd = dict(cwd=root, env=dict(os.environ, APPDATA=str(local), LOCALAPPDATA=str(local),
                                     TEMP=str(temp), TMP=str(temp)))
        scene = {"playerStart": [0, .05, 0], "objects": [], "actors": [],
                 "render": {"lightingMode": "Approximate", "skyOcclusion": False, "hybridLighting": False,
                            "autoReflections": False, "fogZones": [], "reflectionProbes": []}}
        floor = {"id": 1, "name": "Floor", "mode": "Fill", "pos": [0, -1, 0], "exact": True,
                 "floorCut": False, "primitives": [{"kind": "Box", "size": [6, 1, 6], "rounding": 0}]}
        layout = {"version": 4, "background": "Empty", "orderedShapes": True, "nextId": 2,
                  "params": {"noiseAmp": 0}, "shapes": [floor], "chambers": [], "passages": []}
        inputs = {}
        for name, data in (("Floor", layout), ("Void", {**layout, "shapes": []}), ("Legacy", None)):
            for suffix, value in (("scene", scene), ("carver", data)):
                if value is None:
                    continue
                file = root / "levels" / f"{name}.{suffix}.json"
                write_json(file, value)
                inputs[file] = digest(file)
        level = root / "levels" / "Floor.scene.json"
        results, failed = {}, []
        for mode in ("ordinary", "streamed", "void", "legacy"):
            if mode == "streamed":
                code, info = cook(run, [exe, level], cwd)
                if code or not info["regions"]:
                    return code or 2, {"error": "The control floor did not cook.", "detail": info}
            expected = int(mode in ("ordinary", "streamed"))
            source = level if expected else level.with_name(mode.title() + ".scene.json")
            if Path(str(source) + ".regions").exists() != (mode == "streamed"):
                raise RuntimeError("Unexpected terrain package in grounding fixture.")
            bmp = run.path / (mode + ".bmp")
            args = [exe, source, "--play", "--renderer", "vulkan", "--offscreen", "--offscreen-size", "640x360",
                    "--quality", "balanced", "--texture-memory", 48, "--hide-ui", "--step", "0.016666667",
                    "--frames", 32, "--screenshot", bmp, "--script",
                    f"24 expect player.ground={expected}; 25 expect grounded={expected}"]
            if mode == "streamed":
                args.append("--stream-regions")
            status, log = run.process(mode, args, **cwd)
            telemetry = Path(str(bmp) + ".render.txt")
            if telemetry.is_file():
                log += telemetry.read_text(encoding="utf8", errors="replace")
            triangles = metrics(log).get("triangles")
            if status not in (0, 5) or triangles is None or (not status and not image_matches(bmp, "640x360")):
                return 2, {"error": f"Missing {mode} measurement", "exit": status, "detail": log.strip()[-240:]}
            results[mode] = {"exit": status, "triangles": triangles, "expectedGround": bool(expected)}
            if status or bool(triangles) != bool(expected):
                failed.append(mode)
        if level.with_name("Legacy.carver.json").exists():
            raise RuntimeError("Standalone Play wrote a layout for a scene-only level.")
        if any(digest(path) != value for path, value in inputs.items()):
            raise RuntimeError("A grounding test input changed.")
        return int(bool(failed)), {"measurements": results, "failed": failed}
