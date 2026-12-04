#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 the LibreSpatial contributors
"""Write an SPDX 2.3 JSON inventory for the shipped binaries.

    python tools/sbom.py --version 0.1.0 --output out/sbom.spdx.json FILE [FILE ...]

The inventory is deliberately small and honest: one package per shipped file with its
SHA-256, plus the components compiled into the product that LICENSING.md lists. It never
claims a file was scanned that is not on the command line.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

TOOL = "tools/sbom.py"
PROJECT_LICENCE = "Apache-2.0"

# Components compiled into the shipped binaries, from LICENSING.md. They are not separate
# files on disk, so they carry no checksum - only the licence the product must honour.
COMPILED_IN = [
    ("KissFFT", "BSD-3-Clause", "FFT kernels in core/"),
    ("libmysofa", "BSD-3-Clause", "HRTF reader, tools only"),
]


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def package_for(path: Path, index: int) -> dict:
    return {
        "SPDXID": f"SPDXRef-Package-{index}-{path.name.replace('.', '-')}",
        "name": path.name,
        "versionInfo": "NOASSERTION",
        "downloadLocation": "NOASSERTION",
        "filesAnalyzed": True,
        "checksums": [{"algorithm": "SHA256", "checksumValue": sha256(path)}],
        "licenseConcluded": PROJECT_LICENCE,
        "licenseDeclared": PROJECT_LICENCE,
        "copyrightText": "Copyright 2026 the LibreSpatial contributors",
        "supplier": "Organization: the LibreSpatial contributors",
    }


def compiled_package(name: str, licence: str, note: str, index: int) -> dict:
    return {
        "SPDXID": f"SPDXRef-Package-{index}-{name.replace('.', '-')}",
        "name": name,
        "versionInfo": "NOASSERTION",
        "downloadLocation": "NOASSERTION",
        "filesAnalyzed": False,
        "licenseConcluded": licence,
        "licenseDeclared": licence,
        "copyrightText": "NOASSERTION",
        "comment": note,
    }


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Write an SPDX 2.3 JSON inventory.")
    parser.add_argument("--version", required=True, help="product version, without a leading v")
    parser.add_argument("--output", required=True, help="path of the SPDX JSON to write")
    parser.add_argument("files", nargs="+", help="shipped files to inventory")
    args = parser.parse_args(argv)

    files = [Path(name) for name in args.files]
    missing = [str(path) for path in files if not path.is_file()]
    if missing:
        print("sbom: missing input(s): " + ", ".join(missing), file=sys.stderr)
        return 2

    packages = [package_for(path, index) for index, path in enumerate(files)]
    offset = len(packages)
    packages += [
        compiled_package(name, licence, note, offset + index)
        for index, (name, licence, note) in enumerate(COMPILED_IN)
    ]

    document = {
        "spdxVersion": "SPDX-2.3",
        "dataLicense": "CC0-1.0",
        "SPDXID": "SPDXRef-DOCUMENT",
        "name": f"LibreSpatial-{args.version}",
        "documentNamespace": f"https://spdx.org/spdxdocs/librespatial-{args.version}",
        "creationInfo": {
            "created": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "creators": [f"Tool: {TOOL}"],
            "licenseListVersion": "3.25",
        },
        "packages": packages,
        "relationships": [
            {
                "spdxElementId": "SPDXRef-DOCUMENT",
                "relationshipType": "DESCRIBES",
                "relatedSpdxElement": package["SPDXID"],
            }
            for package in packages[: len(files)]
        ],
    }

    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    print(f"sbom: {len(packages)} package(s), {output}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
