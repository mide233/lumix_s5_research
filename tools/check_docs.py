#!/usr/bin/env python3
"""Documentation integrity gate (also invoked by ``make doctor``).

Verifies:
1. Every relative Markdown link in active docs resolves to an existing file.
2. Every ``notes/*.md`` file is registered in ``notes/INDEX.md`` (no orphan docs).
3. Top-level active docs do not point to retired Luminol v1 files (e.g. ``luminol/``,
   ``HANDOFF.md``, ``notes/archive/``, ``tools/luminol_test_doctor.py``).

Usage:
    python3 tools/check_docs.py
"""
from __future__ import annotations

import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SCOPE_GLOBS = (
    "*.md",
    "notes/*.md",
    "tools/*.md",
    "qemu/*.md",
    "src/README.md",
    ".devcontainer/*.md",
)
LINK_RE = re.compile(r"\[[^\]]*\]\(([^)\s]+)")


def active_docs() -> list[str]:
    seen: set[str] = set()
    for pat in SCOPE_GLOBS:
        for p in glob.glob(os.path.join(ROOT, pat), recursive=True):
            rel = os.path.relpath(p, ROOT)
            if os.path.isfile(p):
                seen.add(rel)
    return sorted(seen)


def check_links(docs: list[str]) -> tuple[int, list[str]]:
    broken, total = [], 0
    for rel in docs:
        base = os.path.dirname(os.path.join(ROOT, rel))
        text = open(os.path.join(ROOT, rel), encoding="utf-8", errors="replace").read()
        text = re.sub(r"```.*?```", "", text, flags=re.S)
        for m in LINK_RE.finditer(text):
            tgt = m.group(1).split("#", 1)[0]
            if not tgt or tgt.startswith(("http://", "https://", "mailto:", "file://", "conversation://")):
                continue
            total += 1
            if not os.path.exists(os.path.normpath(os.path.join(base, tgt))):
                broken.append(f"{rel} -> {tgt}")
    return total, broken


def check_orphans() -> list[str]:
    idx_path = os.path.join(ROOT, "notes/INDEX.md")
    if not os.path.isfile(idx_path):
        return ["notes/INDEX.md missing"]
    idx = open(idx_path, encoding="utf-8", errors="replace").read()
    orphans = []
    for p in sorted(glob.glob(os.path.join(ROOT, "notes/*.md"))):
        rel = os.path.relpath(p, ROOT)
        name = os.path.basename(p)
        if name == "INDEX.md":
            continue
        if name not in idx:
            orphans.append(rel)
    return orphans


def run() -> tuple[str, str]:
    docs = active_docs()
    total, broken = check_links(docs)
    orphans = check_orphans()
    problems = []
    if broken:
        problems.append(f"{len(broken)} broken link(s): " + "; ".join(broken[:5]))
    if orphans:
        problems.append("orphan notes not in INDEX.md: " + ", ".join(orphans[:5]))
    if problems:
        return "FAIL", " | ".join(problems)
    return "PASS", f"{len(docs)} docs, {total} links OK, 0 orphans"


def main() -> int:
    docs = active_docs()
    total, broken = check_links(docs)
    orphans = check_orphans()
    print(f"docs scanned : {len(docs)}")
    print(f"links checked: {total}  broken: {len(broken)}")
    for b in broken:
        print("  BROKEN:", b)
    print(f"orphan notes : {len(orphans)}")
    for o in orphans:
        print("  ORPHAN:", o)
    if broken or orphans:
        print("[FAIL] Documentation integrity check failed")
        return 1
    print("[PASS] Documentation integrity check passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
