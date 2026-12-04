#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 the LibreSpatial contributors
"""Fail the build if a third-party product name leaks into tracked text.

The project is deliberately built from public literature and permissively
licensed data, and never names a commercial product it is not affiliated with.
That promise is only worth something if a machine checks it on every push.

    python tools/forbidden_terms.py .
    python tools/forbidden_terms.py . --explain

Exit codes: 0 = clean, 1 = a forbidden term was found, 2 = cannot scan.
A line may opt out with the marker ``forbidden-terms:allow`` plus a reason.
"""

from __future__ import annotations

import hashlib
import os
import re
import subprocess
import sys

ROOT_DEFAULT = "."

# Binary or vendored trees we never scan for prose.
SKIP_DIRS = {
    ".git",
    "build",
    "build-apo",
    "build-asan",
    "out",
    ".vs",
    "node_modules",
    ".venv",
    "__pycache__",
    "bin",
    "data",
    "obj",
}

BINARY_SUFFIXES = (
    ".dll", ".exe", ".pdb", ".lib", ".obj", ".winmd", ".msi", ".cab",
    ".bin", ".db", ".sofa", ".oshr", ".png", ".ico", ".jpg", ".zip",
)

# Product names are stored as SHA-256 digests of a normalised phrase, so this
# public file does not itself name the products it keeps out. A line is split
# into lower-case runs of letters and digits ("Brand:X" -> "brand", "x"), and
# every run of 1 to MAX_PHRASE_WORDS consecutive words is hashed, joined by one
# space. To add a name: hash its normalised phrase and add the digest below.
# This hides the names from casual reading only; it is not a secret.
MAX_PHRASE_WORDS = 3
_WORD = re.compile(r"[a-z0-9]+")

HASHED_TERMS: dict[str, str] = {
    "4dbf9b5209f8cc9e1c5c9d31a74da309d058173f93ffa5ecd94031dc552ba143": "commercial spatial-audio brand",
    "ad7d2f1e35b4ef1224413d98fd85b3c2526af465d752c2f6e592a8cb132877c8": "commercial spatial-audio brand",
    "9c06024242e9fff842ab393f1d7007e4d88d813524127169dbdbc14e28cb8219": "commercial spatial-audio brand",
    "7d7aad342a02cfb5f21e1b7f1089e9acd099078ecab1f0a63cc8c9ed4ad21079": "commercial spatial-audio brand",
    "c3054b65bad21aa9f60c771686d514224e4cb1d9d21b22b2a363f48ec35a7fc1": "commercial spatial-audio brand",
    "851c9abf957bcb568f0208b1ed9a183e2a98bd7f7e55325686569e5666c5b3a3": "commercial spatial-audio brand",
    "e4132084b9b8b43bd95fe1ba6193f4f59a5e55cd91d45aa29fab92d546f06903": "commercial spatial-audio brand",
    "ef6416c47729c95e1f280a018ac48152e302c56e12464bef611dda24522d8f85": "commercial spatial-audio brand",
    "081cc0f829df46364eec53af3a9bd6046d10018e3c5404c59bf01d4fc1c43090": "competitor brand",
    "e680b99fc74f2cf2f3f64c1c637fc40dffb069545fe5f8a183c75510ca77ca5a": "competitor brand",
    "c26b1b8a5cb5c7a86cd2be9e14b8d8086fb27aeda4df9d27893f0e0f97491d2e": "competitor brand",
    "a8f79311d0824e215ff37b6680b5c8476b46304c606142391846ddc5909a753f": "competitor brand",
    "d8a8d7e318eb19fbb093f77254446f9ea3dcb03a79e6383703a923429bbd01ea": "competitor brand",
    "9bf7271bc07bde29d7b02dded3470429b6b86fbb0978518a5e2973c960c202f6": "competitor brand",
    "ad5b08f52d61f4bb77fc13f9b30a0e5946f40857c7e2f0492370757a87dc966f": "competitor brand",
}

