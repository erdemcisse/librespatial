# Delivery plan — LibreSpatial build-out

Status: **active** (approved 2026-12-04, owner: build the product; an external audit follows).
Single source of truth for the goal baseline, the stage plan, decisions and acceptance.
The operational evidence ledger stays in docs/STATUS.md.

## 1. Goal baseline

Finish the product described by SPEC.md, docs/ARCHITECTURE.md, docs/PLATFORM.md, docs/INSTALL.md and
docs/DISTRIBUTION.md: a system-wide spatial-audio and headphone-correction engine for Windows with a
COM APO, an endpoint installer, a .NET 10 updater library + CLI, a WinForms tray app, a WiX MSI and a
tag-triggered release workflow. Extend the existing tree; do not restart or reorganise it.

Acceptance of the whole build:

- every work package (WP8, WP2, WP7, WP3, WP4, WP5, WP6) has run acceptance commands with quoted
  exit codes and a docs/STATUS.md ledger row;
- cmake --build build-apo --config Release exits 0 without warnings;
- ctest --test-dir build-apo -C Release reports 100% passed, with a test count above the baseline 6;
- python tools/forbidden_terms.py . and python tools/licence_gate.py . both exit 0;
- live proofs run only after the owner's per-session go-ahead;
- an audit pack (docs/BUILD-REPORT.md, docs/REVIEW-BUILD.md) is ready for the external audit.

Baseline proven before any edit: build exit 0; ctest 100% of 6; forbidden-terms clean (72 files);
licence gate 0 findings (72 files).

## 2. Rules carried from the repository

- net10.0 / net10.0-windows, framework-dependent; no new NuGet packages in the product; build-time
  tools only via the repo-local dotnet tool manifest and listed in LICENSING.md.
- No third-party product, brand or vendor name anywhere.
- Both gates after every change; never weaken a test to reach green.
- No git commit unless the owner asks.
- Live machine changes (HKLM, audiosrv, DisableProtectedAudioDG, sound playback) need the owner's
  go-ahead per session; one live operator at a time.

## 3. Stages

| # | Package | Write scope | Status | Acceptance command |
| --- | --- | --- | --- | --- |
| 1 | WP8 APO observability and portability | apo/, tests/*.cpp, CMakeLists.txt | in progress | ctest 100%, count > 6; both gates |
| 2 | WP2 installer contract | installer/Install.ps1, tests/installer_check.ps1 | not started | ctest 100%; both gates |
| 3 | WP7 live proof | none (live operator) | blocked on checkpoint A | log chain + byte-identical restore |
| 4 | WP3 updater contract | app/LibreSpatial.Updater*, Tests | in progress (delegated) | dotnet build x2, selftest; both gates |
| 5 | WP4 tray app | app/LibreSpatial.Tray*, Tray.Tests | not started (needs 4) | dotnet build; selftest; smoke row |
| 6 | WP5 MSI | installer/wix/, .config/, LICENSING.md | not started (needs 2) | tool restore; MSI build; rollback harness |
| 7 | WP6 release workflow | .github/workflows/, version sources | not started (needs 6) | workflow parse; asset dry run; stub failure |
| 8 | Audit pack | docs/ | not started | review verdict + gates |

## 4. Decisions and rationale

- D1-D8 are owner decisions and stay settled (see docs/STATUS.md).
- WP8 exposes the empty marker IAudioSystemEffects and IAudioSystemEffects2 (GetEffectsList returns
  S_OK with zero effects) because the SDK header proves they add no behaviour; the registration
  property's single IID slot keeps IAudioProcessingObject unless a dated source says otherwise.
- The APO logs at every COM entry point so a live run can prove where activation stops.
- The APO's config path moves to %ProgramData%\LibreSpatial\config\config.json to match
  docs/PLATFORM.md 5.1, and the file is opened with delete sharing so the tray can replace it.
- The MSI reuses installer/Install.ps1 instead of re-encoding slot writes.
- Live proofs are checkpoints, not background work: A (APO insertion), B (MSI round-trip),
  C (throwaway v0.1.0 -> v0.1.1 release).

## 5. Evidence

Every stage appends docs/STATUS.md ledger rows (command, exit code, one-line result) and updates the
snapshot. docs/BUILD-REPORT.md collects the same evidence per stage for the external audit.

## 6. Open items

- WiX major version and licence terms: research with dated sources before WP5 code depends on it.
- Whether an APO registration property should name a system-effects IID: research, then decide.
- Checkpoint A/B/C approvals from the owner.
