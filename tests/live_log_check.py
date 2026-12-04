#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 the LibreSpatial contributors
#
# Guard for review D-WP9-1: the suite must never write the live evidence log. Runs one ctest
# test (os_apo_smoke by default) and fails when %ProgramData%\LibreSpatial\logs\apo.log
# changes size or content. The smoke test loads the shipped DLL, where R46 removed the
# LIBRESPATIAL_LOG_DIR hook, so its isolation has to come from the ProgramData override in
# CMakeLists.txt.

import argparse
import hashlib
import os
import subprocess
import sys


def snapshot(path):
    if not os.path.exists(path):
        return None
    with open(path, 'rb') as handle:
        data = handle.read()
    return (len(data), hashlib.sha256(data).hexdigest())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--ctest-dir', required=True)
    parser.add_argument('--config', default='Release')
    parser.add_argument('--pattern', default='^os_apo_smoke$')
    parser.add_argument('--log', default=os.path.join(os.environ.get('ProgramData', r'C:\ProgramData'), 'LibreSpatial', 'logs', 'apo.log'))
    args = parser.parse_args()
    before = snapshot(args.log)
    run = subprocess.run(['ctest', '--test-dir', args.ctest_dir, '-C', args.config,
                          '-R', args.pattern, '--output-on-failure'],
                         capture_output=True, text=True)
    after = snapshot(args.log)
    if run.returncode != 0:
        sys.stdout.write(run.stdout)
        sys.stderr.write(run.stderr)
        print(f'live log guard: the guarded ctest run failed (exit {run.returncode})')
        return 1
    if before != after:
        print(f'live log guard: {args.log} changed during {args.pattern}')
        print(f'  before: {before}')
        print(f'  after : {after}')
        return 1
    print(f'live log guard: {args.log} unchanged during {args.pattern} (before={before})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
