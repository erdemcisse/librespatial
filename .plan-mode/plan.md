# Plan — green handover for a single implementor

> Live state, the evidence ledger and the open task live in [`docs/STATUS.md`](../docs/STATUS.md).
> This file is the design record: why the work was ordered this way and what each decision cost.

## Goal

Leave the repository in a state where one implementor can start from a **green build** and a
written contract, not from half-scaffolded code. The C# updater lane is currently three
source files with no project; finish that lane's foundation (feed, verification, download,
apply, CLI, self-tests), verify everything, then hand over with a starter prompt.

## Ordered steps

1. Finish the updater library: `ReleaseFeed.cs`, `PackageDownloader.cs`, `Installer.cs`
   (project file and store already exist).
2. Add `OpenSpatial.Updater.Cli` (`check` / `download` / `apply` / `version`).
3. Add `OpenSpatial.Updater.Tests` as a dependency-free self-test runner with a local
   `TcpListener` fake GitHub (no NuGet, works offline).
4. Add the C# lane to CI (`.github/workflows/ci.yml`, `dotnet` 10.0.x).
5. Re-run every gate and record the measured output.
6. Report the resume point and the starter prompt for the implementation session.

## Acceptance checks (exact commands)

| # | Command | Expected |
| --- | --- | --- |
| C1 | `dotnet build app/OpenSpatial.Updater/OpenSpatial.Updater.csproj -c Release` | `Build succeeded`, exit 0, 0 warnings |
| C2 | `dotnet run --project app/OpenSpatial.Updater.Tests -c Release -- --selftest` | all checks pass, exit 0 |
| C3 | `dotnet build app/OpenSpatial.Updater.Cli -c Release` | exit 0 |
| C4 | `python tools/forbidden_terms.py .` | `clean`, exit 0 |
| C5 | `python tools/licence_gate.py .` | 0 findings, exit 0 |
| C6 | `ctest --test-dir build -C Release` | 3/3 passed (unchanged C++ lane) |

## Result (measured 2026-12-04)

