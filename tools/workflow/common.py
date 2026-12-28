"""Small, local primitives shared by the Carver command-line tools."""
from __future__ import annotations

import hashlib
import json
import os
import subprocess
import time
import uuid
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build" / "Workflow"
REVIEW = ROOT / "docs" / "Review"


def digest(path):
    with path.open("rb") as src:
        return hashlib.file_digest(src, "sha256").hexdigest()


def inside(root, path):
    """Resolve junctions, symlinks and .. before reading project paths."""
    root, path = root.resolve(), path.resolve()
    if not path.is_relative_to(root):
        raise ValueError(f"Path outside {root}: {path}")
    return path


def checked_dir(path):
    inside(ROOT, path)
    if path.resolve() != path.absolute():
        raise ValueError(f"Refusing redirected output folder: {path}")
    path.mkdir(parents=True, exist_ok=True)
    return path


def git(*args, root=None):
    root = ROOT if root is None else root
    proc = subprocess.run(["git", "--no-optional-locks", *args], cwd=root,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=90)
    if proc.returncode:
        raise RuntimeError(proc.stderr.decode("utf8", "replace").strip()[:400])
    return proc.stdout.decode("utf8", "surrogateescape").rstrip("\n")


def revision():
    return dict(branch=git("branch", "--show-current") or "(detached)", head=git("rev-parse", "HEAD"))


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2, sort_keys=True, ensure_ascii=True,
                               allow_nan=False) + "\n", encoding="utf8")


class Run:
    """Keep detailed logs out of the prompt. One new output directory per invocation."""
    def __init__(self, command):
        self.started = time.monotonic()
        stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        self.path = checked_dir(OUT / "runs" / f"{stamp}-{command}-{uuid.uuid4().hex[:8]}")
        self.result = {"command": command, "utc": stamp, "root": str(ROOT), **revision()}
        self.logs = []

    def process(self, name, args, *, cwd=ROOT, env=None, timeout=180):
        log = self.path / (name + ".log")
        self.logs.append(log.name)
        start = time.monotonic()
        with log.open("xb") as out:
            proc = subprocess.run([str(a) for a in args], stdin=subprocess.DEVNULL, stdout=out,
                                  stderr=subprocess.STDOUT, cwd=cwd, env=env, timeout=timeout)
        self.result.setdefault("steps", {})[name] = {
            "exit": proc.returncode, "seconds": round(time.monotonic() - start, 2)}
        return proc.returncode, log.read_text(encoding="utf8", errors="replace")

    def finish(self, code, facts):
        self.result.update(facts)
        self.result.update(status={0: "pass", 1: "fail", 2: "inconclusive"}[code],
                           elapsedSeconds=round(time.monotonic() - self.started, 2))
        write_json(self.path / "report.json", self.result)
        if code and self.logs:
            last = (self.path / self.logs[-1]).read_text(encoding="utf8", errors="replace")
            (self.path / "tail.txt").write_text("\n".join(last.splitlines()[-20:])[-4000:],
                                                encoding="utf8")
        return {"status": self.result["status"], **facts,
                "report": str((self.path / "report.json").relative_to(ROOT))}
