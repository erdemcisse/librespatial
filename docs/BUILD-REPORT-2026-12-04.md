# Build report - 2026-12-04

Audience: independent review. Everything here is offline evidence from this working tree; the
live steps (WP7) have not been run since WP8 and are listed as unproven at the end.

## What was built

A Windows spatial-audio engine in two parts: a system-wide effect package (COM audio-processing
object plus installer and MSI) and a .NET control surface (updater library, CLI, tray app), with a
release pipeline that packages all of it. The DSP core is C++20 with no third-party dependency in
the product; the .NET side is framework-dependent `net10.0` / `net10.0-windows` and uses only the
base class library.

## Deliverables

| Artifact | Path | Evidence |
| --- | --- | --- |
| Effect DLL | `build-apo/Release/LibreSpatialApo.dll` | row 76, 100% of 6 tests |
| Installer (PowerShell, 6 actions) | `installer/Install.ps1` | row 80, 156 checks |
| Installer MSI | `build-msi/LibreSpatial-0.2.1-x64.msi` (180224 bytes) | row 82, `wix msi validate` clean |
| MSI SHA-256 | `f0e21ab936229c795820cf186808e0a7a1e76e3d8846ced5016f634ed2b1329c` | row 82 |
| Updater library | `app/LibreSpatial.Updater/` | row 78, 47/47 |
| Updater CLI `osupdate` | `app/LibreSpatial.Updater.Cli/` | row 84, stamped and unstamped runs |
| Tray app | `app/LibreSpatial.Tray/` | row 79, 55/55 |
| CI | `.github/workflows/ci.yml` | gates + build + ctest on two runners |
| Release | `.github/workflows/release.yml` | authored; 13 steps; never executed |
| SBOM tool | `tools/sbom.py` | SPDX-2.3 JSON, refuses missing inputs |
| Status ledger | `docs/STATUS.md` | rows 1-87, each a command that was run |

## Evidence (all commands run by the captain, unpiped, exit codes as reported)

| # | Command | Exit | Result |
| --- | --- | --- | --- |
| 76 | `cmake --build build-apo --config Release` + `ctest --test-dir build-apo -C Release` | 0 / 0 | 100% tests passed out of 6 |
| 77 | four `dotnet build -c Release` runs | 0 x4 | 0 warnings, 0 errors |
| 78 | `dotnet run --project app/LibreSpatial.Updater.Tests -c Release -- --selftest` | 0 | 47/47 checks |
| 79 | `dotnet run --project app/LibreSpatial.Tray -c Release -- --selftest` | 0 | 55/55 checks |
| 80 | `tests/installer_check.ps1` | 0 | 156 checks passed |
| 81 | `installer/Install.ps1 -Action Probe` | 0 | record absent, dry run |
| 82 | `installer/wix/build.ps1 -Version 0.2.1 -AcceptEula` + `wix msi validate` | 0 / 0 | 180224 bytes, no findings |
| 83 | PowerShell `Parser::ParseFile` on `installer/wix/RunAction.ps1` | 0 | parse ok |
| 84 | stamped build + selftests + CLI `check` | 0 | 47/47 both ways; CLI reaches the feed |
| 85-87 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` | 0 / 0 | clean, 96 files, 0 findings |

## Work packages

| WP | Scope | State |
| --- | --- | --- |
| WP0-WP1 | contract documents, owner decisions D1-D8 | done |
| WP2 | `installer/Install.ps1` against `docs/INSTALL.md` | done offline, 156 checks |
| WP3 | updater library and CLI against `docs/DISTRIBUTION.md` | done offline, 47 checks |
| WP4 | tray app, config contract, update hand-off | done offline, 55 checks |
| WP5 | MSI against `docs/INSTALL.md` section 7 | built and validated, never installed |
| WP6 | release workflow against `docs/DISTRIBUTION.md` section 6 | authored, never executed |
| WP8 | effect chain: format acceptance, activation logging, child lifecycle | done offline, 6/6 tests |
| WP7 | proof inside the audio engine on this machine | open, needs the owner |

## What changed in this build

The effect chain now accepts the endpoint mix format the engine actually offers (a
`WAVE_FORMAT_EXTENSIBLE` wrapper around 32-bit float), logs from the COM entry points inward so
an activation is visible in `apo.log`, creates and locks the displaced effect inside `Initialize`
instead of `LockForProcess`, honours the `%ProgramData%\LibreSpatial\config\config.json`
contract with delete-sharing and stamp-after-parse, checks the child's format support before
locking it, refuses channel changes and reports the in-place flag honestly, resolves the displaced
effect through the endpoint record instead of counting registry subkeys, and returns a valid
`*supported` out-parameter. The installer gained `Repoint`, guarded key deletion, SID-wrapped
folder ACLs, a fixed backup timestamp guard and the consent/elevation exit codes. The updater
gained a build-time repository stamp, per-URL caching with ETag, a persisted backoff, a strictly
newer-only rule, a lock, an out-of-process hand-off with `result.json` and the 0/3010/1602/1223
mapping. The tray gained a bind-only form, atomic config writes and an update helper. The MSI
gained deferred apply/verify/repoint/restore/unregister/purge rows.

## Not proven (review these hardest)

1. **Nothing has run inside `audiodg` since WP8.** The chain, the log lines, the child lock and
   the format acceptance are covered by `os_apo_smoke`, `os_chain_unit` and `os_chain_host`, not
   by the engine. The expected live sequence is documented in `docs/STATUS.md` ("The task in
   progress").
2. **No package has been installed.** The MSI validates but its custom actions, the upgrade
   re-point and the uninstall purge have never executed.
3. **The release workflow has never run** - no remote, no tag, no token; only its YAML was parsed.
4. **`TARGET_ENDPOINT` is mandatory on upgrade** (a deferred SYSTEM action cannot read the user's
   default endpoint); a silent upgrade without it is refused by the launch condition.
5. **`APOProcess` still `memmove`s and runs an identity local stage**; the DSP arrives with M2.
6. **No commit exists.** Nothing in this tree is versioned yet.

## Reproduce

```
cmake --build build-apo --config Release
ctest --test-dir build-apo -C Release
dotnet build app/LibreSpatial.Updater/LibreSpatial.Updater.csproj -c Release
dotnet build app/LibreSpatial.Updater.Cli/LibreSpatial.Updater.Cli.csproj -c Release
dotnet build app/LibreSpatial.Updater.Tests/LibreSpatial.Updater.Tests.csproj -c Release
dotnet build app/LibreSpatial.Tray/LibreSpatial.Tray.csproj -c Release
dotnet run --project app/LibreSpatial.Updater.Tests -c Release -- --selftest
dotnet run --project app/LibreSpatial.Tray -c Release -- --selftest
powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File installer/wix/build.ps1 -Version 0.2.1 -AcceptEula
python tools/forbidden_terms.py .
python tools/licence_gate.py .
```

## Where to start the review

`docs/STATUS.md` (snapshot, ledger rows 58-87, open defects), `docs/AUDIT-2026-12-04.md`
(the 52 findings), `docs/PLATFORM.md` (measured facts), then the diff of the packages above.
