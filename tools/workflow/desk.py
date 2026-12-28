"""Read-only Git, task and capacity summaries. Keep terminal output bounded."""
from __future__ import annotations

import csv
import json
from collections import Counter
from pathlib import Path

from common import ROOT, OUT, REVIEW, git, inside, revision


def work():
    lines = git("status", "--porcelain=v1", "-z", "--no-renames", "--untracked-files=normal").split("\0")
    counts = Counter(row[:2] for row in lines if row)
    return dict(staged=sum(count for state, count in counts.items() if state[0] not in " ?"),
                unstaged=sum(count for state, count in counts.items() if state[1] not in " ?"),
                untrackedEntries=counts["??"])


def recent():
    latest = {}
    for file in sorted((OUT/"runs").glob("*/report.json"), reverse=True):
        try:
            obj = json.loads(file.read_text("utf8"))
            name = obj["command"]
            if name == "build":
                name += "-" + obj.get("profile", "unknown")
            if name not in latest:
                latest[name] = {"status": obj["status"], "run": file.parent.name}
        except (ValueError, OSError, KeyError, TypeError):
            continue
    return latest


def brief():
    status = (ROOT/"STATUS.md").read_text("utf-8-sig")
    task = status.partition("## Current task")[2].partition("\n## ")[0].strip()
    if not task:
        raise ValueError("Restore the Current task section in STATUS.md.")
    results = recent()
    return {"checkout": str(ROOT), **revision(), **work(), "handoff": task[:1300],
            "lastRuns": {key: item["status"] for key, item in results.items()},
            "latest": next(iter(results.values()), {}).get("run"), "reports": "build/Workflow/runs"}


def compare(run, start, end):
    def resolve(ref):
        return git("rev-parse", "--verify", "--end-of-options", ref+"^{commit}")
    first = resolve(start)
    revs = [first] if end is None else [first, resolve(end)]
    paths = git("diff", "--no-ext-diff", "--no-renames", "--name-status", "-z", *revs, "--").split("\0")
    entries = list(zip(paths[::2], paths[1::2]))
    if end is None:
        entries.extend(("?", p) for p in git("ls-files", "-o", "--exclude-standard", "-z").split("\0") if p)
    run.result.update(fromRevision=first, toRevision=revs[1] if end else "working files", changes=entries)
    return 0, {"changed": len(entries), "byStatus": dict(Counter(row[0] for row in entries)),
               "topFolders": dict(Counter(p.partition("/")[0] if "/" in p else "(root)"
                                           for _, p in entries).most_common(8))}


def limits(run, requested):
    audit = REVIEW/"carver-design-review"
    def rows(name):
        with (audit/name).open(encoding="utf-8-sig",newline="") as stream:
            return list(csv.DictReader(stream, delimiter="\t"))
    findings = {r["id"]: r for r in rows("reviewed-limits.tsv")}
    ids = sorted(set(requested) or findings.keys())
    missing = set(ids)-findings.keys()
    if missing:
        raise ValueError("Unknown IDs: " + ", ".join(sorted(missing)))
    lines, changes, counts = {}, [], Counter()
    for row in rows("source-excerpts.tsv"):
        key, path, num = row["review id"], row["relative source"], int(row["line"])
        if key not in ids:
            continue
        if path not in lines:
            if path.startswith("next/"):
                lines[path] = git("show", "carver-next:" + path[5:]).splitlines()
            else:
                base = ROOT
                if path.startswith("Jolt/"):
                    from builds import RELEASE, cache
                    base = Path(cache(RELEASE)["FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS"])
                source = inside(base, base / path)
                lines[path] = source.read_text("utf-8-sig").splitlines() if source.is_file() else []
        content = lines[path]
        expected = row["excerpt at review (first 360 characters)"].strip()
        counts[key] += 1
        if num < 1 or num > len(content) or content[num-1].strip()[:360].strip() != expected:
            changes.append(dict(id=key, path=path, line=num, expected=expected,
                                actual=content[num-1].strip()[:360] if 1 <= num <= len(content) else None))
    if any(not counts[key] for key in ids):
        raise ValueError("A requested limit has no recorded source anchor.")
    run.result.update(inventory=[findings[k] for k in ids], changedAnchors=changes)
    info = dict(groups=len(ids), anchors=sum(counts.values()), changed=len(changes),
                review=sorted({r["id"] for r in changes}), check="source drift only")
    if len(ids) <= 5:
        info["items"] = {key:findings[key]["item"] for key in ids}
    return int(bool(changes)), info
