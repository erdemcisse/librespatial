#!/usr/bin/env python3
"""Licence and provenance gate for the LibreSpatial repository.

Fails (exit 1) when the tree contains something we promised not to ship:
  * a denylisted licence identifier inside code/tooling,
  * a tracked binary larger than MAX_BINARY_BYTES,
  * a tracked file from a local-only directory (research/, bin/, data/),
  * a vendored directory without its licence record,
  * a source file without an SPDX identifier.

Policy text files (LICENSING.md, NOTICE, docs/**) legitimately *talk* about GPL and
share-alike licences, so they are skipped for the identifier scan. A file can opt out with
the marker `licence-gate-ignore` on its own line.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

MAX_BINARY_BYTES = 1_000_000

DENY = [
    (re.compile(r"\bGNU\s+(Lesser\s+|Affero\s+)?General\s+Public\s+License", re.I), "GPL-family licence"),
    (re.compile(r"\bA?GPL-?[23]\.0\b"), "GPL-family SPDX id"),
    (re.compile(r"\bLGPL\b"), "LGPL"),
    (re.compile(r"Server\s+Side\s+Public\s+License|\bSSPL\b", re.I), "SSPL"),
    (re.compile(r"\bCC\s*BY-SA\b"), "share-alike data licence in code path"),
    (re.compile(r"All\s+rights\s+reserved", re.I), "reserved-rights notice in code path"),
    (re.compile(r"SONICOM", re.I), "SONICOM data (all rights reserved)"),
]

SCAN_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".py", ".ps1", ".cs", ".json",
                 ".txt", ".md", ".cmake", ".yml", ".yaml", ".props", ".rc", ".def"}
POLICY_FILES = {"LICENSING.md", "NOTICE", "LICENSE", "docs/DATA.md", "SPEC.md", "README.md",
                "tools/licence_gate.py"}
POLICY_DIRS = ("docs/",)

BINARY_SUFFIXES = {".dll", ".exe", ".lib", ".pdb", ".winmd", ".so", ".dylib", ".bin", ".db",
                   ".a", ".obj"}

EVIDENCE_PREFIXES = ("research/", "bin/", "data/")
VENDOR_DIRS = ("core/vendor/", "apo/vendor/")


SKIP_DIRS = {".git", "build", "out", "node_modules", ".venv", "__pycache__", ".vs"}


def repo_files(root: Path) -> list[str]:
    """Tracked + untracked-but-not-ignored files, using git as the single source of truth.

    `-c safe.directory=*` keeps this working on checkouts owned by another SID (CI caches,
    backup drives), which would otherwise fail the ownership check and silently degrade the
    scan to a raw directory walk that includes build output.
    """
    try:
        out = subprocess.run(
            ["git", "-c", "safe.directory=*", "-C", str(root), "ls-files", "-z",
             "--cached", "--others", "--exclude-standard"],
            capture_output=True, check=True,
        ).stdout
    except (OSError, subprocess.CalledProcessError):
        return [
            str(p.relative_to(root)).replace(os.sep, "/")
            for p in root.rglob("*")
            if p.is_file() and not (set(p.relative_to(root).parts) & SKIP_DIRS)
        ]
    return [p.decode("utf-8", "replace") for p in out.split(b"\0") if p]


def main(argv: list[str]) -> int:
    root = Path(argv[1] if len(argv) > 1 else ".").resolve()
    files = repo_files(root)
    findings: list[str] = []
    vendor_records = 0

    for rel in files:
        path = root / rel
        suffix = path.suffix.lower()
        size = path.stat().st_size if path.exists() else 0

        if rel.startswith(EVIDENCE_PREFIXES):
            findings.append(f"{rel}: internal evidence must not be tracked")
            continue

        if size > MAX_BINARY_BYTES:
            findings.append(f"{rel}: {size} bytes > {MAX_BINARY_BYTES} byte limit")
        if suffix in BINARY_SUFFIXES:
            findings.append(f"{rel}: binary artefact in the tree ({suffix})")
            continue

        if suffix not in SCAN_SUFFIXES:
            continue
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError as exc:
            findings.append(f"{rel}: unreadable ({exc})")
            continue
        if "licence-gate-ignore" in text:
            continue
        if rel.startswith(VENDOR_DIRS) and Path(rel).name.upper().startswith(("LICENSE", "README")):
            vendor_records += 1

        policy = rel in POLICY_FILES or rel.startswith(POLICY_DIRS)
        if not policy:
            for pattern, label in DENY:
                for match in pattern.finditer(text):
                    line = text.count("\n", 0, match.start()) + 1
                    findings.append(f"{rel}:{line}: {label}: {match.group(0)!r}")
                    break

        needs_spdx = suffix in {".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".py", ".ps1"} and not rel.startswith(VENDOR_DIRS)
        if needs_spdx and "SPDX-License-Identifier" not in text:
            findings.append(f"{rel}: missing SPDX-License-Identifier header")

    for vendor in VENDOR_DIRS:
        if any(f.startswith(vendor) for f in files) and vendor_records == 0:
            findings.append(f"{vendor}: vendored code needs a LICENSE/README licence record")

    print(f"licence gate: {len(files)} files scanned, {len(findings)} finding(s)")
    for f in findings:
        print(f"  FAIL {f}")
    if findings:
        return 1
    print("  OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