# Generic phrases stay readable. Whole words only, so "widths" is not a hit.
TERMS: list[tuple[str, re.Pattern[str]]] = [
    ("unrelated RE claim", re.compile(r"\breverse[-\s]?engineer(ed|ing)?\b", re.I)),
    ("unrelated RE claim", re.compile(r"\bdecompil(ed|ation)\b", re.I)),
]


def hashed_term_hit(line: str) -> tuple[str, str] | None:
    """Return (label, matched phrase) for the first hashed product name in a line."""
    words = _WORD.findall(line.lower())
    for start in range(len(words)):
        for size in range(1, MAX_PHRASE_WORDS + 1):
            if start + size > len(words):
                break
            phrase = " ".join(words[start:start + size])
            label = HASHED_TERMS.get(hashlib.sha256(phrase.encode("utf-8")).hexdigest())
            if label:
                return label, phrase
    return None


def line_hit(line: str) -> tuple[str, str] | None:
    """Return (label, matched text) for the first forbidden term in a line."""
    hit = hashed_term_hit(line)
    if hit:
        return hit
    for label, pattern in TERMS:
        match = pattern.search(line)
        if match:
            return label, match.group(0)
    return None

ALLOW_MARKER = "forbidden-terms:allow"

# This file must contain the terms in order to forbid them.
SELF_NAME = "forbidden_terms.py"


def tracked_files(root: str) -> list[str]:
    """Tracked + untracked-but-not-ignored files, so the gate runs pre-commit."""
    try:
        out = subprocess.run(
            ["git", "-c", "safe.directory=*", "-C", root, "ls-files", "-z",
             "--cached", "--others", "--exclude-standard"],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        ).stdout
        paths = [p.decode("utf-8", "replace") for p in out.split(b"\0") if p]
        if paths:
            return paths
    except (OSError, subprocess.CalledProcessError):
        pass  # not a repo (or git missing): fall back to walking the tree

    walked: list[str] = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
        for name in filenames:
            walked.append(os.path.relpath(os.path.join(dirpath, name), root))
    return walked


def scan(root: str) -> list[str]:
    findings: list[str] = []
    for rel in sorted(tracked_files(root)):
        rel_posix = rel.replace("\\", "/")
        if os.path.basename(rel_posix) == SELF_NAME:
            continue
        if rel_posix.lower().endswith(BINARY_SUFFIXES):
            continue
        path = os.path.join(root, rel)
        try:
            if os.path.getsize(path) > 2_000_000:
                continue
            with open(path, "r", encoding="utf-8", errors="strict") as fh:
                lines = fh.read().splitlines()
        except (OSError, UnicodeDecodeError):
            continue  # binary or unreadable: the licence gate handles artefacts

        for number, line in enumerate(lines, start=1):
            if ALLOW_MARKER in line:
                continue
            hit = line_hit(line)
            if hit:
                findings.append(f"{rel_posix}:{number}: {hit[0]}: '{hit[1]}'")
    return findings


def main(argv: list[str]) -> int:
    root = ROOT_DEFAULT
    explain = "--explain" in argv
    positional = [a for a in argv[1:] if not a.startswith("-")]
    if positional:
        root = positional[0]
    if not os.path.isdir(root):
        print(f"forbidden-terms: not a directory: {root}", file=sys.stderr)
        return 2

    findings = scan(root)
    if explain:
        print("forbidden-terms: hashed phrases (SHA-256 of the normalised phrase) =")
        for digest, label in HASHED_TERMS.items():
            print(f"  {label:32s} {digest}")
        print("forbidden-terms: patterns =")
        for label, pattern in TERMS:
            print(f"  {label:32s} {pattern.pattern}")
    if findings:
        print(f"forbidden-terms: {len(findings)} finding(s)", file=sys.stderr)
        for item in findings:
            print(f"  {item}", file=sys.stderr)
        print(
            "Rename the concept in neutral terms (spatial renderer, correction "
            "profile, virtual surround). Never name an unaffiliated product.",
            file=sys.stderr,
        )
        return 1

    print(f"forbidden-terms: clean ({len(tracked_files(root))} file(s) considered)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
