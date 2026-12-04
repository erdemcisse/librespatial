# Status — what is true right now

> Single source of truth for anyone picking this repo up. Every number below was produced by
> the command next to it on the date in the last column. If you change behaviour, **append** a
> row; do not edit history, and do not add a row you did not run.

Last updated: 2026-12-04.

## Snapshot

`LibreSpatial` is an Apache-2.0 system-wide spatial-audio and headphone-correction engine for
Windows. The C++20 DSP core, the COM APO shell, the .NET 10 updater library and CLI, the
endpoint installer and the self-tests build and pass (ctest 6/6, both gates clean, rows 38-39).
On 2026-12-04 the owner approved a live run: with the effect in the SFX slot of the test display,
`audiodg.exe` loads `LibreSpatialApo.dll` **only while a stream plays to that endpoint**, audio is
unchanged (-53.98 dBFS), but the engine-hosted APO wrote **no log line at all** (rows 30-34), so
the child chain is still unproven. Restore returned `FxProperties` and the Audio key
**byte-identical** to the baseline (row 36) after a manual `reg delete` + `audiosrv` restart
(rows 35, 37). **The machine is at its baseline** except `build\apo-backup` (the old
`%ProgramData%\OpenSpatial` was removed, row 53). The owner then asked for an in-depth plan audit
before more building, for two agents to share the work: it is in
[`docs/AUDIT-2026-12-04.md`](AUDIT-2026-12-04.md) (verdict REVISE for both the roadmap and the
APO), and the rules for both agents are in [`AGENTS.md`](../AGENTS.md) with project skills under
`docs/agent-skills/`. The leading explanation for the silent APO was that it refused the engine's
`WAVE_FORMAT_EXTENSIBLE` mix format (audit A30); WP8 fixed that and the other observability
gaps in code (rows 58-61), but none of it has been re-proven inside `audiodg` yet - that is
WP7, the next live step. The offline build is complete - WP2-WP6 and WP8 pass every offline
check (rows 76-88) - and [`docs/BUILD-REPORT-2026-12-04.md`](BUILD-REPORT-2026-12-04.md) is the
entry point for the independent review. The owner settled WP0 (decisions D1-D8,
product renamed to LibreSpatial), and **WP1 is done**: the contract documents (`INSTALL.md`,
`DISTRIBUTION.md`, `PLATFORM.md` §5.1, `ARCHITECTURE.md`, `SPEC.md`, `LICENSING.md`) now answer
the audit's R items, and each ends with a table of where the code does not match the contract
yet and which work package fixes it (rows 54-57).

**WP8 (make step 1 observable) is done offline.** The APO now accepts both spellings of
32-bit float PCM including the engine's `WAVE_FORMAT_EXTENSIBLE` mix format (A30), writes a log
line at every activation step - `DllGetClassObject`, `CreateInstance`, each `QueryInterface`,
`Initialize`, `LockForProcess`, `UnlockForProcess` with its processed-block count - and answers
`IAudioSystemEffects`/`IAudioSystemEffects2` (A1). The displaced effect is created and
initialised inside `Initialize` while the engine's init block is alive, not at lock time copying
a stale byte array (A12); the fallback log now probes `%ProgramData%` then the Windows temp
directory then the process temp, and `AppendUtf8` reports a failed write instead of claiming
success (A3). The child is asked whether it accepts the negotiated media types before it is
locked (A14), `APO_FLAG_INPLACE` is not advertised and the child is given a buffer of its own
unless it says it works in place (A15/A16), the single-record fallback counts the installer's
registry **values** (A20),
and the closest-match out-parameter is always written (A27/A28). The tests were extended to
match: `os_chain_host` now locks EXTENSIBLE media types, refuses a channel change, runs two lock
cycles and checks the marker interfaces; `os_chain_unit` covers the format predicate's branches.

**WP9 (the APO half of the review) is done offline** (rows 95-133): `APOProcess` now writes
`out->u32ValidFrameCount` on every path including no session and no child (A24), the child's
input flags come from the engine's input flags instead of the caller's pre-set output field
(A17), the three `LIBRESPATIAL_*` test hooks exist only in a test build of the DLL while the
shipped DLL ignores them (R46, proved by `os_hook_guard` against both DLLs), and a child that
does not work in place gets separate input and output buffers sized for blocks larger than the
lock descriptor promised (A15, proved by `os_chain_inplace` with a mock that refuses in-place).
Each fix has its red row and its green row; clean rebuild 0 warnings, ctest **10/10**, both
gates clean over **102 files**. The independent review found the four fixes proven but rejected
the diff for one regression it introduced: with the log hook compiled out of the shipped DLL,
`os_apo_smoke` wrote its lines into the live `%ProgramData%\LibreSpatial\logs\apo.log` that the
live check greps (D-WP9-1). `tests/live_log_check.py` now proves the suite leaves that file
untouched, `CMakeLists.txt` points the smoke test's `ProgramData` at the build tree, and the
red/green pair is in rows 153-159. The re-review accepted all four fixes and asked only that
three documents stop naming `LIBRESPATIAL_LOG_DIR` as the isolation; that correction is in and
the re-review passed WP9 (2026-12-04).

