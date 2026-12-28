"""Carver local workflow. Python 3.12+, standard library only."""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

from common import ROOT, Run
from levels import Level
import builds
import desk
import native


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise ValueError(message)


def parse():
    cli = Parser(description=__doc__, allow_abbrev=False)
    sub = cli.add_subparsers(dest="command", required=True)
    sub.add_parser("brief", help="one task, live branch and latest local checks")
    p = sub.add_parser("compare", help="Git ref to working files, or ref to ref")
    p.add_argument("start", nargs="?", default="HEAD")
    p.add_argument("end", nargs="?")
    p = sub.add_parser("limits", help="detect drift in reviewed source anchors")
    p.add_argument("ids", nargs="*", type=str.upper)
    p = sub.add_parser("build", help="independent offline MSVC/Ninja build")
    p.add_argument("target", choices=builds.PROFILES)
    p.add_argument("--jobs", type=int, default=min(6, os.cpu_count() or 1))
    p = sub.add_parser("run-tests", help="six isolated regressions with controls")
    p.add_argument("--profile", choices=["release", "editor"], default="editor",
                   help="editor uses 'build checks', release uses your existing build/Release")
    p = sub.add_parser("bindings", help="isolated GameEngine generator, no integration")
    p.add_argument("--reference", type=Path, default=ROOT.parent/"GameEngine")
    p.add_argument("--source", type=Path, help="directory of marked headers (default: reference fixture)")
    sub.add_parser("grounding", help="check standalone terrain and collision in ordinary and streamed Play")
    sub.add_parser("self-test", help="workflow unit tests, no gameplay binaries")
    for name, description in [
        ("inspect-level", "summary or one object's authored properties"),
        ("list-objects", "search typed IDs and object types"),
        ("validate-assets", "run native actor, model dependency and world checks"),
        ("capture-view", "offscreen Vulkan frame on a disposable copy"),
        ("benchmark", "CPU and GPU timings from a guarded native run"),
        ("undo-smoke", "duplicate a named scene object through the editor and undo"),
        ("cook", "verified regional cook in a disposable project"),
        ("package", "stage a local tools-off smoke package and check both launch modes")]:
        p = sub.add_parser(name, help=description)
        p.add_argument("level", help="level name or project-relative levels/*.scene.json")
        p.add_argument("--project", type=Path, default=ROOT, help="trusted legacy project containing levels and assets")
        if name == "list-objects":
            p.add_argument("--match", default="")
            p.add_argument("--offset", type=int, default=0)
            p.add_argument("--limit", type=int, default=12, help="page length, use 0 for all")
        elif name == "inspect-level":
            p.add_argument("--id", dest="key", help="typed ID from list-objects, e.g. shape:3")
        else:
            p.add_argument("--revision", help="require the exact authored pair hash from inspection")
            if name == "package":
                p.set_defaults(profile="runtime", play=True)
            else:
                p.add_argument("--profile", choices=["release", "editor"] if name=="undo-smoke"
                               else ["release", "editor", "runtime"], default="release")
            if name in ("validate-assets", "cook"):
                continue
            p.add_argument("--quality", choices=["laptop", "balanced", "high"], default="balanced")
            p.add_argument("--texture-mib", type=int, default=48, help="explicit pool size for this run")
            p.add_argument("--size", default="960x540")
            p.add_argument("--frames", type=int)
            p.add_argument("--camera", help="x,y,z,yaw,pitch (use --camera=-1,2,3,4,5 for negative x)")
            if name == "undo-smoke":
                p.add_argument("--id", dest="key", required=True)
                p.set_defaults(play=False)
            elif name != "package":
                p.add_argument("--play", action="store_true")
    return cli.parse_args()


def execute(a, run):
    if a.command == "compare":
        return desk.compare(run, a.start, a.end)
    if a.command == "limits":
        return desk.limits(run, a.ids)
    if a.command == "build":
        return builds.build(run, a.target, a.jobs)
    if a.command == "run-tests":
        return builds.probes(run, a.profile)
    if a.command == "bindings":
        return builds.bindings(run, a.reference, a.source)
    if a.command == "grounding":
        return native.grounding(run)
    if a.command == "self-test":
        code, text = run.process("workflow", [sys.executable, "-B", Path(__file__).with_name("test_workflow.py")])
        return int(bool(code)), {"summary": text.strip()[-220:]}
    return native.drive(run, Level(a.level, a.project), a)


def main():
    run = None
    try:
        a = parse()
        if a.command == "brief":
            return 0, desk.brief()
        if a.command in ("inspect-level", "list-objects"):
            view = Level(a.level, a.project)
            if a.command == "list-objects":
                return 0, view.listing(a.match, a.offset, a.limit)
            return 0, view.inspect(a.key) if a.key else view.summary()
        run = Run(a.command)
        code, facts = execute(a, run)
    except (OSError, RuntimeError, ValueError, KeyError, TypeError, AttributeError, subprocess.SubprocessError) as exc:
        code, facts = 2, {"error": str(exc)[:400]}
    if run:
        try:
            return code, run.finish(code, facts)
        except OSError as exc:
            return 2, {"status": "inconclusive", "error": str(exc)}
    return code, {"status": "inconclusive", **facts}


if __name__ == "__main__":
    exit_code, result = main()
    print(json.dumps(result, separators=(",", ":"), ensure_ascii=True, allow_nan=False))
    sys.exit(exit_code)
