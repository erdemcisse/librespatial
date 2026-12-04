---
name: release-workflow
description: Change CI or the tag-triggered release job, and prove an update end to end with a throwaway v0.1.0 -> v0.1.1 pair. Covers the asset contract, version rules, workflow hardening and what must not be done without the owner.
---

# Release workflow

Contract: `docs/DISTRIBUTION.md` (it is the single source for asset names, version rules, the
feed fields and the update state machine; change it in the same edit as the workflow).
Current CI: `.github/workflows/ci.yml` (gates, CMake build + ctest on Windows and Ubuntu,
updater self-test, hygiene). It does **not** build the APO (`BUILD_APO` is off) and has no
release job yet.

## Rules

- Pushing tags, creating releases, publishing assets and creating repositories are outward
  actions: the owner approves each one, with the repository named. Nothing is published from a
  guess about which repository is the real one.
- A version is one-way: never re-tag, never re-upload an asset (`DISTRIBUTION.md` section 2).
- Pin third-party actions to a full commit SHA and give the release job the minimum
  `permissions:` it needs (`contents: write` on the release job only).
- No secrets in the repository. The default `GITHUB_TOKEN` is enough for a release in the same
  repository.
- Every asset in section 1 must exist or the job fails; an incomplete release is worse than none.

## Before writing the job

- The MSI must exist and pass its own byte-identical round-trip (`msi-package` skill) first.
- Decide whether CI can build the APO (it needs the Windows SDK audio headers; the runner image
  contents are a fact to check, not assume) and whether `ctest` on Windows CI runs
  `os_installer_check` (it does: it needs only PowerShell and reads no audio key).
- The WiX tool install in CI is a dependency decision (see `msi-package`).

## End-to-end proof (throwaway pair)

1. With the owner's yes and a named throwaway repository, tag `v0.1.0`; the job publishes the
   MSI, its `.sha256`, `SHA256SUMS.txt` and the SBOM.
2. `osupdate check --repo <owner/repo>` prints `0.1.0` (ledger row).
3. Install `0.1.0` on the live machine (`live-apo-check` rules), tag `v0.1.1`, let the updater
   check, download, verify and apply it; record each state transition from section 4.
4. Uninstall; run the byte-identical comparison against the pre-install baseline.
5. Corrupt-download and rate-limit paths are already covered offline by the updater self-test;
   do not fake them against the live API.