**WP10 (the installer half of the review) is done offline** (rows 136-177): I1 fixed the
strict-mode scalar failure in `Get-SlotValues`, I2 moved every custom action to
`[System64Folder]`, I3 creates `%ProgramData%\LibreSpatial`, `backup\` and `apo\` with a
protected SYSTEM+Administrators ACL **before** the first write and refuses a folder owned by
anyone else, I4/I8 restore `DisableProtectedAudioDG` from the record as a DWORD and delete it
when it was absent, I5 makes Verify follow the DLL a Repoint registered, I6 undoes a failed
Repoint, I7 schedules the major upgrade at `afterInstallInitialize` with the comment and
`INSTALL.md` aligned, I9 waits until `audiosrv` reports Stopped and treats a failed start as an
error, U1 packages `osupdate.*` and `LibreSpatial.Updater.dll` and makes `build.ps1` require
them, and U2 records `EndpointGuid` and reads `TARGET_ENDPOINT` back through a registry search.
`tests/installer_check.ps1` went from 156 to **210 checks**, then to **221** after the
independent review's WP10 findings (two MSI build blockers, a guard-rollback defect, two
unrequired build inputs); both gates clean over 104 files. The package builds from this tree:
`build-msi\LibreSpatial-0.2.1-x64.msi`, 217088 bytes, `wix msi validate` exit 0, and the
compiled package carries the five updater files. Installing it stays with WP7 step 2.

**WP11 (the release half of the review) is done offline** (rows 182-193): U3 builds the effect
into `build-apo`, where `installer/wix/build.ps1` looks for it; the tag value reaches PowerShell
through `env:` and is validated before any use; U6 builds the test project once and runs every
self-test with `--no-build` against the stamped output, then asserts that the packaged
`osupdate.exe` and tray carry the tag version and the repository stamp (the new `stamp` command
prints both as machine-readable lines); and U5 reads the digest recorded beside a package,
verifies it again while holding the file open without write sharing, and keeps it open until
msiexec exits, so the file that was verified is the file that runs. `tests/release_check.py`
parses the workflow (22 checks); updater self-test **52/52**, tray **55/55**, installer
**221 checks**, both gates clean over **104 files**. The re-review found one staging defect:
`build.ps1` writes the encoded version (`LibreSpatial-0.2.199-x64.msi` for tag `0.2.1`) while the
stage step looked for the tag name, so every tagged release would have failed there; the step now
copies the built name and publishes it under the tag name (rows 213-216). U4 (update
authenticity) is an owner question and is implemented nowhere (see "Owner decisions").

**WP2, WP3, WP4, WP5 and WP6 are done offline as well.** The installer now follows
[`docs/INSTALL.md`](INSTALL.md): the default output device and the EFX -> MFX -> SFX -> LFX ladder,
all-or-nothing rollback, admin-only timestamped backups, the versioned DLL name, the consent
record, the `1223` and `1602` codes, `-Action Repoint` for upgrades and a guarded delete of
`HKLM\SOFTWARE\LibreSpatial` on uninstall (rows 76-84). The updater follows
[`docs/DISTRIBUTION.md`](DISTRIBUTION.md) section 9: the repository is a build-time stamp
(`-p:UpdateRepository=OWNER/REPO`, no default in code), downloads are strictly newer behind a
lock unless `--allow-downgrade` is passed, the feed caches per URL with `If-None-Match` and a
persisted `nextAllowedUtc` backoff, and the hand-off runs msiexec `/i ... /passive /norestart`
and records `updates\<version>\result.json` with `0 / 3010 / 1602 / 1223`. The tray is a
framework-dependent `net10.0-windows` WinForms app whose `config.json` writer is covered byte
for byte by a C++ table, with an update path that copies the helper, hands off and reports the
result once. The MSI is built by the pinned WiX 7.0.1 with deferred actions for
Apply/Repoint/Verify/Restore/Unregister/Purge and validates clean, and
`.github/workflows/release.yml` turns a `v*` tag into the assets of `DISTRIBUTION.md` section 6.

Everything above is offline evidence on this machine: ctest 10/10, updater 52/52, tray 55/55,
installer 221 checks, both gates clean over 104 files, and an MSI of 217088 bytes with a clean
`wix msi validate` (rows 76-85, rebuilt in rows 200-201). **Nothing has run inside `audiodg` since WP8**: the child chain,
the activation log lines, the upgrade re-point and the whole release workflow are unit-,
table- and parser-level evidence only.

The tree has one local commit on `main` (row 230), made for the owner's public repository; it
has not been pushed.

## Proof ledger

| # | Command | Exit | Result | Date |
| --- | --- | --- | --- | --- |
| 1 | `cmake --build build-apo --config Release` | 0 | no errors, no warnings | 2026-12-04 |
| 2 | `ctest --test-dir build-apo -C Release` | 0 | 100% tests passed out of 5 (`os_unit`, `os_null_harness`, `os_apo_smoke`, `os_chain_unit`, `os_chain_host`) | 2026-12-04 |
| 3 | `python tools/forbidden_terms.py .` | 0 | clean, 61 files considered | 2026-12-04 |
| 4 | `python tools/licence_gate.py .` | 0 | 61 files scanned, 0 findings | 2026-12-04 |
| 5 | `powershell -NoProfile -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Probe` | 0 | endpoints listed, `signature check: ACTIVE`, `mode: dry run` | 2026-12-04 |
| 6 | elevated `installer/Install.ps1 -Action Apply -Slot SFX -AllowUnsigned -Apply` on `{0.0.0.00000000}.{<test-endpoint>}` | 0 | registered, backed up, slot written, `audiosrv` restarted, `DllPath` correct | 2026-12-04 |
| 7 | `tasklist /m OpenSpatialApo.dll` (after #6) | 0 | `audiodg.exe 19256 OpenSpatialApo.dll` — the effect chain reaches our object | 2026-12-04 |
| 8 | `build-apo\Release\os_loopback.exe` (after #6) | 0 | `peak_dbfs=-53.98 rms_dbfs=-56.99 samples=191040` — audio kept flowing, injected level returned unchanged | 2026-12-04 |
| 9 | `build-apo\Release\os_update_tests.exe --selftest` | 0 | 21/21 updater checks | 2026-12-04 (earlier session) |
| 10 | `git rev-parse --verify HEAD` | 1 | `Needed a single revision` — no commit exists | 2026-12-04 |
| 11 | `python tools/forbidden_terms.py .` (after `PROMPT.md` + this file) | 0 | clean, 63 files considered | 2026-12-04 |
| 12 | `python tools/licence_gate.py .` (same tree) | 0 | 63 files scanned, 0 findings | 2026-12-04 |
| 13 | `cmake --build build-apo --config Release` (session start) | 0 | 0 warnings | 2026-12-04 |
| 14 | `ctest --test-dir build-apo -C Release` (session start) | 0 | 100% tests passed out of 5 | 2026-12-04 |
| 15 | `python tools/forbidden_terms.py .` (session start) | 0 | clean, 63 files | 2026-12-04 |
| 16 | `python tools/licence_gate.py .` (session start) | 0 | 63 files, 0 findings | 2026-12-04 |
| 17 | `Install.ps1 -Action Probe -EndpointGuid '{0.0.0.00000000}.{<test-endpoint>}'` | 0 | `no matching render endpoints` - the long id form in the old task matched nothing (defect D1) | 2026-12-04 |
| 18 | `Install.ps1 -Action Probe -EndpointGuid '{<test-endpoint>}'`, `reg query` of `…\Audio`, `…\OpenSpatial\OriginalAPO`, the APO record; `tasklist /m OpenSpatialApo.dll` | 0 / 1 / 1 / 1 | SFX `{C9453E73-…}`, MFX `{13AB3EBD-…}`, `signature check: ACTIVE`, keys absent, DLL not loaded: machine is at pre-install state | 2026-12-04 |
| 19 | scratch repro of `Open-WriteKey`'s regex on `HKLM:\SOFTWARE\…\Render` | 0 | capture `:\SOFTWARE\…`, `OpenSubKey` → `$null`; trimmed name opens (defect D2: every write after the row-6 fix would throw) | 2026-12-04 |
| 20 | `ctest … -R os_chain_host` with the new 480-frame check, before the fix | 8 | `FAIL child also runs on an engine-sized 480-frame block` (defect D3) | 2026-12-04 |
| 21 | `cmake --build build-apo --config Release` + `ctest …` after the `APOProcess` fix | 0 / 0 | 0 warnings; 100% tests passed out of 5 | 2026-12-04 |
| 22 | `wc -l %ProgramData%\OpenSpatial\logs\apo.log` before/after `ctest` with `OPENSPATIAL_LOG_DIR` | 0 | 38 → 38 lines; tests now log to `build-apo\test-logs` (defect D4 closed) | 2026-12-04 |
| 23 | `ctest --test-dir build-apo -C Release` with `os_installer_check`, first run | 8 | 5/6 - fixture wrapped hex mid-byte (test bug, parser was right) | 2026-12-04 |
| 24 | `ctest --test-dir build-apo -C Release` after the fixture fix | 0 | 100% tests passed out of 6 | 2026-12-04 |
| 25 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` | 0 / 0 | clean, 64 files / 64 files, 0 findings | 2026-12-04 |
| 26 | `ctest --test-dir build-apo -C Release` after the doc edits | 0 | 100% tests passed out of 6 | 2026-12-04 |
| 27 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after `PLATFORM.md`, `INSTALL.md`, `PROMPT.md` (ctest count 5 → 6), `plan.md` | 0 / 0 | clean, 64 files / 64 files, 0 findings | 2026-12-04 |
| 28 | `reg export …\\Render\\{<test-endpoint>}\\FxProperties build\\baseline-fx.reg /y` (owner approved the live run) | 0 | SHA-256 `6C674EE4…12C3`, identical to the pre-install export from row 6 - the unrecorded earlier restore was byte-exact | 2026-12-04 |
| 29 | `reg query HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Audio > build\\baseline-audio.txt` | 0 | no `DisableProtectedAudioDG`; `HKLM\\SOFTWARE\\OpenSpatial` absent (query exit 1); live `apo.log` renamed to `apo.pre-live.log` | 2026-12-04 |
| 30 | elevated `Install.ps1 -Action Apply -Slot SFX -EndpointGuid {<test-endpoint>} -AllowUnsigned -Apply` | 0 (runner) | registered; backup recorded displaced `{C9453E73-…}`; `verified … slot SFX = {7F3C1A52-…}` (D1, D2 fixes exercised live). The EXIT line in the capture was garbled by mixed file encodings | 2026-12-04 |
| 31 | `tasklist /m OpenSpatialApo.dll` + `os_loopback.exe` unelevated, default device | 0 / 0 | `No tasks …`; loopback `peak_dbfs=-53.98` - but the default device is not the test display: three endpoints are active now (the test display, Headphones, Speakers), not two | 2026-12-04 |
| 32 | elevated: `tasklist` before/during `os_loopback.exe` (default device), `audiodg` module list | 0 | not loaded before or during; only a Windows APO in audiodg 30980; loopback peak -2.66 dBFS (other audio playing on the default device) | 2026-12-04 |
| 33 | elevated: same with `os_loopback.exe --endpoint {0.0.0.00000000}.{<test-endpoint>}` | 0 | **during stream `audiodg.exe 30980 OpenSpatialApo.dll`**, not loaded before; loopback `peak_dbfs=-53.98 rms_dbfs=-56.99`; **`apo.log` not created** | 2026-12-04 |
| 34 | elevated: `icacls …\\logs /grant *S-1-5-33:(OI)(CI)M`, `Restart-Service audiosrv`, loopback on the test display | 0 | DLL loaded in the new `audiodg 28144`, loopback -53.98 dBFS, **still no `apo.log`** - write-restricted-token hypothesis falsified. The grant was left on the folder | 2026-12-04 |
| 35 | elevated `Install.ps1 -Action Restore -EndpointGuid {<test-endpoint>} -Apply` | 1 | slots restored, `signature check re-enabled (value was absent before install)`, then `Remove-Item HKLM\\SOFTWARE\\OpenSpatial`: `Requested registry access is not allowed` - the script aborted **before** its `audiosrv` restart | 2026-12-04 |
| 36 | `reg export` after restore vs baseline; `reg query …\\Audio` vs baseline | 0 / 0 | `FxProperties` **SHA-256 identical** to baseline; Audio key identical; APO registration gone; `HKLM\\SOFTWARE\\OpenSpatial` still present (empty) | 2026-12-04 |
| 37 | elevated `reg delete HKLM\\SOFTWARE\\OpenSpatial /f`, `Restart-Service audiosrv`, `tasklist` during loopback on the test display, then `Install.ps1 -Action Probe` | 0 | key gone; DLL not loaded during stream; loopback -53.98 dBFS; Probe: original SFX/MFX, `signature check: ACTIVE`. **Machine back at baseline** except `%ProgramData%\\OpenSpatial` (config.json, logs, the S-1-5-33 grant) | 2026-12-04 |
| 38 | `cmake --build build-apo --config Release` + `ctest …` after the logger change (Known Folder fallback, temp-dir fallback log with error code, shared `ProgramDataRoot()` also used by the bypass watcher) | 0 / 0 | 0 warnings; 100% tests passed out of 6. **Not yet run inside audiodg** | 2026-12-04 |
| 39 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` | 0 / 0 | clean, 64 files / 64 files, 0 findings | 2026-12-04 |
| 40 | `ctest --test-dir build-apo -C Release` after `installer_check.ps1` stopped reading the MMDevices key (CI runners have no audio endpoints) | 0 | 100% tests passed out of 6 | 2026-12-04 |
| 41 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after `AGENTS.md`, `docs/agent-skills/*` (6 skills) | 0 / 0 | clean, 71 files / 71 files, 0 findings | 2026-12-04 |
| 42 | read-only checks for the audit: `dotnet tool list -g`, `where wix`, re-reading `Program.cs`, `ReleaseFeed.cs`, `UpdaterStore.cs`, `Install.ps1:467`, `child_chain.cpp`, `chain_apo.cpp` | 0 / 1 | no WiX installed; R6, R23, R26, R46, A1, A12, A20, A30 confirmed in code | 2026-12-04 |
| 43 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after `docs/AUDIT-2026-12-04.md` | 0 / 0 | clean, 72 files / 72 files, 0 findings | 2026-12-04 |
| 44 | `ctest --test-dir build-apo -C Release`; both gates after the STATUS rewrite, skill updates (A1/A3/A12/A30) and the audit's section 3 | 0 / 0 / 0 | 100% tests passed out of 6; clean, 72 files; 72 files, 0 findings | 2026-12-04 |
| 45 | both gates after recording owner decisions D1-D7 (STATUS, `PROMPT.md` and `AGENTS.md` package rule clarified per D1) | 0 / 0 | clean, 72 files; 72 files, 0 findings | 2026-12-04 |
| 46 | `gh api user`; `gh api repos/<owner>/OpenSpatial`; `gh search repos OpenSpatial`; web search | 0 / 1 / 0 / - | name free on the owner's account (404), but an active unrelated macOS headphone spatial-audio project and an older SDK organisation use it | 2026-12-04 |
| 47 | `gh api repos/<owner>/LibreSpatial`; `gh search repos LibreSpatial`; web search | 1 / 0 / - | 404 on the owner's account; no repository of that name; no product of that name found | 2026-12-04 |
| 48 | rename (D8): three `app/OpenSpatial.Updater*` folders and `.csproj` files moved, then a scripted text pass over live files | 0 | 240 replacements; ledger rows 1-45, the audit and the plan history left unchanged on purpose | 2026-12-04 |
| 49 | `cmake build-apo` + `cmake --build build-apo --config Release` (incremental after rename) | 0 / 0 | 2 x LNK4104 in `tests/mock_child.def` - pre-existing, hidden until now because earlier builds never relinked the mock; rows 1, 13, 21, 38 said "0 warnings" from incremental builds | 2026-12-04 |
| 50 | `cmake --build build-apo --config Release --clean-first` after marking the mock's exports `PRIVATE`; `ctest --test-dir build-apo -C Release` | 0 / 0 | **0 warnings** on a full rebuild; output `LibreSpatialApo.dll`; 100% tests passed out of 6 | 2026-12-04 |
| 51 | `dotnet build app/LibreSpatial.Updater/…csproj -c Release`; same for `.Cli`; `dotnet run --project app/LibreSpatial.Updater.Tests -c Release -- --selftest`; `osupdate version` | 0 / 0 / 0 / 0 | 0 warnings each; `21/21 checks passed`; `osupdate 0.1.0` | 2026-12-04 |
| 52 | `grep -rIci openspatial` over live files; `find -iname '*openspatial*'`; both gates | 0 / 0 / 0 / 0 | old name only in ledger rows 1-45, the audit and the plan history; no paths; clean, 72 files; 72 files, 0 findings | 2026-12-04 |
| 53 | owner's yes; `Get-ChildItem %ProgramData%\OpenSpatial -Recurse`; `Remove-Item -Recurse -Force`; `Test-Path` | 0 / 0 / 0 | 3 items, 4086 bytes (`config.json`, `logs\apo.pre-live.log`); removed; `Test-Path` False. The two ACL grants went with the folder | 2026-12-04 |
| 54 | independent review (fresh read-only reviewer) of the WP1 contract docs against the R items, the code and D1-D8 | - | verdict **REVISE**: 16 of 25 R items answered, 9 partly; 14 findings incl. incomplete install rollback (D6), files in use, unobservable hand-off exit code, 2 false drift rows, `CoCreateInstance` claim false | 2026-12-04 |
| 55 | spot checks of three review claims: `Install.ps1` params; `child_chain.cpp` creation route; `PollConfig` order in `chain_apo.cpp` | 0 | all three confirmed (`-BackupDir` exists; `LoadLibraryExW` + `DllGetClassObject` first, `CoCreateInstance` last; timestamp stored before open) | 2026-12-04 |
| 56 | second independent review of the revised docs | - | verdict **REVISE**: all 14 earlier findings fixed or tracked; 11 new problems (top: MSI did not pass `-AllowUnsigned`; UI sequence skipped in silent installs; 1223 unreachable and `/passive` reboots) - all fixed in the docs, not re-reviewed | 2026-12-04 |
| 57 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` after the WP1 fixes | 0 / 0 | clean, 72 files; 72 files, 0 findings | 2026-12-04 |
| 58 | `cmake --build build-apo --config Release` after the WP8 source rewrite (`apo_format.h` new; `chain_apo.h/.cpp`, `apo_log.cpp`, `dllmain.cpp`, `child_chain.cpp`) | 0 | `LibreSpatialApo.dll` relinked, no warning lines | 2026-12-04 |
| 59 | `ctest --test-dir build-apo -C Release` (piped through `tail`, so the pipeline's status is not ctest's) | 0 | **5/6**: `os_chain_host` failed its three marker-count checks because the marker file from an earlier run was never cleared | 2026-12-04 |
| 60 | same build and ctest after clearing the marker file at test start | 0 | **5/6**: one failure, `child received APOProcess three times` - the mock records only its first process call (`calls_++ == 0`), so the expectation was wrong, not the code | 2026-12-04 |
| 61 | `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release` (no pipe) after aligning that expectation | 0 / 0 | 0 warnings; **100% tests passed out of 6** | 2026-12-04 |
| 62 | `python tools/forbidden_terms.py .` after the WP8 edits and the new tests | 0 | clean, 74 files considered | 2026-12-04 |
| 63 | `python tools/licence_gate.py .` (same tree) | 0 | 74 files scanned, 0 finding(s) | 2026-12-04 |
| 64 | `python tools/forbidden_terms.py .` after the WP8 doc update | 0 | clean, 74 files considered | 2026-12-04 |
| 65 | `python tools/licence_gate.py .` (same tree) | 0 | 74 files scanned, 0 finding(s) | 2026-12-04 |
| 66 | `dotnet --version`; `dotnet tool restore` with `.config/dotnet-tools.json` pinning `wix` 7.0.1 | 0 / 0 | SDK 10.0.402; `Tool 'wix' (version '7.0.1') was restored. Available commands: wix` | 2026-12-04 |
| 67 | `python tools/forbidden_terms.py .` after the manifest and `LICENSING.md` row | 0 | forbidden-terms: clean (76 file(s) considered) | 2026-12-04 |
| 68 | `python tools/licence_gate.py .` (same tree) | 0 | 76 files scanned, 0 finding(s) | 2026-12-04 |
| 69 | `dotnet build app/LibreSpatial.Tray -c Release` | 0 | Build succeeded, 0 Warning(s), 0 Error(s) | 2026-12-04 |
| 70 | `dotnet run --project app/LibreSpatial.Tray -c Release -- --selftest` | 0 | `24/24 checks passed` (contract bytes, no BOM, tmp removed, missing file, toggle round-trip, unparsable repair, newer-schema refusal, failed write keeps state) | 2026-12-04 |
| 71 | `python tools/forbidden_terms.py .` after the tray sources | 0 | clean, 82 files considered | 2026-12-04 |
| 72 | `python tools/licence_gate.py .` (same tree) | 0 | 82 files scanned, 0 finding(s) | 2026-12-04 |
| 73 | `cmake --build build-apo --config Release; ctest --test-dir build-apo -C Release` after moving the bypass parser into `chain_parse` and adding the tray-bytes table | 0 / 0 | 0 warnings; **100% tests passed out of 6** | 2026-12-04 |
| 74 | `dotnet build app/LibreSpatial.Updater -c Release`; `dotnet build app/LibreSpatial.Updater.Cli -c Release`; `dotnet run --project app/LibreSpatial.Updater.Tests -c Release -- --selftest` after WP3 (captain re-ran all three) | 0 / 0 / 0 | 0 warnings each; **46/46 checks passed in 216 ms** (was 21 before WP3) | 2026-12-04 |
| 75 | `dotnet run --project app/LibreSpatial.Updater.Cli -c Release -- check` on this unstamped build | 1 | prints the D4 failure and makes no request: "this build carries no update repository; rebuild with -p:UpdateRepository=OWNER/REPO" | 2026-12-04 |

| 76 | `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release` (unpiped) | 0 / 0 | `LibreSpatialApo.dll` and five test binaries relinked, no warning lines; **100% tests passed out of 6** | 2026-12-04 |
| 77 | `dotnet build` of `LibreSpatial.Updater`, `.Cli`, `.Tests`, `.Tray` (`-c Release`) | 0 x4 | 0 warnings, 0 errors each | 2026-12-04 |
| 78 | `dotnet run --project app/LibreSpatial.Updater.Tests -c Release --no-build -- --selftest` | 0 | **47/47 checks passed** in 241 ms (46 before; `ReleaseFeed` gained a repository-provider seam so the unstamped check also passes on a stamped build) | 2026-12-04 |
| 79 | `dotnet run --project app/LibreSpatial.Tray -c Release --no-build -- --selftest` | 0 | **55/55 checks passed** | 2026-12-04 |
| 80 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` | 0 | `installer check: all checks passed (156 checks)` (109 before WP2b); the unregister section prints the expected access-denied warning for the synthetic key | 2026-12-04 |
| 81 | `powershell ... installer/Install.ps1 -Action Probe` | 0 | `install record: absent` / `administrator: False` / `mode: dry run (no writes)` | 2026-12-04 |
| 82 | `installer/wix/build.ps1 -Version 0.2.1 -AcceptEula`; `dotnet tool run wix msi validate build-msi/LibreSpatial-0.2.1-x64.msi -acceptEula wix7` | 0 / 0 | `LibreSpatial-0.2.1-x64.msi` **180224 bytes**, SHA-256 `f0e21ab936229c795820cf186808e0a7a1e76e3d8846ced5016f634ed2b1329c`; validate printed no findings (176128 bytes / `cf174b207a829d7e66481a8a5636e6f7bddec735276d7c60d3a819d740e07562` before `RunAction.ps1` gained the Repoint verb) | 2026-12-04 |
| 83 | `[System.Management.Automation.Language.Parser]::ParseFile('installer/wix/RunAction.ps1')` after adding `Repoint`, `-Apply` and `-NoRestart` | 0 | `parse ok`; the new branch forwards `-DllPath (Join-Path $installDir $DllFile)` with the consent env var set | 2026-12-04 |
| 84 | `dotnet build app/LibreSpatial.Updater.Tests -c Release -p:UpdateRepository=example/feed`; same build without the property; selftest twice; stamped `dotnet run --project app/LibreSpatial.Updater.Cli -c Release -- check` | 0 x5 | 47/47 both ways; the stamped CLI asks `example/feed` and prints `no published release at example/feed`, the unstamped one prints the D4 message (row 75) | 2026-12-04 |
| 85 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after the MSI and workflow edits | 0 / 0 | `clean (96 file(s) considered)` / `96 files scanned, 0 finding(s)` | 2026-12-04 |
| 86 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after the STATUS rewrite | 0 / 0 | `forbidden-terms: clean (96 file(s) considered)` / `licence gate: 96 files scanned, 0 finding(s)` | 2026-12-04 |
| 87 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` (re-run after the ledger rows were appended) | 0 / 0 | `forbidden-terms: clean (96 file(s) considered)` / `96 files scanned, 0 finding(s)` | 2026-12-04 |
| 88 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after `docs/BUILD-REPORT-2026-12-04.md` was added | 0 / 0 | `forbidden-terms: clean (97 file(s) considered)` / `licence gate: 97 files scanned, 0 finding(s)` | 2026-12-04 |
| 89 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after the snapshot and audit-pack edits | 0 / 0 | `forbidden-terms: clean (97 file(s) considered)` / `licence gate: 97 files scanned, 0 finding(s)` | 2026-12-04 |
| 90 | independent review: `cmake --build build-apo --config Release --clean-first`; `ctest --test-dir build-apo -C Release`; `dotnet build` x4 `--no-incremental`; both self-tests; `tests/installer_check.ps1`; both gates; `sha256sum` + `wix msi validate` on the 0.2.1 MSI | 0 (all) | 0 warnings; 6/6; 0 warnings x4; 47/47; 55/55; 156 checks; clean 97 / 0 findings; SHA-256 `f0e21ab9...b1329c`, no findings - rows 76-89 reproduce | 2026-12-04 |
| 91 | scratch PS 5.1 repro: parent `Set-StrictMode -Version Latest`, child reads `.Count` of a one-item `Where-Object` result (the `RunAction.ps1` -> `Install.ps1` `Get-SlotValues` pattern) | 1 | `The property 'Count' cannot be found on this object` - review finding I1 | 2026-12-04 |
| 92 | `icacls C:\ProgramData` | 0 | `BUILTIN\Users:(CI)(WD,AD,WEA,WA)`, `CREATOR OWNER:(OI)(CI)(IO)(F)` inherited - review finding I3 | 2026-12-04 |
| 93 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after `docs/REVIEW-2026-12-04.md` and rows 90-92 | 0 / 0 | `clean (98 file(s) considered)` / `98 files scanned, 0 finding(s)` | 2026-12-04 |
| 94 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after the remediation handover (task in progress, WP9-WP11 rows) | 0 / 0 | `clean (98 file(s) considered)` / `98 files scanned, 0 finding(s)` | 2026-12-04 |
| 95 | `cmake --build build-apo --config Release --clean-first` (WP9 baseline, after claiming the WP9 row) | 0 | clean-first rebuild, 0 warnings | 2026-12-04 |
| 96 | `ctest --test-dir build-apo -C Release` (WP9 baseline) | 0 | `100% tests passed out of 6` (`os_unit`, `os_null_harness`, `os_installer_check`, `os_apo_smoke`, `os_chain_unit`, `os_chain_host`) | 2026-12-04 |
| 97 | `python tools/forbidden_terms.py .` (after the claim edit) | 0 | `clean (98 file(s) considered)` | 2026-12-04 |
| 98 | `python tools/licence_gate.py .` (after the claim edit) | 0 | `98 files scanned, 0 finding(s)` | 2026-12-04 |
| 99 | `ctest --test-dir build-apo -C Release -R os_chain_edge --output-on-failure` (A24 red check first: `tests/chain_edge.cpp`, shared `tests/fake_media_type.h`, CMake `os_chain_edge`) | 8 | `0% tests passed, 1 tests failed out of 1`; `FAIL no session: output frame count mirrors the input`; `FAIL no child: output frame count mirrors the input`; `chain edge: 2 failure(s)` - review A24 reproduced | 2026-12-04 |
| 100 | `python tools/forbidden_terms.py .` (after the A24 test edit) | 0 | `clean (100 file(s) considered)` | 2026-12-04 |
| 101 | `python tools/licence_gate.py .` (after the A24 test edit) | 0 | `100 files scanned, 0 finding(s)` | 2026-12-04 |
| 102 | `cmake --build build-apo --config Release` (after the A24 fix in `apo/src/chain_apo.cpp`) | 0 | 0 warnings, 0 errors | 2026-12-04 |
| 103 | `ctest --test-dir build-apo -C Release` (after the A24 fix) | 0 | `100% tests passed out of 7`; `os_chain_edge` now passes (was 2 failure(s)) | 2026-12-04 |
| 104 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` (after the A24 fix and rows 102-103) | 0 / 0 | `clean (100 file(s) considered)` / `100 files scanned, 0 finding(s)` | 2026-12-04 |
| 105 | `ctest --test-dir build-apo -C Release -R os_chain_flags --output-on-failure` (A17 red check first: mock records `call in-flags=` per call; `os_chain_flags` presets the output silent) | 8 | `0% tests passed, 1 tests failed out of 1`; `FAIL child is told the input buffer is valid, not silent` - review A17 reproduced | 2026-12-04 |
| 106 | `python tools/forbidden_terms.py .` (after the A17 test edit) | 0 | `clean (100 file(s) considered)` | 2026-12-04 |
| 107 | `python tools/licence_gate.py .` (after the A17 test edit) | 0 | `100 files scanned, 0 finding(s)` | 2026-12-04 |
| 108 | `cmake --build build-apo --config Release` (after the A17 fix) | 0 | 0 warnings, 0 errors | 2026-12-04 |
| 109 | `ctest --test-dir build-apo -C Release` (after the A17 fix) | 0 | `100% tests passed out of 8`; `os_chain_flags` passes (was 1 failure) | 2026-12-04 |
| 110 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` (after the A17 fix and rows 108-109) | 0 / 0 | `clean (100 file(s) considered)` / `100 files scanned, 0 finding(s)` | 2026-12-04 |
| 111 | `ctest --test-dir build-apo -C Release -R os_hook_guard --output-on-failure` (R46 red check first: `tests/hook_guard.cpp`, test-hook build variants `osapo_test`/`osapo_core_test`; no source guard yet) | 8 | `0% tests passed, 1 tests failed out of 1`; `FAIL shipped build ignores LIBRESPATIAL_CHILD_CLSID/_CHILD_DLL`; `FAIL shipped build ignores LIBRESPATIAL_LOG_DIR` - review R46 reproduced; the test build honoured both hooks, so the guard itself works | 2026-12-04 |
| 112 | `python tools/forbidden_terms.py .` (after the R46 test edit) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 113 | `python tools/licence_gate.py .` (after the R46 test edit) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 114 | `cmake --build build-apo --config Release` (after the R46 fix: `LIBRESPATIAL_TEST_HOOKS` guards in `apo/src/child_chain.cpp` and `apo/src/apo_log.cpp`) | 0 | 0 warnings, 0 errors | 2026-12-04 |
| 115 | `ctest --test-dir build-apo -C Release -R os_hook_guard --output-on-failure` (after the R46 fix) | 0 | `100% tests passed out of 1`; `os_hook_guard` passes (was 2 failure(s): shipped DLL honoured both hooks) | 2026-12-04 |
| 116 | `ctest --test-dir build-apo -C Release` (after the R46 fix) | 0 | `100% tests passed out of 9`; `os_hook_guard` included | 2026-12-04 |
| 117 | `python tools/forbidden_terms.py .` (after the R46 fix and rows 114-116) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 118 | `python tools/licence_gate.py .` (after the R46 fix and rows 114-116) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 119 | `ctest --test-dir build-apo -C Release -R os_chain_inplace --output-on-failure` (A15 red check first: mock refuses in-place via `LIBRESPATIAL_MOCK_INPLACE=0` and records `call aliased=`; `os_chain_inplace` asserts a distinct child buffer) | 8 | `0% tests passed, 1 tests failed out of 1`; `FAIL in-place refusal: the child gets a buffer of its own`; the other two checks (frame count, child result) passed - review A15 reproduced | 2026-12-04 |
| 120 | `python tools/forbidden_terms.py .` (after the A15 test edit) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 121 | `python tools/licence_gate.py .` (after the A15 test edit) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 122 | `cmake --build build-apo --config Release` (after the A15 fix: child in-place flag read in `LockChild`, separate `child_in_buffer`/`child_out_buffer` sized from `kChildBufferFrames`, distinct `pBuffer` for a non-in-place child) | 0 | no warnings, no errors | 2026-12-04 |
| 123 | `ctest --test-dir build-apo -C Release -R os_chain_inplace --output-on-failure` (after the A15 fix) | 0 | `100% tests passed out of 1`; the mock child recorded `call aliased=0` - review A15 closed | 2026-12-04 |
| 124 | `ctest --test-dir build-apo -C Release -R os_chain_host --output-on-failure` (after the A15 fix, because `os_chain_host` locks 128 frames then processes 480) | 0 | `100% tests passed out of 1`; the 480-frame block still reaches the child (the first A15 attempt failed this check) | 2026-12-04 |
| 125 | `ctest --test-dir build-apo -C Release` (after the A15 fix) | 0 | `100% tests passed out of 10` | 2026-12-04 |
| 126 | `python tools/forbidden_terms.py .` (after the A15 fix and rows 122-125) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 127 | `python tools/licence_gate.py .` (after the A15 fix and rows 122-125) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 128 | `python tools/forbidden_terms.py .` (after rows 122-127) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 129 | `python tools/licence_gate.py .` (after rows 122-127) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 130 | `cmake --build build-apo --config Release --clean-first` (WP9 close-out, after the A15 fix and the `docs/ARCHITECTURE.md` flag correction) | 0 | clean rebuild, 0 warnings, 0 errors | 2026-12-04 |
| 131 | `ctest --test-dir build-apo -C Release` (WP9 close-out) | 0 | `100% tests passed out of 10` | 2026-12-04 |
| 132 | `python tools/forbidden_terms.py .` (after the `docs/ARCHITECTURE.md` flag correction) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 133 | `python tools/licence_gate.py .` (after the `docs/ARCHITECTURE.md` flag correction) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 134 | `python tools/forbidden_terms.py .` (after the WP9 snapshot, task-list and row edits) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 135 | `python tools/licence_gate.py .` (after the WP9 snapshot, task-list and row edits) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 136 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (WP10 baseline, before the first red check) | 0 | `installer check: all checks passed (156 checks)` | 2026-12-04 |
| 137 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (I1 red check first: a real `HKCU` FxProperties key whose slot holds one CLSID, read under `Set-StrictMode -Version Latest`) | 1 | `installer check: 1 failure(s)`; `FAIL a slot holding one CLSID survives strict mode (review I1)`; actual `The property 'Count' cannot be found on this object.` - the strict-mode scalar failure from the review | 2026-12-04 |
| 138 | `python tools/forbidden_terms.py .` (after the I1 red check) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 139 | `python tools/licence_gate.py .` (after the I1 red check) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 140 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the I1 fix: `Get-SlotValues` wraps its pipeline in `@()`) | 0 | `installer check: all checks passed (159 checks)` | 2026-12-04 |
| 141 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (I2 red check first: `Product.wxs` must use `[System64Folder]` in every custom action and never `[SystemFolder]`) | 1 | `installer check: 2 failure(s)`; `the package never uses the 32-bit SystemFolder` actual 8; `every custom action uses System64Folder` actual 0 | 2026-12-04 |
| 142 | `python tools/forbidden_terms.py .` (after the I2 red check) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 143 | `python tools/licence_gate.py .` (after the I2 red check) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 144 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the I2 fix: every custom action uses `[System64Folder]`) | 0 | `installer check: all checks passed (161 checks)` | 2026-12-04 |
| 145 | `python tools/forbidden_terms.py .` (after the I2 `Product.wxs` edit) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 146 | `python tools/licence_gate.py .` (after the I2 `Product.wxs` edit) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 147 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (I3 red check first: product folders created protected, a user-owned folder refused, Apply prepares them before writing) | 1 | `installer check: 4 failure(s)`; `FAIL the product folders are created before any write (review I3)`; `FAIL a folder owned by a user is refused (review I3)`; `FAIL a folder owned by SYSTEM is accepted`; `FAIL apply prepares the product folders before it writes` | 2026-12-04 |
| 148 | `python tools/forbidden_terms.py .` (after the I3 red check) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 149 | `python tools/licence_gate.py .` (after the I3 red check) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 150 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the I3 fix: `Initialize-ProductFolders` creates root/backup/apo, refuses a folder not owned by SYSTEM or Administrators, protects children before the root, and Apply calls it before `Save-Backup`) | 0 | `installer check: all checks passed (171 checks)` | 2026-12-04 |
| 151 | `python tools/forbidden_terms.py .` (after the I3 fix) | 0 | `clean (101 file(s) considered)` | 2026-12-04 |
| 152 | `python tools/licence_gate.py .` (after the I3 fix) | 0 | `101 files scanned, 0 finding(s)` | 2026-12-04 |
| 153 | `python tests/live_log_check.py --ctest-dir build-apo --config Release` (D-WP9-1 red check first: run `os_apo_smoke` and compare the live log before and after) | 1 | `live log guard: C:\ProgramData\LibreSpatial\logs\apo.log changed during ^os_apo_smoke$`; before `(6553, fd4544fe...)`, after `(7649, 4c50c56f...)` | 2026-12-04 |
| 154 | `cmake --build build-apo --config Release` (after the `CMakeLists.txt` ProgramData override) | 0 | 0 warnings, 0 errors | 2026-12-04 |
| 155 | `python tests/live_log_check.py --ctest-dir build-apo --config Release` (after the fix) | 0 | `live log guard: C:\ProgramData\LibreSpatial\logs\apo.log unchanged during ^os_apo_smoke$ (before=(7649, 4c50c56f...))` | 2026-12-04 |
| 156 | `cmake --build build-apo --config Release` (after the `tests/chain_host.cpp` marker-comment correction) | 0 | 0 warnings, 0 errors | 2026-12-04 |
| 157 | `ctest --test-dir build-apo -C Release` (after D-WP9-1) | 0 | `100% tests passed out of 10` (2.35 s) | 2026-12-04 |
| 158 | `python tools/forbidden_terms.py .` (after D-WP9-1 and the comment correction) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 159 | `python tools/licence_gate.py .` (after D-WP9-1 and the comment correction) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 160 | `python tools/forbidden_terms.py .` (after the WP9 snapshot and ledger edits) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 161 | `python tools/licence_gate.py .` (after the WP9 snapshot and ledger edits) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 162 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (I4/I8 red check first: guard record restored as a DWORD, deleted when absent, used by Restore/Unregister, written as DWORD by Apply) | 1 | `installer check: 6 failure(s)` - FAIL `an absent guard is recorded and restored (review I4)` (actual `cannot open for writing: HKCU:\Software\LibreSpatialTest-...`), `the guard is written as a DWORD (review I8)` (actual `...|missing`), `the guard value stays 1` (actual `-1`), `restore restores the guard from the record`, `unregister restores the guard through the same helper`, `apply sets the guard as a DWORD` | 2026-12-04 |
| 163 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the I4/I8 fix: `Set-DwordValue`, DWORD restore, `Restore-GuardFromRecord` at every Restore/Unregister, Apply writes a DWORD) | 0 | `installer check: all checks passed (178 checks)` | 2026-12-04 |
| 164 | `python tools/forbidden_terms.py .` (after the I4/I8 fix) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 165 | `python tools/licence_gate.py .` (after the I4/I8 fix) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 166 | `python tools/forbidden_terms.py .` (after the I4/I8 ledger rows) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 167 | `python tools/licence_gate.py .` (after the I4/I8 ledger rows) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 168 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (I5/I6/I7 red checks first: verify follows a repointed DLL, a failed repoint is undone, the upgrade schedule matches its comment and `docs/INSTALL.md`) | 1 | `installer check: 9 failure(s)` - FAIL `verify looks where the repoint registered the dll` (actual `verify failed: registered DLL is missing: LibreSpatialApo-1.2.3.4.dll`), `verify reports a recorded dll path that is missing` (False), `a failed repoint unregisters the new dll` (0), `unregisters the repointed dll` (empty), `restores the previous dll name` (False), `restores the previous dll path` (False), `the major upgrade runs at InstallInitialize` (False), `the upgrade comment names its schedule` (False), `the install document names the upgrade schedule` (False) | 2026-12-04 |
| 169 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the I5/I6/I7 fix and two test-data corrections: the missing-path case now keeps the recorded file name in a folder that does not exist, and I6 brings its own prior record) | 0 | `installer check: all checks passed (191 checks)` | 2026-12-04 |
| 170 | `python tools/forbidden_terms.py .` (after the I5/I6/I7 fix and rows) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 171 | `python tools/licence_gate.py .` (after the I5/I6/I7 fix and rows) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 172 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (I9 red check first: a restart waits until the service reports STOPPED, a service that never stops is an error, a failed start is an error) | 1 | `installer check: 3 failure(s)` - FAIL `the restart stops, waits until the service is STOPPED, then starts` (False), `a service that never stops is an error` (False), `a failed start is an error` (False) | 2026-12-04 |
| 173 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the I9 fix: `Invoke-Sc`, `Get-AudioServiceState`, `Wait-AudioServiceStopped` polls for 30 s, a nonzero `sc start` throws) | 0 | `installer check: all checks passed (196 checks)` | 2026-12-04 |
| 174 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (U1/U2 red checks first: the package ships `osupdate.*` and `LibreSpatial.Updater.dll`, `build.ps1` requires every packaged output, Apply records the endpoint GUID, the package reads it back from the install record, the launch message names the record) | 1 | `installer check: 13 failure(s)` - FAIL the five `the msi ships <file>` checks, `the feature installs the updater component`, the four `build.ps1 requires <file>` checks, `apply records the endpoint guid`, `the package reads the endpoint guid from the install record`, `apply writes the endpoint guid through the helper` | 2026-12-04 |
| 175 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the U1/U2 fix: `CmpUpdater` ships five files, `build.ps1` requires them, `Write-EndpointValue` records `EndpointGuid` in the install record, `TARGET_ENDPOINT` reads it through a registry search, the launch message names the record) | 0 | `installer check: all checks passed (210 checks)` | 2026-12-04 |
| 176 | `python tools/forbidden_terms.py .` (after the WP10 code fixes) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 177 | `python tools/licence_gate.py .` (after the WP10 code fixes) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 178 | `python tools/forbidden_terms.py .` (after the WP10 documentation alignment) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 179 | `python tools/licence_gate.py .` (after the WP10 documentation alignment) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 180 | `python tools/forbidden_terms.py .` (after rows 174-179) | 0 | `clean (102 file(s) considered)` | 2026-12-04 |
| 181 | `python tools/licence_gate.py .` (after rows 174-179) | 0 | `102 files scanned, 0 finding(s)` | 2026-12-04 |
| 182 | `dotnet run --project app/LibreSpatial.Updater.Tests -c Release --no-build -- --selftest` (U5 red checks first: a package outside `updates\<version>\`, a package without a digest, a tampered package, and the package held unwritable while msiexec runs) | 1 | `46/51 checks passed in 285 ms` - 5 failures: `the verified digest must sit beside the package for the later hand-off`, `expected 1603, got 0` three times (location, no digest, tampered) and `msiexec could open the package for writing while it ran` | 2026-12-04 |
| 183 | `dotnet run --project app/LibreSpatial.Updater.Tests -c Release --no-build -- --selftest` (after the U5 fix: `PackageIntegrity` records the verified digest, `Handoff` refuses a foreign folder and holds the file open without write sharing across msiexec) | 0 | `51/51 checks passed` | 2026-12-04 |
| 184 | `python tests/release_check.py` (U3/U6/tag red checks first: effect built into `build-apo`, tag passed through `env:`, self-tests `--no-build`, a stamp step after staging) | 1 | `release check: 18 failure(s)` | 2026-12-04 |
| 185 | `python tests/release_check.py` (after the release-workflow rewrite) | 0 | `release check: all checks passed (19 checks)` | 2026-12-04 |
| 186 | `dotnet run --project app/LibreSpatial.Updater.Tests -c Release --no-build -- --selftest` (U6 red check first: `osupdate stamp` prints the version and repository the build carries) | 1 | `51/52 checks passed` - FAIL `cli: stamp prints the version and repository this build carries` | 2026-12-04 |
| 187 | `dotnet run --project app/LibreSpatial.Updater.Tests -c Release --no-build -- --selftest` (after the `stamp` command) | 0 | `52/52 checks passed` | 2026-12-04 |
| 188 | `dotnet run --project app/LibreSpatial.Tray -c Release -- --selftest` | 0 | `55/55 checks passed` | 2026-12-04 |
| 189 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after the WP11 code) | 0 | `installer check: all checks passed (210 checks)` | 2026-12-04 |
| 190 | `python tools/forbidden_terms.py .` (after the WP11 code) | 0 | `clean (104 file(s) considered)` | 2026-12-04 |
| 191 | `python tools/licence_gate.py .` (after the WP11 code) | 0 | `104 files scanned, 0 finding(s)` | 2026-12-04 |
| 192 | `cmake --build build-apo --config Release --clean-first` (after the WP11 code) | 0 | no errors, no warnings | 2026-12-04 |
| 193 | `ctest --test-dir build-apo -C Release` (after the clean rebuild) | 0 | `100% tests passed out of 10` | 2026-12-04 |
| 194 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after adding the review checks: endpoint search type, one file per generated component, five updater components, two build inputs, executed numeric guard restore, executed guard rollback) | 1 | `installer check: 11 failure(s)` - endpoint search has no `Type`, `CmpUpdater` holds five files, five component refs absent, `build.ps1` does not require `osupdate.deps.json`/`.runtimeconfig.json`, a rolled-back apply leaves the guard as `DWord 2` and does not delete an absent value | 2026-12-04 |
| 195 | `python tools/forbidden_terms.py .` (after the review checks) | 0 | `clean (104 file(s) considered)` | 2026-12-04 |
| 196 | `python tools/licence_gate.py .` (after the review checks) | 0 | `104 files scanned, 0 finding(s)` | 2026-12-04 |
| 197 | `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` (after fixing F-WP10-1..6) | 0 | `installer check: all checks passed (221 checks)` | 2026-12-04 |
| 198 | `python tools/forbidden_terms.py .` (after the WP10 fixes) | 0 | `clean (104 file(s) considered)` | 2026-12-04 |
| 199 | `python tools/licence_gate.py .` (after the WP10 fixes) | 0 | `104 files scanned, 0 finding(s)` | 2026-12-04 |
| 200 | `powershell -NoProfile -ExecutionPolicy Bypass -File installer/wix/build.ps1 -Version 0.2.1 -Validate -AcceptEula` | 0 | `built ...LibreSpatial-0.2.1-x64.msi (217088 bytes)`; `validate exit code: 0` | 2026-12-04 |
| 201 | `dotnet tool run wix msi decompile build-msi/LibreSpatial-0.2.1-x64.msi -o %TEMP%\msi-tables.wxs -acceptEula wix7` | 0 | the package tables carry `CmpUpdaterExe`, `CmpUpdaterExeDll`, `CmpUpdaterDeps`, `CmpUpdaterRuntimeConfig`, `CmpUpdaterLib` (one file each) and `TargetEndpointReg ... Type="raw"` | 2026-12-04 |
| 202 | `python tools/forbidden_terms.py .` (after correcting the WP10 records) | 0 | `clean (104 file(s) considered)` | 2026-12-04 |
| 203 | `python tools/licence_gate.py .` (after correcting the WP10 records) | 0 | `104 files scanned, 0 finding(s)` | 2026-12-04 |
| 204 | `git diff --no-index old new` over the WP10 baseline tree and the working tree, then `git apply --check` in a scratch repository seeded with the baseline | 0 | `APPLY_CHECK_OK`; `%TEMP%\librespatial-wp10.diff` regenerated, 1133 lines (the previous 941-line artifact was corrupt) | 2026-12-04 |
| 205 | `python tools/forbidden_terms.py .` (after the WP11 document edits) | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 206 | `python tools/licence_gate.py .` (after the WP11 document edits) | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 207 | `git diff --no-index old new` over the reconstructed WP11 baseline (release.yml 131 lines, `Program.cs` 847, `Cli.cs` 369) and the working tree, new files included, then `git apply --check` in a scratch repository seeded with the old tree | 0 | `APPLY_CHECK_OK`; `%TEMP%\librespatial-wp11.diff`, 7 file diffs, 1013 lines (no pre-change snapshot exists for `Installer.cs` or `PackageDownloader.cs`; they ride in full and the hand-off names the changed functions) | 2026-12-04 |
| 208 | `python tools/forbidden_terms.py .` (after recording rows 205-207) | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 209 | `python tools/licence_gate.py .` (after recording rows 205-207) | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 210 | `python tools/forbidden_terms.py .` (after the WP11 plan record) | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 211 | `python tools/licence_gate.py .` (after the WP11 plan record) | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 212 | `sed` normalization of the `a/new/` headers in `%TEMP%\librespatial-wp11.diff`, then `git apply --check` in a fresh scratch repository seeded with the old tree | 0 | `APPLY_CHECK_OK`; 7 file diffs, 1013 lines, every header now `a/<path>` / `b/<path>` | 2026-12-04 |
| 213 | `python tests/release_check.py` (with the F-WP11-2 checks added, before the workflow fix) | 1 | `release check: 1 failure(s)`; `FAIL the stage step copies the package the MSI build wrote` (22 checks total, 21 passed) | 2026-12-04 |
| 214 | `python tests/release_check.py` (after the stage step copies `$built` and publishes `$msi`) | 0 | `release check: all checks passed (22 checks)` | 2026-12-04 |
| 215 | `python tools/forbidden_terms.py .` (after the F-WP11-1 fix and the doc alignment) | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 216 | `python tools/licence_gate.py .` (after the F-WP11-1 fix and the doc alignment) | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 217 | `git diff --no-index old new` regeneration over the reconstructed WP11 baseline and the working tree, `a/new/` header normalization, then `git apply --check` in a fresh scratch repository | 0 | `APPLY_CHECK_OK`; `%TEMP%\librespatial-wp11.diff`, 7 file diffs, 1039 lines | 2026-12-04 |
| 218 | `python tools/forbidden_terms.py .` (after recording rows 213-217) | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 219 | `python tools/licence_gate.py .` (after recording rows 213-217) | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 220 | `python tools/forbidden_terms.py .` (after marking WP9-WP11 done on the review verdicts) | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 221 | `python tools/licence_gate.py .` (after marking WP9-WP11 done on the review verdicts) | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 222 | `python tools/forbidden_terms.py .` (after correcting the historical file counts in the WP9/WP10 rows) | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 223 | `python tools/licence_gate.py .` (after correcting the historical file counts in the WP9/WP10 rows) | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 224 | owner-requested audit of the WP9-WP11 hand-off: `cmake --build build-apo --config Release --clean-first`; `ctest --test-dir build-apo -C Release`; `tests/installer_check.ps1`; `python tests/release_check.py`; updater and tray `--selftest` (`--no-build`, so the .NET binaries were not rebuilt); both gates | 0 (all) | 0 warning lines; 10/10; 221 checks; 22 checks; 52/52; 55/55; clean 104 files / 104 files, 0 finding(s) - rows 130-223 reproduce. The MSI build and `git apply --check` were not re-run | 2026-12-04 |
| 225 | `gh api repos/<owner>/librespatial` | 0 | the owner created the public repository (empty, default branch `main`, no licence detected); nothing pushed | 2026-12-04 |
| 226 | scratch comparison of the old and new `tools/forbidden_terms.py` over 22 lines that must hit and 12 that must not (product names now stored as SHA-256 digests of normalised 1-3 word phrases) | 1, then 0 | first run `MISSED` one name left out of the digest list (old gate hit it); after adding it `failures: 0 of 34`. Known difference: the old `name\s*[:x]\b` patterns also hit `name:anyword`; the new gate hits only `name x` / `namex` | 2026-12-04 |
| 227 | `python tools/forbidden_terms.py <scratch dir with one planted name>` | 1 | `1 finding(s)` - the hashed gate still fails on a real hit | 2026-12-04 |
| 228 | pre-publication scrub (owner's yes): display model, endpoint GUID and the UAC setting of the owner's machine replaced by placeholders in STATUS, PLATFORM, AUDIT, REVIEW, `.plan-mode/plan.md` and the `live-apo-check` skill; provenance wording neutralised in `.gitignore`, `docs/DATA.md` and REVIEW section 6; then `grep` for the old strings over the files to be committed | 1 | no match left. Ledger rows keep their meaning; only those identifiers changed | 2026-12-04 |
| 229 | `python tools/forbidden_terms.py .` / `python tools/licence_gate.py .` after the scrub | 0 / 0 | `clean (104 file(s) considered)` / `104 files scanned, 0 finding(s)`. No code under `apo/`, `core/`, `app/` or `installer/` changed, so build and ctest were not re-run after row 224 | 2026-12-04 |
| 230 | `git branch -m master main`; `git add -A`; `git commit` (owner's yes; GitHub no-reply identity; `-c safe.directory` per command, global config untouched); then this row and the two status lines, folded in with `git commit --amend` | 0 | 104 files, 16974 insertions; no binary, build output or local-only path staged; the scrubbed identifiers absent from `HEAD` | 2026-12-04 |
| 231 | `git remote add origin https://github.com/<owner>/librespatial.git`; `git push -u origin main` (also with `-c protocol.version=0`); `GIT_TRACE_PACKET=1 git ls-remote origin` | 1 / 1 / 0 | `the receiving end does not support this repository's hash algorithm`: the remote advertises `object-format=sha256`, the local repository is SHA-1. Nothing pushed; the owner recreates the empty repository as SHA-1 | 2026-12-04 |
| 232 | owner recreated the repository; `GIT_TRACE_PACKET=1 git ls-remote origin` | 0 | `object-format=sha1`, empty, public, default branch `main` | 2026-12-04 |
| 233 | `NOTICE` gains the repository URL and the section 4(d) sentence; `README.md` gains a three-line "using LibreSpatial in your own project" note (licence unchanged: Apache-2.0, owner asked for credit on reuse); both gates | 0 / 0 | `clean (104 file(s) considered)` / `104 files scanned, 0 finding(s)` | 2026-12-04 |
| 234 | public-tree leak scan (owner's request): `git grep` over `HEAD` for secret patterns (keys, tokens, private keys, cloud and chat credentials), emails, user names, user paths, SIDs, host names, IPs, MAC addresses, hardware ids, device brands; every GUID checked against this machine's `MMDevices` Render/Capture keys and `Classes\CLSID` | 0 | no secret (only `secrets.GITHUB_TOKEN`), no email, user, path, SID or address; one local endpoint GUID found as sample data in `tests/chain_unit.cpp` and a comment in `apo/include/chain_parse.h`, replaced by a synthetic GUID; `ci.yml` gained `permissions: contents: read`. The first commit keeps the old GUID in history | 2026-12-04 |
| 235 | `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release`; `python tests/release_check.py`; both gates | 0 / 0 / 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 10` (`os_chain_unit` with the synthetic GUID); 22 checks; clean 104 files / 0 finding(s) | 2026-12-04 |
| 236 | `gh run list` / `gh run view 47353502030 --log-failed` | 0 | both CI runs failed in `build-and-test (windows-latest)`, step `Unit checks`: `os_installer_check` 2 failures (`folder acl applies a sid spec to a real folder`, `the product folders are created before any write (review I3)`), each with `Error in TypeData "System.Security.AccessControl.ObjectSecurity": The member ... is already present`; ubuntu, updater and hygiene jobs pass. Not reproduced here (no `pwsh` on this machine); suspected: Windows PowerShell 5.1 started from a `pwsh` step inherits its `PSModulePath`. **Open defect** | 2026-12-04 |
| 237 | README badges (CI, licence, platform, .NET) added; GitHub description and topics set with `gh repo edit`; both gates | 0 / 0 | `clean (104 file(s) considered)` / `104 files scanned, 0 finding(s)` | 2026-12-04 |
| 238 | `gh run view 47353502030 --log` | 0 | the Windows `Unit checks` step runs under `pwsh.EXE` (PowerShell 7); `os_installer_check` starts `powershell` (5.1) from it - cause confirmed for row 236 | 2026-12-04 |
| 239 | red, local stand-in for the runner: a scratch `Microsoft.PowerShell.Security` module (5.1's own cmdlets plus a types file adding `ObjectSecurity.Owner`/`Path`) placed first on `PSModulePath`; `ctest --test-dir build-apo -C Release -R os_installer_check --output-on-failure` | 8 | the same two failures as CI, same `The member ... is already present` message, `installer check: 2 failure(s)` | 2026-12-04 |
| 240 | after `CMakeLists.txt` wraps the test in `cmake -E env --unset=PSModulePath`: `cmake --build build-apo --config Release`; the same ctest with the stand-in path; full `ctest --test-dir build-apo -C Release` | 0 / 0 / 0 | no warning or error lines; `100% tests passed out of 1`; `100% tests passed out of 10` | 2026-12-04 |
| 241 | `gh run watch 47355311135 --exit-status` (CI on 3b96e76) | 0 | `conclusion: success`: build-and-test windows and ubuntu, updater, hygiene all pass - row 236 closed | 2026-12-04 |
| 242 | red: `powershell -NoProfile -ExecutionPolicy Bypass -File tests/installer_check.ps1` with 5 new checks (path filter, empty path, repair call before the action switch, a 5.1 child with a PowerShell 7 style stand-in module as control and repaired) | 1 | `installer check: 5 failure(s)` - `Get-DesktopModulePath`/`Repair-DesktopModulePath` absent | 2026-12-04 |
| 243 | after adding both functions to `installer/Install.ps1` and the call before the action switch | 1 | `1 failure(s)`: `the installer repairs the module path before any action` - a test bug: it matched the first `switch` in the file (inside a function); the check now looks for the top-level `switch ($Action)` and a call outside any function | 2026-12-04 |
| 244 | same command after the test fix | 0 | `installer check: all checks passed (226 checks)` (221 before) | 2026-12-04 |
| 245 | mutation: the `Repair-DesktopModulePath` call removed from `Install.ps1` in place, the check run, the bytes restored (SHA-256 compared) | 1 | `FAIL the installer repairs the module path before any action`, `1 failure(s)`; restored identical: True | 2026-12-04 |
| 246 | `ctest --test-dir build-apo -C Release`; `python tests/release_check.py`; both gates | 0 / 0 / 0 / 0 | `100% tests passed out of 10`; 22 checks; `clean (104 file(s) considered)` / `104 files scanned, 0 finding(s)` | 2026-12-04 |
| 247 | `gh run watch 47355976107 --exit-status` (CI on 5219894) | 0 | `conclusion: success`, all four jobs; the updater job printed `installer check: all checks passed (226 checks)` on the runner | 2026-12-04 |

## The task in progress

**Remediation of the independent review ([`docs/REVIEW-2026-12-04.md`](REVIEW-2026-12-04.md)).**
Read that review first; finding IDs below (A24, I1, U3, ...) are its IDs. First command (the
portable green baseline, always; expect rows 90 and 93):

```
cmake --build build-apo --config Release --clean-first
ctest --test-dir build-apo -C Release
```

Rules for every fix, on top of `AGENTS.md`: **red first** - add the check, run it, record the
failing row, then fix and record the passing row. A test may not stub the thing it is meant to
prove (no mocked `Invoke-Verify` for a Verify bug, no mock that accepts every format for a
format bug). Each package ends with an independent review of its diff before its row is marked
done. Nothing live, nothing committed, without the owner.

**WP9 (APO review fixes) is done offline; the review accepted the code** (rows 95-135; diff at
`%TEMP%\librespatial-wp9.diff`). A24 and A17 were proved by `os_chain_edge` (no session, no
child, and the flags the mock was handed), R46 by `os_hook_guard` (the shipped DLL ignores the
three test hooks, the test build honours them) and A15 by `os_chain_inplace` (the mock refuses
in-place and records whether its buffers alias; a non-in-place child now gets buffers of its
own). The review then asked for one clause in two texts (`build-apo\test-logs` for test builds);
that clause is in `docs/agent-skills/apo-change/SKILL.md` and the D4 bullet; the re-review
passed WP9 on it (verdict: pass, 2026-12-04).

**WP10 is done offline and its review findings are fixed** (rows 136-204; the diff was
regenerated from the real trees and `git apply --check` passes). Every item has its failing row and its passing row: I1, I2, I3,
I4/I8, I5/I6/I7, I9, U1, U2. The independent review then found that the package did not compile:
the endpoint registry search had no type, and `CmpUpdater` held five files with generated GUIDs;
it also found the guard rollback wrote a string and that two packaged inputs were never required.
Those are fixed with executed checks (`tests/installer_check.ps1` is at **221 checks**), and the
MSI now builds and validates (rows 200-201). The packaging checks derive from `Product.wxs` and
`build.ps1`, and the installer behaviour runs against a sandboxed registry. The re-review passed
WP10 with the residual risks it lists (no install round-trip, the owner-read seam, a mocked
service restart).
**WP11 (release and updater) is done offline** (rows 182-193): U3 builds the effect into
`build-apo`, where `build.ps1` reads it; U6 builds the test project once and runs every
self-test with `--no-build` against the stamped output, then asserts that the packaged binaries
carry the tag version and the repository stamp; the tag value reaches PowerShell through `env:`
and is validated before any use; and U5 reads the digest recorded beside a package, verifies it
again while holding the file open without write sharing, and keeps it open until msiexec exits.
U4 (update authenticity) is recorded as open question D9 under "Owner decisions" and is
implemented nowhere. `tests/release_check.py` parses the workflow (22 checks); the updater
self-test is **52/52**, the tray **55/55**, `tests/installer_check.ps1` **221 checks**, ctest
10/10, and both gates are clean over 104 files. The re-review found one staging defect: the
stage step looked for the tag-named MSI while `build.ps1` writes the encoded name, so every
tagged release would have failed there; the step now copies the built name and publishes it
under the tag name, with three new release checks (rows 213-219). The final verdict is pass; the
diff is at `%TEMP%\librespatial-wp11.diff`.

The remaining steps, in order:

**All three packages passed their independent review on 2026-12-04**: WP9 pass (code and the
three documentation clauses), WP10 pass (with its residual risks), WP11 pass after F-WP11-1,
F-WP11-2 and F-DOC-1 were fixed and re-checked (rows 213-219). Their rows are marked done.

1. **WP7 step 1 - live** (owner's go-ahead per session; `live-apo-check` skill), with
   `Install.ps1` called directly, never the MSI. Unchanged from before, see the old item below.
2. **WP7 step 2** after that review: the MSI round trip, live.

The old WP7 items, kept for step 2 and 5:

1. **WP7 - live step 1 again**, through the `live-apo-check` skill and the ordered observations
   at the end of audit section 3. Expected in the log, in order: `DllGetClassObject`,
   `CreateInstance`, each `QueryInterface`, `Initialize size=...`, `child resolve ...`,
   `child create ok`, `child lock ok`, then a processed-block count on `UnlockForProcess`.
   If the primary log is absent, look in `%SystemRoot%\Temp` then `%TEMP%`: the fallback line
   carries `primary=... err=<code>`. The chain is proven only when the engine's own host wrote
   those lines during a stream to the slot that holds the effect.
2. **Upgrade and uninstall round trip** (live, same go-ahead): install 0.2.1 with
   `TARGET_ENDPOINT` set, then install a 0.2.2 build over it; the re-point must load
   `LibreSpatialApo-0.2.2.dll` while the slot keeps our CLSID. Then uninstall and prove
   `HKLM\SOFTWARE\LibreSpatial` is gone and the restored `FxProperties` is byte-identical to a
   `reg export` taken first.
3. **Audit pack** - delivered 2026-12-04: `docs/BUILD-REPORT-2026-12-04.md`, this ledger, the
   MSI at `build-msi\LibreSpatial-0.2.1-x64.msi` and `.github/workflows/release.yml`.

Nothing else is open. The release workflow has never executed (no remote, no tag); every step
in it was syntax-checked with `[Parser]::ParseFile` only, and the tag-to-version rule was
checked by hand against three tags.

## Owner decisions (WP0, 2026-12-04)

Answered by the owner in the session of 2026-12-04; audit IDs refer to
[`docs/AUDIT-2026-12-04.md`](AUDIT-2026-12-04.md). WP1 turns these into the contract documents.

| # | Question | Decision | Consequence for the plan |
| --- | --- | --- | --- |
| D1 | WiX tooling (R13/R14) | Pin one WiX version in a **repo-local dotnet tool manifest**, used on this machine and in CI. The no-package rule covers runtime/product dependencies; pinned **build-time tools** are allowed. | WP5 first researches the current supported WiX major and its licence terms (dated sources), then pins it. Every tool pin is listed in `LICENSING.md`. |
| D2 | Tray runtime (R20) | **Framework-dependent** `net10.0-windows`. The MSI checks for the .NET 10 Desktop Runtime and refuses with a clear message and link when it is missing. | `INSTALL.md` "Runtime: none" is wrong and gets corrected in WP1. |
| D3 | Repository (R34) | A **new public GitHub repository** under the owner's account, default branch **`main`**, named **`LibreSpatial`** (see D8). | Nothing is created, committed or pushed until the owner says so. Name history: the first choice, `OpenSpatial`, was free on the owner's account (`gh api repos/<owner>/OpenSpatial` → 404), but an active, unrelated macOS headphone spatial-audio project and an older motion-sensor SDK organisation already use that name (ledger row 46), so the owner chose `LibreSpatial` (row 47, D8). The local branch `master` must become `main` before the first commit; CI triggers stay on `main`. |
| D4 | Update proof (R35) | A **separate throwaway proof repository**; the feed's repository is set at build time, not hard-coded. | WP3: replace `ReleaseFeed.DefaultRepository`'s placeholder with a build-time value; the proven binary differs from the shipped one only by that value. |
| D5 | Consent (R18) | The **MSI** shows the consent checkbox in full UI; silent installs require `ACCEPT_UNSIGNED=1`. Consent is recorded in HKLM; the updater passes the property only when that record exists. Decline → 1602; a refused UAC prompt → 1223, not 1602. | WP3 changes `Installer.cs` exit mapping; WP5 owns the dialog and passes `-AllowUnsigned`; Apply (WP2) writes the record (`INSTALL.md`, consent section). |
| D6 | Targets (R7) | **Only the default output device at install time, one slot**, chosen by the `INSTALL.md` ladder (EFX → MFX → SFX → LFX, first non-empty). All-or-nothing: any failure rolls back fully. More devices can be added later from the tray. | WP2 implements the ladder and full rollback. Note: on the test display the ladder picks **MFX** (EFX is empty), not the SFX used in the live runs so far. |
| D7 | Backups on uninstall (R10) | **Delete everything**: restore, verify, then remove `%ProgramData%\LibreSpatial` including backups. A reinstall takes a fresh backup. | Byte-identical uninstall stands as the goal. Design consequence of R9 (not an owner choice): backups live in a folder writable only by administrators and SYSTEM; only `config.json` is user-writable. |
| D8 | Product name | **LibreSpatial** (was OpenSpatial). Checked 2026-12-04: free on the owner's GitHub account (404), no GitHub repository of that name, no product of that name on the web (not a trademark search - unconfirmed). | Renamed everywhere live: code namespace `librespatial`, `LibreSpatialApo.dll`, `app/LibreSpatial.Updater*`, `%ProgramData%\LibreSpatial`, `HKLM\SOFTWARE\LibreSpatial`, env vars `LIBRESPATIAL_*`, all docs and skills. Unchanged on purpose: the APO CLSID `{7F3C1A52-…}`, the internal `os` prefix (`os_*` tests, `core/include/os`, `.oshr`), the CLI name `osupdate`. Dated records keep the old name: ledger rows 1-45, `docs/AUDIT-2026-12-04.md`, the history in `.plan-mode/plan.md`. |
| D9 (open) | Update authenticity (review U4) | **Open.** `SHA256SUMS.txt` proves only that the package matches the file the same release published; the MSI and the updater are unsigned, so a party able to replace both the package and the digest passes every check. The owner decides between signing the MSI and the updater, publishing a detached signature verified against a pinned key, or accepting the risk explicitly. | Nothing is implemented for U4. The release keeps publishing `SHA256SUMS.txt`; WP7 step 2 must not present the hand-off as authenticity. |

## Work packages

Claim a row before starting (agent label + date). Only the holder of `LIVE` runs elevated
commands, writes HKLM or restarts `audiosrv`. Scope, dependencies and acceptance commands for
each package are in audit section 5.

| WP | Scope | Claimed by | State |
| --- | --- | --- | --- |
| WP0 | owner decisions | owner | **done 2026-12-04** (D1-D8; repository name settled by D8) |
| WP1 | contracts, docs only | agent A, 2026-12-04 | **done 2026-12-04** (rows 54-57; round-2 fixes not re-reviewed) |
| WP2 | `installer/Install.ps1`, `tests/installer_check.ps1` | captain + executor, 2026-12-04 | **done offline 2026-12-04** (rows 80-81; live round trip is WP7) |
| WP3 | `app/LibreSpatial.Updater*` | captain + executor, 2026-12-04 | **done offline 2026-12-04** (rows 77-78, 84) |
| WP4 | `app/LibreSpatial.Tray/` | captain + executor, 2026-12-04 | **done offline 2026-12-04** (row 79; no live run) |
| WP5 | `installer/wix/`, tool manifest | agent, 2026-12-04 | **done offline 2026-12-04** (rows 82-83; package built, never installed) |
| WP6 | `.github/workflows/release.yml`, version source | captain, 2026-12-04 | **authored 2026-12-04**, never executed (no remote, no tag) |
| WP7 | `docs/STATUS.md` owner, all live proofs | - | **next**; needs the owner's go-ahead |
| WP8 | `apo/`, C++ tests | captain, 2026-12-04 | **done offline 2026-12-04** (rows 58-63, 76); live proof is WP7 |
| WP9 | APO review fixes: A24, A17, R46, A15 (`apo/`, `tests/`, `CMakeLists.txt`) | governance-lead, 2026-12-04 | **done offline 2026-12-04** - A24, A17, R46, A15 fixed test-first (rows 95-135); D-WP9-1 (the smoke test wrote the live log after R46 removed the hook) fixed with `tests/live_log_check.py` + a `ProgramData` override (rows 153-161); clean rebuild 0 warnings, ctest 10/10, gates clean (101 files at close); **acceptance review: pass** |
| WP10 | installer + MSI criticals: I1-I9, U1, U2 (`installer/`, `tests/installer_check.ps1`) | governance-lead, 2026-12-04 | **done offline 2026-12-04** - I1-I9, U1, U2 fixed test-first (rows 136-177); review found two MSI build blockers, a guard rollback defect and two unrequired build inputs, all fixed with executed checks (rows 194-201); installer check **221 checks**, gates clean (104 files at the re-check), MSI **217088 bytes**, `wix msi validate` exit 0; **acceptance review: pass** |
| WP11 | release + updater: U3, U5, U6, tag injection (`.github/workflows/`, `app/`, `tools/sbom.py`) | governance-lead, 2026-12-04 | **done offline 2026-12-04** - U3, U5, U6 and the tag injection fixed test-first (rows 182-193): `tests/release_check.py` 22 checks, updater self-test **52/52**, tray **55/55**, installer **221 checks**, ctest 10/10, gates clean 104 files; U4 is open owner question D9; F-WP11-1 (the stage step looked for the tag name while `build.ps1` writes the encoded name) fixed test-first (rows 213-219); **acceptance review: pass** |
| WP12 | M2 binaural engine in `core/`, offline: layout detect from mask/count, 2.0 -> virtual 7.1 upmix, partitioned overlap-save binaural renderer, true-peak limiter, one processing chain with a bit-exact bypass (`core/`, `tests/` new C++ tests, `CMakeLists.txt` append, `tools/hrtf-convert.py`) | captain + executor, 2026-12-04 | **in progress 2026-12-04** - test-first plan approved; baseline proof is row 240 |
| LIVE | the machine (elevation, registry, `audiosrv`) | - | free; machine at baseline (row 37) |

### Defects fixed in the 2026-12-04 plan review (all offline-verified, none yet live)

- **D1** `-EndpointGuid` only matched the bare `{guid}`; the `{0.0.0.00000000}.{guid}` device-id
  form now matches too (`Select-Targets`).
- **D2** `Open-WriteKey` passed `:\SOFTWARE\…` to `OpenSubKey` for `HKLM:\` paths (the
  computed `$sub` was never used), so every `FxProperties` write would have thrown.
- **D3** `APOProcess` returned early on blocks over 128 frames without calling the child. The
  engine's period is ~480 frames, so the displaced effect would have locked but never run. Big
  blocks now skip only the local stage; `os_chain_host` checks a 480-frame block.
- **D4** Self-tests logged `child lock ok` into the live `apo.log`, which could fake a live pass.
  ctest now redirects `ProgramData` to `build-apo\test-programdata` for every test that loads
  the shipped DLL (`LIBRESPATIAL_LOG_DIR` only works in a test build, and then logs to
  `build-apo\test-logs`), and `tests/live_log_check.py` proves the live file is left unchanged.
- Installer also: refuses Apply when **any** slot already holds our CLSID; records the previous
  `DisableProtectedAudioDG` in `HKLM\SOFTWARE\LibreSpatial` and restores it on every Restore;
  removes the mode set on Restore if it was absent before; falls back to parsing the `.reg`
  export when the JSON backup is empty (as `docs/INSTALL.md` already claimed);
  removes `HKLM\SOFTWARE\LibreSpatial` when empty.

## Open defects and known risks

- **Fixed 2026-12-04: Windows PowerShell 5.1 started from PowerShell 7 inherited its
  `PSModulePath`** and failed on the first `Get-Acl`/`Set-Acl` (rows 236-246). The ctest
  entry unsets it; `installer/Install.ps1` drops the PowerShell 7 entries itself
  (`Repair-DesktopModulePath`, before the action switch). Proven offline with a stand-in
  module, not with a real PowerShell 7 window: this machine has none.

- **Independent review 2026-12-04: [`docs/REVIEW-2026-12-04.md`](REVIEW-2026-12-04.md).**
  Offline evidence reproduces, but 7 critical items (MSI Apply throws under strict mode, 32-bit
  custom actions, user-to-SYSTEM via `%ProgramData%\LibreSpatial`, rollback leaves the signature
  check off, MSI ships no updater, no `TARGET_ENDPOINT` on self-update, `release.yml` builds to the
  wrong folder). No MSI install (WP7 step 2) until they are fixed; fix APO A24/A17 before WP7 step 1.

- **Nothing that WP8, WP2 and WP5 changed has been exercised by the audio engine or by Windows
  Installer.** The EXTENSIBLE acceptance, the activation logging, the child created inside
  `Initialize`, the marker interfaces and the re-point custom action are covered by
  `os_apo_smoke`, `os_chain_unit`, `os_chain_host`, the installer checks and `wix msi validate`,
  but the engine has not loaded this DLL and no package has been installed. WP7 is what turns
  that into evidence.
- **The re-point path is untested end to end.** The MSI row and the wrapper are wired
  (`RepointApo` 4105, `RollbackRepoint` 4104, `RunAction.ps1` forwards `-DllPath`), and the
  verb's gate behaviour is proven (exit 1223 without elevation), but no upgrade has run.
- **`TARGET_ENDPOINT` is mandatory only on a first install**, because a deferred SYSTEM action
  cannot see the user's default endpoint. The tray passes it. On an upgrade Apply has recorded
  the device id (`EndpointGuid`) and the package reads it back through a registry search, so a
  self-update needs no property (review U2); a direct `Install.ps1 -Action Repoint` still needs
  `-EndpointGuid` or `TARGET_ENDPOINT`.
- `PurgeData` (3480) deletes `%ProgramData%\LibreSpatial` before `RemoveFiles`, which is safe
  only because ProgramData is not MSI-managed; keep that in mind if files ever move there.
- `APOProcess` still `memmove`s and runs an identity local stage; the DSP arrives with M2.
- `kChildBufferFrames` is a fixed 2048-frame cap: a block larger than that skips the child with no
  flag and no log line (WP9 review residual risk 3). The engine's period is ~480 frames, so no
  current path reaches the cap; decide in M2 whether the cap becomes a reallocation at lock.
- `-Action Restore` leaves `%ProgramData%\LibreSpatial\config\config.json` in place on
  purpose (tray settings); the MSI is what removes the directory.
- One local commit on `main`, not pushed (row 230). Before any push or later commit, run both
  gates again.
- The live steps need this machine: elevation, and an active endpoint whose slot already holds
  an effect (`{<test-endpoint>}` = the test display). Build, gates, MSI and the release workflow are
  portable.

## Environment quirks that cost time last time

- `pwsh` is not installed; use `powershell` (5.1) for every `.ps1`.
- Elevated runners start with `Start-Process powershell -Verb RunAs -Wait -ArgumentList …`;
  whether a UAC dialog appears depends on the machine's UAC settings.
- `FxProperties` denies `Set-ItemProperty`, `reg add` and `reg import` (they ask for
  `KEY_WRITE`/`KEY_ALL_ACCESS` and the key is protected). The working call is
  `[Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($sub, [Microsoft.Win32.RegistryKeyPermissionCheck]::ReadWriteSubTree, [System.Security.AccessControl.RegistryRights]::SetValue)`.
- `HKLM\SYSTEM\CurrentControlSet\Control\MMDevices\…` is a different key: writing there looks
  successful and changes nothing.
- `RegistryKey.PSPath` is a provider path; provider cmdlets need `HKLM:\…`. Mixing them makes
  every read return `$null` instead of failing.
- Starting `regsvr32` with the call operator breaks `$LASTEXITCODE` under strict mode; use
  `Start-Process -PassThru -Wait` and read `.ExitCode`.
- In the Bash tool, a quoted heredoc still collapsed `\\` to `\` in a generated `.ps1`, which
  produced a false regex repro. Write PowerShell test scripts with a file-writing tool instead.
- The self-tests read the real `%ProgramData%\LibreSpatial\config.json` (watcher) but log to
  `build-apo\test-logs\apo.log`; filter the live log by `audiodg.exe`'s PID anyway.
- `git` refuses every command here with "dubious ownership" (the folder's owner SID differs
  from the current user). Do not change global git config without the owner; read files directly.
- The engine loads the effect only while a stream plays **to that endpoint**; three endpoints are
  active and the default is not the test display, so always pass `--endpoint` to `os_loopback.exe` and run
  `tasklist /m` elevated during the stream (rows 31-33).
- Elevated runner output: write it with `[IO.File]::WriteAllLines`; mixing `*>` with
  `Out-File -Encoding utf8` garbled the exit-code line (row 30).
- `ctest … | tail` reports `tail`'s exit status, so a failing suite can look like exit 0. Run
  ctest unpiped when the row must carry a real exit code (rows 59-61).
- The mock child writes its `process` marker only on its first `APOProcess` call, and
  `os_chain_host` counts marker lines across runs: delete the marker file first and expect one
  `process` line however many blocks are processed.
- After the rename (D8) the APO and installer use `%ProgramData%\LibreSpatial` and
  `HKLM\SOFTWARE\LibreSpatial`. The orphan `%ProgramData%\OpenSpatial` from rows 30-37 was
  removed with the owner's yes (row 53); neither folder exists on this machine now.
- A general-purpose .NET assembly inspector is installed as a global dotnet tool. The clean-room
  rule (`LICENSING.md`) forbids using it, or anything like it, on other products for this project.
- The loopback harness plays a real tone on real speakers. It runs at about −54 dBFS on
  purpose; keep it there.

## Doc-update protocol (do this before you stop)

1. **Snapshot** — one paragraph, rewritten to describe the state you left behind.
2. **Ledger** — append one row per command you actually ran, with its exit code and the number
   it printed. Never fill a row from memory.
3. **Task** — move what you finished out of "task in progress"; put the next concrete step at
   the top of it, with the command.
4. `.plan-mode/plan.md` — design record; add a dated section when a decision or a discovered
   constraint changes the plan.
5. Run both gates (`python tools/forbidden_terms.py .`, `python tools/licence_gate.py .`) after
   any doc or code edit and record them as fresh rows.

If you cannot finish a step, say which command failed and paste its output. An unverified claim
is worse than a red check.

- PowerShell 5.1: an unbound value-type parameter is `$null`, not its default, so a guard such
  as `if ($When -eq [datetime]::MinValue)` never fires; test `$null` first (`Save-Backup` did
  not, and threw on every backup until WP2 fixed it).
- `FileSystemAccessRule` built from a SID string throws `IdentityNotMappedException`
  ('Some or all identity references could not be translated.'); wrap each SID in
  `New-Object System.Security.Principal.SecurityIdentifier(...)` first.
- `docs/INSTALL.md` is LF after the WP2 rewrite; multi-line `oldText` must match the file's own
  line endings (CRLF files need `\r\n`), and a table separator line is never unique enough.
- `dotnet build` is incremental: a changed `-p:` property can leave the previous output in
  place, so prove behaviour (run the CLI/selftest) rather than trusting the build output.
- A release build carries the repository stamp, so any check that asserts 'no stamp' fails
  there; `ReleaseFeed` takes a repository provider for exactly that case (row 84).
