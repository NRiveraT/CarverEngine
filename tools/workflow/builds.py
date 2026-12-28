"""Offline Windows builds. Keep the user's configured Release tree intact."""
from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from common import ROOT, OUT, REVIEW, checked_dir, digest, git

RELEASE = ROOT / "build" / "Release"
PROFILES = {"runtime": "CarverEngine", "editor": "CarverEngine", "checks": "CarverEngineTests"}


def vs_env():
    where = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    home = subprocess.check_output([where, "-latest", "-products", "*", "-requires",
                                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                                    "-property", "installationPath"], timeout=20, text=True).strip()
    if not home:
        raise RuntimeError("Missing Visual Studio C++ build tools.")
    setup = (Path(home) / "VC/Auxiliary/Build/vcvars64.bat").resolve(strict=True)
    env = os.environ.copy()
    env["CARVER_VCVARS"] = str(setup)
    output = subprocess.check_output('cmd /d /u /c call "%CARVER_VCVARS%" >nul && set',
                                     executable=os.environ["ComSpec"], env=env,
                                     timeout=60).decode("utf-16le")
    env.update({k.upper(): v for line in output.splitlines()
                for k, sep, v in [line.partition("=")] if k and sep})
    env["PATH"] = str(Path(home) / "Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja") + ";" + env["PATH"]
    if not shutil.which("cl.exe", path=env["PATH"]):
        raise RuntimeError("Visual Studio did not provide an x64 compiler.")
    return env


def cache(folder):
    lines = (folder / "CMakeCache.txt").read_text(encoding="utf-8-sig").splitlines()
    return {entry.split(":", 1)[0]: value for line in lines if not line.startswith(("#", "//"))
            for entry, sep, value in [line.partition("=")] if sep and ":" in entry}


def profile_path(name):
    return RELEASE if name == "release" else OUT / ("runtime" if name == "runtime" else "editor")


def check_build(folder, tools):
    cfg = cache(folder)
    if (not Path(cfg["CMAKE_HOME_DIRECTORY"]).samefile(ROOT)
            or cfg["CMAKE_BUILD_TYPE"] != "Release" or cfg["CMAKE_GENERATOR"] != "Ninja"
            or cfg["CAVE_TOOLS"] != ("ON" if tools else "OFF")):
        raise ValueError(f"Wrong source, tool mode or build type in {folder}")
    return cfg


def build(run, profile, jobs):
    if jobs < 1:
        raise ValueError("Jobs must be positive.")
    editor = profile != "runtime"
    folder = checked_dir(profile_path(profile))
    env = vs_env()
    src = cache(RELEASE)
    if not Path(src["CMAKE_HOME_DIRECTORY"]).samefile(ROOT):
        raise ValueError("The reference Release configuration belongs to another checkout.")
    flags = [f"-D{k}={v}" for k, v in src.items()
             if (k.startswith("FETCHCONTENT_SOURCE_DIR_") or k in ("DXC", "VULKAN_HEADERS")) and v]
    for flag in flags:
        if not Path(flag.split("=", 1)[1]).exists():
            raise ValueError(f"Missing local build dependency {flag}")
    if editor:
        font = RELEASE / "bin/fonts/lucide.ttf"
        if digest(font) != "3266f3a86f885dbff6964edb5371cd7acb45905f2a26c3fd9089ba71c351055b":
            raise ValueError("Release Lucide font differs from the pinned CMake checksum.")
        dest = checked_dir(folder / "bin/fonts") / font.name
        if not dest.exists():
            shutil.copyfile(font, dest)
    toggle = "ON" if editor else "OFF"
    run.result.update(profile=profile, build=str(folder), jobs=jobs)
    code, _ = run.process("configure", ["cmake", "-S", ROOT, "-B", folder, "-G", "Ninja",
                                       "-DCMAKE_BUILD_TYPE=Release", "-DFETCHCONTENT_FULLY_DISCONNECTED=ON",
                                       f"-DCAVE_TOOLS={toggle}", f"-DCAVE_TESTS={toggle}", *flags],
                          env=env, timeout=300)
    if code:
        return 2, {"error": "Offline configure failed. See configure.log."}
    check_build(folder, editor)
    target = PROFILES[profile]
    code, text = run.process("compile", ["cmake", "--build", folder, "--parallel", jobs,
                                        "--target", target], env=env, timeout=3600)
    units = [line.split(" object ", 1)[1] for line in text.splitlines() if "Building CXX object " in line]
    run.result["translationUnits"] = units
    if code:
        errors = [s.strip()[:230] for s in text.splitlines() if re.search(r"error [CL]\d+|error:|FAILED:",s)]
        return 1, {"error": (errors or ["Build failed. See compile.log."])[0]}
    exe = folder / "bin" / (target + ".exe")
    run.result.update(binarySha256=digest(exe), cacheSha256=digest(folder / "CMakeCache.txt"))
    return 0, {"target": target, "compiled": len(units), "binary": str(exe.relative_to(ROOT))}


def probes(run, profile):
    directory = REVIEW / "carver-decision/acceptance"
    folder = profile_path(profile)
    check_build(folder, True)
    run.result.update(profile=profile, runnerSha256=digest(directory / "run.py"),
                      probeSha256=digest(directory / "check.cpp"))
    code, text = run.process("probes", [sys.executable, "-B", directory / "run.py", ROOT,
                                      "--build", folder], env=vs_env(), timeout=1800)
    failed = re.findall(r"^\[FAIL\] (\w+)", text, re.M)
    cases = re.findall(r"^\[(?:FAIL|PASS)\] (\w+)", text, re.M)
    proof = re.search(r"Source move inventory unchanged \((\d+) files\)", text)
    if (code != int(bool(failed)) or not proof or len(cases) != 6 or
            set(cases) != {"begin", "moves", "player", "recovery", "door", "mountain"} or
            any(f"[INFO] {key} " not in text for key in ("guard", "root")) or
            f"Regressions {len(failed)}/6. Invalid controls 0." not in text):
        return 2, {"error": "Missing or invalid control. See probes.log.", "detail": text.strip()[-240:]}
    return code, {"failed": failed, "passed": 6-len(failed), "movesUnchanged": int(proof[1])}


def bindings(run, reference, source):
    """Run the existing generator externally. Generated examples stay outside Carver's source."""
    reference = reference.resolve(strict=True)
    script = reference / "scripts/exposegen.py"
    folder = source.resolve(strict=True) if source else reference / "tests/fixtures"
    headers = ([folder / "expose_fixture.h"] if not source else
               sorted(p for p in folder.rglob("*") if p.suffix.lower() in {".h", ".hpp", ".hh"}))
    if not headers:
        raise ValueError("No headers in the selected source directory.")
    out, reg = run.path/"ExposedActors.cpp", run.path/"RegisterTypes.cpp"
    run.result.update(generatorSha256=digest(script), generatorHead=git("rev-parse", "HEAD", root=reference),
                      source=str(folder), headers=len(headers))
    args = [sys.executable, "-B", script, "--src-root", folder, "--emit-for", folder,
            "--out", out, "--register-out", reg]
    code, text = run.process("bindings", args + headers)
    if code or not out.exists() or not reg.exists():
        return 1, {"error": "Generator did not produce both files.", "detail": text.strip()[-240:]}
    if not source:
        code, _ = run.process("generator-tests", [sys.executable, "-B", reference / "tests/exposegentest.py"])
        if code:
            return 1, {"error": "GameEngine fixture checks failed."}
    return 0, {"scope": "GameEngine reference only", "headers": len(headers),
               "fixture": not source, "files": [out.name, reg.name]}
