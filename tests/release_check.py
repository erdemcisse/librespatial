#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 the LibreSpatial contributors
"""Offline checks for .github/workflows/release.yml (review U3, U6 and tag injection).

The release job cannot run here (no remote, no runner), so these checks assert the shape
that makes it correct: the effect is built into the directory the MSI script reads, no
tag or repository value is interpolated into a script, the self-tests run against the
stamped build, and a step proves the packaged binaries carry the tag and the stamp.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WORKFLOW = ROOT / '.github' / 'workflows' / 'release.yml'

checks = 0
failures = 0


def expect(name, ok, actual=''):
    global checks, failures
    checks += 1
    if ok:
        print('PASS  ' + name)
        return
    failures += 1
    print('FAIL  ' + name + ('' if actual == '' else ' (actual ' + str(actual) + ')'))


def main():
    text = WORKFLOW.read_text(encoding='utf-8')
    lines = text.splitlines()

    # U3: the MSI script reads build-apo\Release, so the workflow must build there.
    expect('the effect is configured into build-apo', '-B build-apo' in text)
    expect('no step configures the old build directory',
           re.search(r'-B build(?![-\w])', text) is None)
    expect('the effect is built from build-apo', 'cmake --build build-apo' in text)
    expect('the unit checks run against build-apo', 'ctest --test-dir build-apo' in text)

    # Tag injection: the tag may reach a script only through the environment.
    tag_lines = [line for line in lines if '${{ github.ref_name }}' in line]
    expect('the tag expression appears exactly once', len(tag_lines) == 1, len(tag_lines))
    expect('the tag expression is an env mapping',
           len(tag_lines) == 1 and re.match(r'^\s*TAG:\s*\$\{\{ github\.ref_name \}\}\s*$', tag_lines[0]) is not None,
           tag_lines[0] if tag_lines else '')
    expect('the derive step reads the tag from the environment', '$env:TAG' in text)
    expect('no workflow expression is interpolated into a script',
           all(re.match(r'^\s*[A-Z_]+:\s*\$\{\{', line) is not None
               for line in lines if '${{' in line))
    expect('the version reaches the scripts through PRODUCT_VERSION',
           'PRODUCT_VERSION: ${{ steps.ver.outputs.product }}' in text and '$env:PRODUCT_VERSION' in text)
    expect('the repository reaches the scripts through REPOSITORY',
           'REPOSITORY: ${{ github.repository }}' in text and '$env:REPOSITORY' in text)

    # U6: the self-tests must exercise the stamped build, not rebuild it.
    run_lines = [line.strip() for line in lines if line.strip().startswith('dotnet run')]
    expect('the self-tests run without rebuilding', len(run_lines) >= 2 and
           all('--no-build' in line for line in run_lines), run_lines)
    expect('the self-test project is built before it runs',
           'app/LibreSpatial.Updater.Tests/LibreSpatial.Updater.Tests.csproj' in text)

    # F-WP11-1: the MSI is built with the encoded version (MSI_VERSION, such as 0.2.199)
    # while the published asset carries the tag version (PRODUCT_VERSION, such as 0.2.1).
    # The stage step must copy the file the build wrote and publish it under the tag name.
    expect('the MSI step builds with the encoded version',
           'MSI_VERSION: ${{ steps.ver.outputs.msi }}' in text and
           '-Version $env:MSI_VERSION' in text)
    stage_at = next((i for i, line in enumerate(lines)
                     if 'name:' in line and 'Stage the release assets' in line), -1)
    stage_end = next((i for i in range(stage_at + 1, len(lines))
                      if 'name:' in lines[i]), len(lines))
    stage_block = '\n'.join(lines[stage_at:stage_end]) if stage_at >= 0 else ''
    expect('the stage step copies the package the MSI build wrote',
           'LibreSpatial-$env:MSI_VERSION-x64.msi' in stage_block and
           'build-msi\\$built' in stage_block, stage_block[:160])
    expect('the published package carries the tag version',
           '$msi = "LibreSpatial-$version-x64.msi"' in stage_block and
           'out\\$msi' in stage_block, stage_block[:160])

    # U6: a step must prove the packaged binaries carry the tag and the stamp.
    stamp_index = next((i for i, line in enumerate(lines)
                        if 'name:' in line and 'carry the tag' in line), -1)
    stage_index = next((i for i, line in enumerate(lines)
                        if 'name:' in line and 'Stage the release assets' in line), -1)
    expect('a step asserts the packaged binaries carry the tag', stamp_index >= 0)
    expect('the assertion runs after the assets are staged',
           stamp_index > stage_index >= 0, (stage_index, stamp_index))
    stamp_body = '\n'.join(lines[stamp_index:]) if stamp_index >= 0 else ''
    expect('the assertion reads the runtime stamp', 'osupdate.exe stamp' in stamp_body)
    expect('the assertion compares the version with the tag',
           'PRODUCT_VERSION' in stamp_body and 'version=' in stamp_body)
    expect('the assertion compares the repository stamp',
           'REPOSITORY' in stamp_body and 'repository=' in stamp_body)
    expect('the assertion checks the packaged file versions',
           'FileVersionInfo' in stamp_body and 'LibreSpatialTray.exe' in stamp_body)
    expect('the assertion proves the staged updater is the stamped one',
           'osupdate.dll' in stamp_body and 'Get-FileHash' in stamp_body)

    print(('release check: all checks passed (%d checks)' % checks) if failures == 0
          else 'release check: %d failure(s)' % failures)
    return 0 if failures == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
