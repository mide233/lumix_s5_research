#!/usr/bin/env python3
"""Documentation integrity gate (also called by ``make doctor`` as ``docs.integrity``).

Keeps the knowledge base navigable for humans and small-context agents:

1. Every relative Markdown link in the *active* docs resolves to a real file.
2. Every ``notes/*.md`` is reachable from ``notes/INDEX.md`` (no orphan docs).
3. ``START_HERE.md`` carries a machine-checked facts marker that must match the
   built ``output/luminol/LUMINOL.BIN`` (size + CRC32), so the front page cannot
   silently rot when the module is rebuilt:

       <!-- facts: luminol_bin_size=35136 luminol_bin_crc32=0xa59c4734 -->

Usage:  python3 tools/check_docs.py [--fix-hint]     (exit 1 on any failure)
"""
from __future__ import annotations

import glob
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Active documentation scope. Archives, vendored/third-party trees and
# untracked scratch notes are deliberately excluded.
SCOPE_GLOBS = (
    "*.md", "notes/*.md", "luminol/**/*.md", "tools/*.md",
    "qemu/*.md", "src/README.md", ".devcontainer/*.md",
)
EXCLUDE = {"notes/QEMU_PHASE5_READONLY.md"}
LINK_RE = re.compile(r"\[[^\]]*\]\(([^)\s]+)")
FACTS_RE = re.compile(
    r"<!--\s*facts:\s*luminol_bin_size=(\d+)\s+luminol_bin_crc32=(0x[0-9a-fA-F]+)\s*-->")
LUMINOL_BIN = os.path.join(ROOT, "output/luminol/LUMINOL.BIN")


def active_docs() -> list[str]:
    seen: set[str] = set()
    for pat in SCOPE_GLOBS:
        for p in glob.glob(os.path.join(ROOT, pat), recursive=True):
            rel = os.path.relpath(p, ROOT)
            if rel not in EXCLUDE and os.path.isfile(p):
                seen.add(rel)
    return sorted(seen)


def check_links(docs: list[str]) -> tuple[int, list[str]]:
    broken, total = [], 0
    for rel in docs:
        base = os.path.dirname(os.path.join(ROOT, rel))
        text = open(os.path.join(ROOT, rel), encoding="utf-8", errors="replace").read()
        text = re.sub(r"```.*?```", "", text, flags=re.S)  # ignore code fences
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
        if rel in EXCLUDE or name == "INDEX.md":
            continue
        if name not in idx:
            orphans.append(rel)
    return orphans


def check_facts() -> tuple[str, str]:
    """Return (status, detail); status in PASS/SKIP/FAIL."""
    sh = os.path.join(ROOT, "START_HERE.md")
    if not os.path.isfile(sh):
        return "FAIL", "START_HERE.md missing"
    m = FACTS_RE.search(open(sh, encoding="utf-8", errors="replace").read())
    if not m:
        return "FAIL", "START_HERE.md lacks '<!-- facts: luminol_bin_size=… luminol_bin_crc32=… -->'"
    if not os.path.isfile(LUMINOL_BIN):
        return "SKIP", "output/luminol/LUMINOL.BIN not built; facts marker not verified"
    raw = open(LUMINOL_BIN, "rb").read()
    size, crc = len(raw), struct.unpack_from("<I", raw, 0x1C)[0]
    want_size, want_crc = int(m.group(1)), int(m.group(2), 16)
    if (size, crc) != (want_size, want_crc):
        return "FAIL", (f"START_HERE facts stale: doc says {want_size} B / {want_crc:#010x}, "
                        f"built LUMINOL.BIN is {size} B / {crc:#010x} — update START_HERE.md")
    return "PASS", f"START_HERE facts match LUMINOL.BIN ({size:,} B, CRC32={crc:#010x})"


def run() -> tuple[str, str]:
    """Aggregate result for doctor: (status, detail)."""
    docs = active_docs()
    total, broken = check_links(docs)
    orphans = check_orphans()
    f_status, f_detail = check_facts()
    problems = []
    if broken:
        problems.append(f"{len(broken)} broken link(s): " + "; ".join(broken[:5]))
    if orphans:
        problems.append("orphan notes not in INDEX.md: " + ", ".join(orphans[:5]))
    if f_status == "FAIL":
        problems.append(f_detail)
    if problems:
        return "FAIL", " | ".join(problems)
    return "PASS", f"{len(docs)} docs, {total} links OK, 0 orphans; {f_detail}"


def main() -> int:
    docs = active_docs()
    total, broken = check_links(docs)
    orphans = check_orphans()
    f_status, f_detail = check_facts()
    print(f"docs scanned : {len(docs)}")
    print(f"links checked: {total}  broken: {len(broken)}")
    for b in broken:
        print("  BROKEN:", b)
    print(f"orphan notes : {len(orphans)}")
    for o in orphans:
        print("  ORPHAN:", o)
    print(f"[{f_status}] {f_detail}")
    return 1 if (broken or orphans or f_status == "FAIL") else 0


if __name__ == "__main__":
    sys.exit(main())
