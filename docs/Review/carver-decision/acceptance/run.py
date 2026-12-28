"""Offline checks for an existing trusted CarverEngine x64 Release build, run in a VS developer shell."""
from __future__ import annotations
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shlex
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
SEED = b'{"base":"walk","corrections":[]}'


def inventory(directory):
    return {f.relative_to(directory).as_posix(): hashlib.sha256(f.read_bytes()).hexdigest()
            for f in directory.rglob("*") if f.is_file()}


def check_inputs(root, build):
    cache = (build/"CMakeCache.txt").read_text(encoding="utf-8-sig").splitlines()
    if not {"CMAKE_BUILD_TYPE:STRING=Release", "CMAKE_GENERATOR:INTERNAL=Ninja",
            "CAVE_TOOLS:BOOL=ON"}.issubset(cache):
        raise RuntimeError("Expected a tools-enabled Release build using Ninja")
    home = next(x.split("=",1)[1] for x in cache if x.startswith("CMAKE_HOME_DIRECTORY:"))
    if not root.samefile(home):
        raise RuntimeError("CMake build and supplied source project do not match")
    inputs = {
        "CMakeFiles/CarverEngineTests.dir/tests/test_moves.cpp.obj": ["tests/test_moves.cpp"],
        "lib/engine.lib": ["src/engine/"+s for s in
            ("App.cpp", "App.h", "Paths.cpp", "scene/MoveLibrary.cpp")] +
            ["src/game/ActorAsset.h", "src/game/ActorAsset.cpp", "src/game/Gameplay.cpp"],
        "lib/carver.lib": ["src/carver/"+s for s in
            ("LevelFiles.cpp", "LandStore.cpp", "Layout.h", "RegionCook.cpp", "SharedCuts.cpp")],
    }
    for output, sources in inputs.items():
        binary = build/output
        timestamp = binary.stat().st_mtime_ns
        for source in sources:
            if (root/source).stat().st_mtime_ns > timestamp:
                raise RuntimeError(f"{source} newer than {binary.name}. Rebuild before testing")
        digest = hashlib.sha256()
        with binary.open("rb") as stream:
            for block in iter(lambda: stream.read(1024*1024), b""):
                digest.update(block)
        print(f"{binary.name} SHA256 {digest.hexdigest()}", flush=True)


def compile_probe(build, dest):
    # Only read include paths and defines from the test compilation. No CMake changes.
    compiler = shutil.which("cl.exe")
    if not compiler or not shutil.which("link.exe"):
        raise RuntimeError("Use an x64 Visual Studio developer terminal")
    db = json.loads((build / "compile_commands.json").read_text(encoding="utf-8-sig"))
    ref = next(x for x in db if Path(x["file"]).name == "test_region_cook.cpp")
    args = shlex.split(ref["command"], posix=False)
    settings = [x.replace('"', '') for x in args if x.startswith(("-I", "-D", "/I", "/D"))]
    if not any(s.endswith("CAVE_TOOLS=1") for s in settings):
        raise RuntimeError("Need a Release build with CAVE_TOOLS enabled")
    data = (build / "build.ninja").read_text(encoding="utf-8").splitlines()
    i = next(i for i,x in enumerate(data) if x.startswith("build ") and "CarverEngineTests.exe:" in x)
    libs = next(x for x in data[i:i+15] if x.strip().startswith("LINK_LIBRARIES =")).split("=",1)[1]
    libraries = [str(build/item) if Path(item).parent != Path(".") else item for item in libs.split()]
    move_tests = build / "CMakeFiles/CarverEngineTests.dir/tests/test_moves.cpp.obj"
    if not move_tests.is_file():
        raise RuntimeError("Build CarverEngineTests first in an isolated copy")
    exe = dest / "bin/check.exe"
    subprocess.run([compiler, "/nologo", "/std:c++20", "/EHsc", "/MD", "/bigobj",
                    "/utf-8", "/permissive-", "/Zc:preprocessor", "/wd4605",
                    *settings, str(HERE/"check.cpp"), str(move_tests), "/Fe:"+str(exe),
                    "/link", "/INCREMENTAL:NO", "/SUBSYSTEM:CONSOLE", *libraries],
                   cwd=dest, check=True, timeout=240)
    shutil.copyfile(build/"bin/SDL3.dll", exe.with_name("SDL3.dll"))
    return exe


def run(root, build):
    check_inputs(root,build)
    moves = root / "assets/moves"
    snapshot = inventory(moves)
    if not snapshot:
        raise RuntimeError("The project must contain a move library")
    temp_base = Path(tempfile.gettempdir()).resolve()
    # No existing project can be specified as the fixture, including via a reused session.
    with tempfile.TemporaryDirectory(prefix="carver-acceptance-", dir=temp_base) as tmp:
        d = Path(tmp).resolve()
        if d.parent != temp_base or d.is_relative_to(root) or root.is_relative_to(d):
            raise RuntimeError("Unexpected temporary location")
        marker = secrets.token_hex(16)
        (d/".acceptance-fixture").write_text(marker, encoding="ascii")
        (d/"CMakeLists.txt").write_text("project(CarverProbe)\n", encoding="ascii")
        for sub in ("levels", "bin", "local", "assets/people", "assets/catalog", "assets/imported"):
            (d/sub).mkdir(parents=True)
        shutil.copytree(moves, d/"assets/moves")
        shutil.copytree(root/"assets/people/medic", d/"assets/people/medic")
        shutil.copyfile(root/"assets/people/medic.person.json", d/"assets/people/medic.person.json")
        (d/"assets/moves/test_change.move.json").write_bytes(SEED)
        before = inventory(d/"assets/moves")
        exe = compile_probe(build,d)
        env = dict(os.environ, LOCALAPPDATA=str(d/"local"), APPDATA=str(d/"local"))
        bad, invalid = [], []
        for name in ("root", "guard", "moves", "player", "recovery", "door", "mountain", "begin"):
            result = subprocess.run([str(exe),str(d),marker,name], cwd=d, env=env,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    timeout=180, encoding="utf-8", errors="replace")
            log = result.stdout.replace(str(d),"<fixture>")
            status = result.returncode
            if name == "moves":
                if not re.search(r"test cases:\s*1\s*\|\s*1 passed", log):
                    status = 2
                    log += "Expected one successful underlying doctest. Check its filter.\n"
                after = inventory(d/"assets/moves")
                if status == 0 and before != after:
                    status = 1
                    log += "The move folder changed during the underlying test.\n"
            if status == 0:
                flag = "INFO" if name in ("root","guard") else "PASS"
            elif status == 1:
                flag = "FAIL"
                bad.append(name)
            else:
                flag = "ERROR"
                invalid.append(name)
            print(f"[{flag}] {name}  {log.strip()}", flush=True)
            if name == "moves" and status == 2:
                raise RuntimeError("Move control invalid. Stop before further tests")
        if snapshot != inventory(moves):
            raise RuntimeError("Source move inventory changed during run. Check concurrent edits")
        print(f"Source move inventory unchanged ({len(snapshot)} files).")
        print(f"Regressions {len(bad)}/6. Invalid controls {len(invalid)}.")
        return 2 if invalid else int(bool(bad))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("project", type=Path)
    p.add_argument("--build", type=Path, help="Defaults to the project's build/Release")
    args = p.parse_args()
    try:
        root = args.project.resolve(strict=True)
        sys.exit(run(root,(args.build or root/"build/Release").resolve(strict=True)))
    except (OSError, RuntimeError, subprocess.SubprocessError, StopIteration) as e:
        print(f"Runner error ({type(e).__name__}) {e}", file=sys.stderr)
        sys.exit(2)