| # | Command actually run | Exit | Observed |
| --- | --- | --- | --- |
| C1 | `dotnet build app/OpenSpatial.Updater/OpenSpatial.Updater.csproj -c Release` | 0 | `Build succeeded. 0 Warning(s) 0 Error(s)` → `net10.0\OpenSpatial.Updater.dll` |
| C2 | `dotnet run --project app/OpenSpatial.Updater.Tests -c Release -- --selftest` | 0 | `21/21 checks passed in 137 ms` |
| C3 | `dotnet build app/OpenSpatial.Updater.Cli/OpenSpatial.Updater.Cli.csproj -c Release` | 0 | `osupdate.dll` produced, 0 warnings |
| C4 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (49 file(s) considered)` |
| C5 | `python tools/licence_gate.py .` | 0 | `49 files scanned, 0 finding(s)` |
| C6 | `ctest --test-dir build -C Release` | 0 | `100% tests passed out of 2` (os_unit, os_null_harness) |
| C7 | `dotnet run … Cli -- check --repo hoene/libmysofa` | 0 | `{"status":"Available","version":"1.3.5"}`; second run → `NotModified` with `If-None-Match` against the live API |
| C8 | `dotnet run … Cli -- version` | 0 | `osupdate 0.1.0` |

Notes and deviations from the plan as written:

- `ReleaseFeed.GetLatestAsync` gained `bool force` plus a 24 h freshness gate, because the
  tests (and the tray app's manual button) need "ask now, ignore the cache".
- The fake GitHub server is reached through a `RewritingHandler` that keeps path, query and
  every header, so the real URL construction and the real `If-None-Match` are what get
  exercised. Nothing in the library knows about the fake.
- `BUILD_APO` stays `OFF` in CI: the APO leg needs the Windows SDK's audio headers and is
  verified locally with `-DBUILD_APO=ON`; a Windows-only CI job for it is the implementor's
  follow-up, not a blocker.
- Two compile findings worth knowing: `Assert(...)` must not return a value (a lambda whose
  body ends in `return Done();` loses its delegate conversion when an inner statement is
  ill-typed and the compiler then reports only `CS1503` on the lambda), and `AssertEq` takes
  `string`, so an int literal argument must be quoted.

## Risks

- **NuGet unavailable** → the test project uses no packages at all; if `dotnet restore` still
  fails, the lane is blocked on network, not on code, and C2 is reported as not run.
- **`net10.0` only** on this machine (no net8/net9 targeting packs) → pin the TFM to
  `net10.0` and set CI to `dotnet-version: 10.0.x`.
- **Fake server on loopback** → `TcpListener` on `127.0.0.1:0` avoids the URL ACL that
  `HttpListener` needs, so the tests run unprivileged.
- **Scope creep into the tray app/MSI** → out of scope here; those are the implementor's
  tasks T3–T4 in the handover.

## Step 1 — live insertion (state as of 2026-12-04, 01:30)

Every platform fact the code depends on is written down in `docs/PLATFORM.md`: the endpoint
`FxProperties` layout and slot ids, the exact registry access the installer needs, what
`RegisterAPO` does not write, how the displaced APO is resolved and loaded as a child, and the
tray bypass channel. That document is the contract; nothing outside this repository is required
to continue the work.

Proven on the machine, in order:

1. `powershell -File installer/Install.ps1 -Action Probe` → exit 0, unelevated, lists endpoints.
2. `cmake -DBUILD_APO=ON` build, `ctest` → 5/5 (`os_unit`, `os_null_harness`, `os_apo_smoke`,
   `os_chain_unit`, `os_chain_host`, the last one proving `out == 0.5 × in` through a mock child
   APO and the additive latency 13333 + 12345).
3. Elevated `-Action Apply -Slot SFX -AllowUnsigned -Apply` on endpoint
   `{<test-endpoint>}`: registration, backup, `FxProperties` write and
   `audiosrv` restart all succeed, and `tasklist /m OpenSpatialApo.dll` shows **audiodg.exe**
   hosting our DLL. Live insertion therefore works at the chain level, and audio kept playing
   (`loopback peak_dbfs=-53.98`, unchanged from the pre-change baseline).

Open defects found by that run, in the order they must be fixed:

- `Save-Backup` recorded every slot as `null` because the endpoint key path was handed to
  provider cmdlets in the provider form. Restore must therefore replay the values that were in
  the slot, and `reg import` cannot be used: the key denies `KEY_ALL_ACCESS` (see
  `docs/PLATFORM.md` §2).
- The `OriginalAPO` record was written with **our** CLSID instead of the displaced one, which
  makes the APO its own child. The record has to carry the value that was in the slot.
- `Initialize` never logged, so it is unknown yet whether audiodg passes an
  `APOInitSystemEffects2` block; the entry trace added for the next run answers it.

## 2026-12-04 - plan review before the live child-chain run

The written live sequence could not have produced valid evidence. Found and fixed offline
(details and ledger rows 17-25 in `docs/STATUS.md`):

- the endpoint id in the task matched no endpoint; the write helper could not open the
  `HKLM:\` paths the earlier fix introduced; `APOProcess` skipped the child on every
  engine-sized block; test runs wrote "child lock ok" into the live log;
- the sequence applied EFX on top of an SFX install (the backup would have recorded our own
  CLSID), expected Restore to clear the signature check without the flag that did it, and
  expected a log value the code does not print.

Decision: the live run now starts from a byte-level baseline export and ends with `fc /b`
against it after each Restore, so "restored" is a compared fact, not a read of three values.
The live run itself waits for the owner's go-ahead, since it disables the audio signature check.

## 2026-12-04 - remediation of the review (WP9-WP11)

Decisions taken while fixing `docs/REVIEW-2026-12-04.md` offline:

- Every finding is proven red first: the check is added, run, and its failing output recorded as a
  ledger row before the source change (A24, A17, R46, A15; I1-I9, U1, U2; U3, U5, U6). New
  test-only files: `tests/fake_media_type.h`, `tests/chain_edge.cpp`, `tests/hook_guard.cpp`,
  `tests/release_check.py`; no product dependency was added.
- The major upgrade is scheduled at `afterInstallInitialize` (removal before the new files are
  installed, so the displaced effect is not restored onto a product that is being replaced);
  `Product.wxs` and `docs/INSTALL.md` say the same thing (review I7).
- The audio guard is journaled with `Kind='guard'`, so a rollback restores a DWORD or deletes the
  value instead of writing a string; the numeric restore and the rollback path are executed by
  `tests/installer_check.ps1` (review F-WP10-3).
- U4 (update authenticity) is an owner decision, not an implementation: recorded as D9 with the
  signing / pinned-key / accept-risk options, nothing built behind it.
- WP11 had no pre-change snapshot. Its diff is reconstructed: `release.yml`, `Program.cs` and
  `Cli.cs` are exact (reversing the recorded edits, verified against captured originals);
  `Installer.cs` and `PackageDownloader.cs` appear in full with the changed functions named in
  the hand-off; docs in that diff are current-state, not clean deltas. The WP10 and WP11 diffs
  were both re-checked with `git apply --check` after the earlier WP10 artifact was found corrupt.
- The WiX tool is available offline, so the MSI is built and validated (`wix msi validate`, exit
  0, 217088 bytes) instead of being described as unbuildable.

