# Status — what is true right now

> Single source of truth for anyone picking this repo up. Every number below was produced by
> the command next to it on the date in the last column. If you change behaviour, **append** a
> row; do not edit history, and do not add a row you did not run.

Last updated: 2026-12-04.

## Snapshot

**2026-12-04, second agent (WP13): the M2 chain runs inside the APO, offline, behind the bypass switch.** `LockForProcess` prepares `ProcessingChain` for the negotiated rate, channel count and mask, and a re-blocking FIFO turns the engine's varying period (about 480 frames, `u32ValidFrameCount`) into the chain's fixed 128 frames; `APOProcess` allocates nothing, the contract's `bypass` default (`false`, the current behaviour) still decides whether the stage runs, and a refused channel count (4, 6) or any prepare failure keeps the previous stage, reports only the child's latency and writes one non-RT log line. With no readable `.oshr` the chain runs on a C++ procedural set at the stream's rate that matches `tools/hrtf-convert.py --emit` tap for tap at 48 kHz. **ctest is now 23/23**, the clean rebuild has 0 warnings, the 12 affected tests ran 2400 times with 0 failures and once under the address sanitizer with 0 reports, and both gates are clean over **125 files** (rows 330-349). The added latency is **192 frames (4.0 ms at 48 kHz)** - 128 for the adapter plus the limiter's 64-frame look-ahead - above the frozen 128-frame budget, which is **owner decision D10**, not a choice this pass made. Nothing is committed, no live step was taken, and nothing has been heard through the engine yet; an independent review of the diff is the next action. **Review (rows 350-358):** the other agent reproduced the baseline and accepted WP13 after two fixes: the stage latency now follows the rate (it was a fixed 40000 hns at every rate) and the `stage active` log line names the HRIR set; ctest 23/23, 14 APO tests 50 times each with 0 failures. D10 is settled at 192 frames (row 359). Open: the author's re-read of the fix diff, and four smaller items under "Open defects".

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

**2026-12-04, second agent: the WP12 re-review is closed.** The nine review items R1-R9 all have a
red row and a green row (rows 295-315): the LFE is a linear map of the centre pair at unity gain, the
KEMAR path is binaural again (mirror in the converter, one joint onset over the pair), the limiter
ramps its gain instead of stepping (largest per-sample gain change 0.026495 -> 0.000776 on a 0 dBFS
burst), the SOFA azimuth sign is confirmed against the published standard, and a mono endpoint gets
the mean of the two ears. ctest **15/15**, clean rebuild 0 warnings, both gates clean over **118
files**. Nothing is committed and no live step was taken; independent acceptance of this second diff
is outstanding, and WP7 step 1 (live) is the next step in "The task in progress".

**2026-12-04, acceptance audit of that diff: one defect found and fixed (rows 317-324).** The
baseline did not reproduce: ctest failed `os_m2_chain` once, and 65 of 200 plain runs of it failed
(some with a segmentation fault, some with `R9 ... measured 1.582838`). The address sanitizer put
it in the test fixture, not the engine: `build_set()` in `tests/m2_chain.cpp` wrote its 1 ms
reflection at tap 78 of a 64-tap ear, so the left ear's reflection landed in the right ear's tap 14
and the right ear's wrote 56 bytes past the end of the heap buffer. Every earlier `m2_chain` pass
(rows 297, 307-312) was a lucky run on a corrupted heap and an asymmetric fixture. The fixture now
has 128 taps and a `static_assert` that the reflection fits in one ear; no threshold moved. After
it: 200/200 runs pass, the five M2 tests run clean under the address sanitizer (157 checks), ctest
**15/15**, 0 warnings, both gates clean. One recorded value changed with the fixture: the mono
render peak is 0.187500 (row 311 said 0.266885). R1-R9 themselves are accepted.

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

Everything above is offline evidence on this machine: ctest **15/15** (WP12 added `os_m2_layout`,
`os_m2_upmix`, `os_m2_binaural`, `os_m2_limiter` and `os_m2_chain`, 153 checks after the review), updater 52/52,
tray 55/55, installer 221 checks, both gates clean over **118** files, and an MSI of 217088 bytes
with a clean
`wix msi validate` (rows 76-85, rebuilt in rows 200-201). **Nothing has run inside `audiodg` since WP8**: the child chain,
the activation log lines, the upgrade re-point and the whole release workflow are unit-,
table- and parser-level evidence only.

**The M2 binaural engine exists offline** (WP12, rows 248-275): layout detection from the WAVE
channel mask with a count fallback, 2.0/mono -> virtual 7.1 upmix (mid/side centre, all-pass plus
15/17 ms delay decorrelation on the surrounds), 7.1 -> 2 ears through partitioned overlap-save
convolution on the existing `ConvolverMatrix` (128-frame partitions, each direction's onset lag
aligned out of the HRIR), a 64-frame look-ahead limiter with a 4x oversampled true-peak ceiling at
-0.3 dBTP, and one `ProcessingChain` with a bit-exact bypass. Its 147 checks hold fixed numbers
(64-frame latency, 0.966051 ceiling, zero allocations in `process()` counted by an overridden
`operator new`); `tools/hrtf-convert.py --emit --layout 7.1` writes the procedural set they use.
No HRTF data is committed and the APO does not call the chain yet - `apo/` was outside this
package - so M2 is offline evidence only. **The review (2026-12-04, rows 284-292) found and fixed
five defects test-first**: a set without a position below the head was refused, native 7.1 LFE
was dropped (it now goes to both ears through the centre pair), the common onset lag mixed two
thresholds, leaving bypass replayed stale delay lines, and SOFA azimuths were not converted to the
container's + is right. ctest 15/15, 153 M2 checks, gates clean over 118 files. R6-R9 (KEMAR sets
render diotic, limiter gain steps, the SOFA convention's source, mono output) are open, and the
fixes await the original author's re-review.

`main` holds 6 commits and matches `origin/main` (row 292); WP12 and its review fixes are
uncommitted working-tree changes.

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
| 248 | `cmake --build build-apo --config Release --clean-first` | 0 | baseline: 0 warning lines in 65 output lines, `os_tests.exe` and `os_loopback.exe` rebuilt | 2026-12-04 |
| 249 | `ctest --test-dir build-apo -C Release` | 0 | `100% tests passed, 0 tests failed out of 10` - `Total Test time (real) = 5.77 sec` | 2026-12-04 |
| 250 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (104 file(s) considered)` | 2026-12-04 |
| 251 | `python tools/licence_gate.py .` | 0 | `licence gate: 104 files scanned, 0 finding(s)` | 2026-12-04 |
| 252 | red: `cmake --build build-apo --config Release` and `ctest --test-dir build-apo -C Release -R os_m2_layout --output-on-failure` with the mask-blind first cut of `detect_layout` | 0 / 8 | build 3 x `warning C4100: 'channel_mask': unreferenced parameter` (stub); `0% tests passed, 1 tests failed out of 1` - `FAIL 7.1 mask, 8 channels measured 0.000000 limit 1.000000`, `FAIL mask 0x63F -> 7.1 measured 0.000000 limit 8.000000` | 2026-12-04 |
| 253 | after `layout_from_mask`/`detect_layout` in `core/include/os/layout.h`: same build; `ctest ... -R os_m2_layout`; `build-apo/Release/os_m2_layout.exe` | 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 1`; `== m2_layout: 49 checks, 0 failed ==` | 2026-12-04 |
| 254 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (106 file(s) considered)` | 2026-12-04 |
| 255 | `python tools/licence_gate.py .` | 0 | `licence gate: 106 files scanned, 0 finding(s)` | 2026-12-04 |
| 256 | red: `cmake --build build-apo --config Release` with a copy-only first cut of the upmixer (L/R passthrough, virtual channels zeroed); `ctest --test-dir build-apo -C Release -R os_m2_upmix --output-on-failure` after correcting four checks that had passed a float as their boolean condition (always true) | 0 / 8 | build 0 warning lines; `0% tests passed, 1 tests failed out of 1`; `== m2_upmix: 20 checks, 8 failed ==`, incl. `FAIL FC is the mid signal 0.5*(L+R) measured 0.000000 limit 0.500000`, `FAIL SL first sample (720-sample delay) measured 2048.000000 limit 720.000000`, `FAIL BL side-path energy of an L impulse measured 0.000000 limit 0.250000` | 2026-12-04 |
| 257 | after `core/src/upmix.cpp` (15 ms / 17 ms delay rings, first-order all-pass pair at +/-0.6, back pair at -3 dB): the same build; `ctest ... -R os_m2_upmix`; `build-apo/Release/os_m2_upmix.exe` | 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 1`; `== m2_upmix: 20 checks, 0 failed ==`. Two expectations had to be corrected in the test, both of them test bugs: SL/SR carry the side signal itself (the -3 dB belongs to the back pair only) and the mono check had used a float sum as its condition | 2026-12-04 |
| 258 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (109 file(s) considered)` | 2026-12-04 |
| 259 | `python tools/licence_gate.py .` | 0 | `licence gate: 109 files scanned, 0 finding(s)` | 2026-12-04 |
| 260 | red: `cmake --build build-apo --config Release` with a renderer that maps each direction to its measurement but copies the HRIRs unaligned; `build-apo/Release/os_m2_binaural.exe` | 0 / 1 | build 0 warning lines; `== m2_binaural: 28 checks, 14 failed ==` - the measurement lag is still in both ears: `FAIL FL -30 deg left onset measured 30.000000 limit 0.000000`, `FAIL FL -30 deg left onset measured 40.000000 limit 10.000000`, `FAIL SL -90 deg left onset measured 50.000000 limit 20.000000` | 2026-12-04 |
| 261 | after per-direction `align_onset` in `core/src/binaural.cpp` (common lag = earlier ear, both ears shifted, ITD kept): the same build; `ctest --test-dir build-apo -C Release -R os_m2_binaural`; the test binary | 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 1`; `== m2_binaural: 28 checks, 0 failed ==`, incl. `PASS interaural level symmetry (dB) measured 0.000000 limit 0.500000` and `PASS interaural time symmetry (samples) measured 0.000000 limit 1.000000`. The test labels had to be corrected (both ears printed the same name) - a reporting bug, not a DSP one | 2026-12-04 |
| 262 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (112 file(s) considered)` | 2026-12-04 |
| 263 | `python tools/licence_gate.py .` | 0 | `licence gate: 112 files scanned, 0 finding(s)` | 2026-12-04 |
| 264 | red: `cmake --build build-apo --config Release` with a first-cut limiter that had no look-ahead and took the gain from the sample peak (`core/src/limiter.cpp`: `lookahead_ = 0`); `build-apo/Release/os_m2_limiter.exe` | 0 / 1 | build 0 warning lines; `== m2_limiter: 16 checks, 7 failed ==` - the look-ahead and the true-peak ceiling were absent: `FAIL look-ahead is 64 frames measured 0.000000 limit 64.000000`, `FAIL the impulse leaves at frame 64 measured 0.000000 limit 64.000000`, `FAIL true peak of the limited sine measured 1.356261 limit 0.966051`. Two of the seven were defects in the new test, found in the same step and fixed before the green run: the reference sine carried a float pi in a double phase (`measured 1.432240 limit 1.414214`) and the release run was 16384 frames = 341 ms, 1.7 time constants of the 200 ms release (`measured -1.304203 limit 0.000000`) | 2026-12-04 |
| 265 | after the 4-phase Hann-windowed sinc detector, the 64-frame sliding minimum and the 200 ms release in `core/src/limiter.cpp`: `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release -R os_m2_limiter`; `build-apo/Release/os_m2_limiter.exe` | 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 1`; `== m2_limiter: 16 checks, 0 failed ==`, incl. `PASS look-ahead is 64 frames measured 64.000000 limit 64.000000`, `PASS the impulse leaves at frame 64 measured 64.000000 limit 64.000000`, `PASS true peak of the limited sine measured 0.965916 limit 0.966051`, `PASS true peak of a 1 kHz sine measured 0.966051 limit 0.966051`, `PASS gain returns to unity after a burst (200 ms release) measured -0.007450 limit 0.000000` | 2026-12-04 |
| 266 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (115 file(s) considered)` | 2026-12-04 |
| 267 | `python tools/licence_gate.py .` | 0 | `licence gate: 115 files scanned, 0 finding(s)` | 2026-12-04 |
| 268 | red: `cmake --build build-apo --config Release` with a first-cut chain (`core/src/chain.cpp`) that rendered even when bypass was set, allocated a `std::vector` per `process()` call and never ran the limiter; `build-apo/Release/os_m2_chain.exe` | 0 / 1 | build 0 warning lines (after two compile errors of my own in the new files: the upmixer's output pointer type and a JSON literal); `== m2_chain: 34 checks, 6 failed ==` - `FAIL latency is the 64-frame look-ahead measured 0.000000 limit 64.000000`, `FAIL process allocates nothing (stereo) measured 32.000000 limit 0.000000`, `FAIL process allocates nothing (7.1) measured 32.000000 limit 0.000000`, `FAIL bypass is a bit-exact copy measured 4096.000000 limit 0.000000`, `FAIL bypass allocates nothing measured 16.000000 limit 0.000000`, `FAIL true peak stays at or under -0.3 dBTP measured 1.308767 limit 0.966051` | 2026-12-04 |
| 269 | after the bypass copy, the limiter stage and `latency_frames()` in `core/src/chain.cpp` (no allocation left in `process()`): `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release -R os_m2_chain`; `build-apo/Release/os_m2_chain.exe` | 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 1`; `== m2_chain: 34 checks, 0 failed ==`, incl. `PASS latency is the 64-frame look-ahead measured 64.000000 limit 64.000000`, `PASS process allocates nothing (stereo) measured 0.000000 limit 0.000000`, `PASS bypass is a bit-exact copy measured 0.000000 limit 0.000000`, `PASS true peak stays at or under -0.3 dBTP measured 0.964236 limit 0.966051`, `PASS channels 2 to 7 are zeroed, the count never changes measured 0.000000 limit 0.000000`, `PASS the working set does not grow while processing measured 77568.000000 limit 77568.000000` | 2026-12-04 |
| 270 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (118 file(s) considered)` | 2026-12-04 |
| 271 | `python tools/licence_gate.py .` | 0 | `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |
| 272 | red: `python tools/hrtf-convert.py --emit build-apo/wp12-red.oshr --layout 7.1` before the flag existed | 2 | `hrtf-convert.py: error: argument mode: invalid choice: '7.1' (choose from 'kemar', 'sofa')` - the 7.1 emitter did not exist | 2026-12-04 |
| 273 | after the procedural emitter and the new selftest gates in `tools/hrtf-convert.py`: `python tools/hrtf-convert.py --selftest`; `--emit build-apo/wp12-71.oshr --layout 7.1`; `--verify build-apo/wp12-71.oshr`; `build-apo/Release/os_tests.exe build-apo/wp12-71.oshr` | 0 / 0 / 0 / 0 | `== selftest passed ==` (14 gates), incl. `PASS woodworth: 90 deg is 31 samples 31`, `PASS woodworth: 30 deg is 13 samples 13`, `PASS emit 7.1: the ITD is in the file 31`, `PASS emit 7.1: align_onset keeps the ITD 31`; `wrote build-apo/wp12-71.oshr: 7 positions at 48000 Hz`; `rate=48000 ir_len=128 positions=7`; `PASS interop: python-written .oshr readable by C++`, `== 1 checks, 0 failed ==`. One gate in the first selftest run failed because `align_onset` returns a new list and the gate ignored the return value; fixed before this run | 2026-12-04 |
| 274 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (118 file(s) considered)` | 2026-12-04 |
| 275 | `python tools/licence_gate.py .` | 0 | `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |
| 276 | `cmake --build build-apo --config Release --clean-first`, full output to `build-apo/wp12-build.log` | 0 | `build_exit=0`; **0 warning lines** in 83 log lines; every target rebuilt, including the five `os_m2_*` executables and `os_tests` | 2026-12-04 |
| 277 | `ctest --test-dir build-apo -C Release` | 0 | `100% tests passed out of 15`, `Total Test time (real) =   7.03 sec`; the ten previous tests plus `os_m2_upmix`, `os_m2_layout`, `os_m2_binaural`, `os_m2_limiter`, `os_m2_chain` | 2026-12-04 |
| 278 | `python tools/forbidden_terms.py .` | 0 | `forbidden-terms: clean (118 file(s) considered)` | 2026-12-04 |
| 279 | `python tools/licence_gate.py .` | 0 | `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |
| 280 | `python tools/forbidden_terms.py .` (after the WP12 doc update: Snapshot, work-package row, task in progress, open defects, quirks, `.plan-mode/plan.md`) | 0 | `forbidden-terms: clean (118 file(s) considered)` | 2026-12-04 |
| 281 | `python tools/licence_gate.py .` (same tree) | 0 | `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |
| 282 | `python tools/forbidden_terms.py .` (the closing pair for WP12; only this table's text changed after it) | 0 | `forbidden-terms: clean (118 file(s) considered)` | 2026-12-04 |
| 283 | `python tools/licence_gate.py .` (same tree) | 0 | `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |
| 284 | review baseline: `cmake --build build-apo --config Release --clean-first`; `ctest --test-dir build-apo -C Release` (the build picked up the reviewer's new red checks R1-R4, written while it ran, so this is the red run, not a pristine baseline) | 0 / 8 | 0 warning lines; `87% tests passed, 2 tests failed out of 15`: `os_m2_binaural`, `os_m2_chain`; the 13 other tests pass | 2026-12-04 |
| 285 | red: `build-apo/Release/os_m2_binaural.exe`; `build-apo/Release/os_m2_chain.exe` | 1 / 1 | `== m2_binaural: 32 checks, 4 failed ==`: `FAIL R1 a set without a (0,-90) position prepares` (`no measurement within 45 deg`), `FAIL R2 LFE reaches the left ear measured 0.000000 limit 0.500000` (and right), `FAIL R3 FL lag uses one threshold for both ears measured 10.000000 limit 30.000000`; `== m2_chain: 36 checks, 1 failed ==`: `FAIL R4 silence after leaving bypass is exact silence measured 0.717080 limit 0.000000` | 2026-12-04 |
| 286 | red: `python tools/hrtf-convert.py --selftest` with gate R5 (SOFA azimuth, + is left, -> container, + is right) | 1 | `NameError: name 'sofa_azimuth_to_oshr' is not defined` - `load_sofa` passed SOFA azimuths through unconverted | 2026-12-04 |
| 287 | after `sofa_azimuth_to_oshr` and its use in `load_sofa`: `python tools/hrtf-convert.py --selftest` | 0 | `== selftest passed ==`, 21 PASS lines incl. `PASS sofa azimuth 90.0 -> container -90.0`, `PASS sofa azimuth 270.0 -> container 90.0`, `PASS sofa azimuth 180.0 -> container 180.0` | 2026-12-04 |
| 288 | after the fixes (LFE through the centre pair and never searched, one-threshold pair onset in `core/src/binaural.cpp`; reset on the first active block after bypass in `core/src/chain.cpp`): `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release`; `os_m2_binaural.exe` | 0 / 8 / 1 | 0 warning lines; `os_m2_binaural` failed: R1-R4 pass, four original checks fail because they asserted the old silent-LFE design (`FAIL LFE renders silence into both ears measured 0.500000`, `FAIL measured lag found on the seven directions measured 240 limit 210`, `FAIL left/right ear energy of all directions measured 2.500000 limit 2.187500`) | 2026-12-04 |
| 289 | after changing those four expectations to the new design's fixed numbers (8 bed channels: lag 8 x 30 = 240, energy 8 x 0.3125 = 2.5, LFE peak 0.5 in both ears): same build; `ctest`; `os_m2_binaural.exe` | 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 15`; `== m2_binaural: 32 checks, 0 failed ==`, `== m2_chain: 36 checks, 0 failed ==` (allocation check still 0) | 2026-12-04 |
| 290 | `cmake --build build-apo --config Release --clean-first` (log `build-apo/review-clean.log`); `ctest --test-dir build-apo -C Release`; the five `os_m2_*.exe`; `python tools/hrtf-convert.py --selftest` | 0 / 0 / 0 / 0 | 0 warning lines in 83 log lines; `100% tests passed out of 15`, 7.50 s; m2 checks 49 + 20 + 32 + 16 + 36 = **153**, 0 failed; `== selftest passed ==` | 2026-12-04 |
| 291 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (code fixed, before this doc edit) | 0 / 0 | `forbidden-terms: clean (118 file(s) considered)`; `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |
| 292 | `git log --oneline \| wc -l`; `git status -sb` | 0 / 0 | `6` commits; `## main...origin/main` - the "one local commit, not pushed" text was stale; corrected below | 2026-12-04 |
| 293 | after the `os/oshr.h` comment fix (`align_onset` does not renormalise; drift reported by the WP12 author): `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release` | 0 / 0 | 0 warning lines; `100% tests passed out of 15` | 2026-12-04 |
| 294 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (after this STATUS edit; only this table's text changed after it) | 0 / 0 | `forbidden-terms: clean (118 file(s) considered)`; `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |

| 295 | `cmake --build build-apo --config Release --clean-first` (log `build-apo/plan-clean.log`) | 0 | 83 log lines, **0** matching `/warning/i` | 2026-12-04 |
| 296 | `ctest --test-dir build-apo -C Release` | 0 | `100% tests passed, 0 tests failed out of 15`, `7.95 sec` | 2026-12-04 |
| 297 | the five `build-apo/Release/os_m2_*.exe` (`layout`, `upmix`, `binaural`, `limiter`, `chain`) | 0 | 49 + 20 + 32 + 16 + 36 = **153** checks, 0 failed | 2026-12-04 |
| 298 | `python tools/hrtf-convert.py --selftest` | 0 | `== selftest passed ==` | 2026-12-04 |
| 299 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (the baseline pair, before any edit) | 0 / 0 | `forbidden-terms: clean (118 file(s) considered)`; `licence gate: 118 files scanned, 0 finding(s)` | 2026-12-04 |
| 300 | KEMAR documentation read (`hrtfdoc.txt`, `KEMAR-FAQ.txt`, HTTP 200) for the file-name azimuth sign | 0 | "The file ``H0e090a.dat'' contains the left and right ear impulse responses for a source directly to the right of the listener."; "for the HRTF responses for a source 45 degrees to the right of the head at 0 degrees elevation, use ``L0e045a.dat'' for the left ear and ``L0e315a.dat'' for the right ear"; FAQ: "the left ear response at azimuth theta would be equal to the right ear response at azimuth 360 - theta" - so the sign matches the container's "+ is right" and the mirror is right(a) = left((360 - a) mod 360) | 2026-12-04 |
| 301 | red R6: `python tools/hrtf-convert.py --selftest` with the new KEMAR gate (a converted single-ear set must show a non-zero ITD at +-90 deg) | 1 | `FAIL kemar: every pair is binaural, not one ear duplicated 3`; `FAIL kemar: +90 deg left ear arrives later 0`; `FAIL kemar: -90 deg left ear arrives earlier missing`; `== selftest FAILED ==` | 2026-12-04 |
| 302 | after the mirror in `load_kemar` (right(a) = left((360 - a) mod 360), one joint onset over the pair, azimuth normalised to -180..180): `python tools/hrtf-convert.py --selftest` | 0 | `== selftest passed ==`, 25 PASS incl. `PASS kemar: the pair at +-90 deg is not one ear duplicated 2`, `PASS kemar: +90 deg left ear arrives later 20`, `PASS kemar: -90 deg left ear arrives earlier -20`, `PASS kemar: the front pair is symmetric 0` | 2026-12-04 |
| 303 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (after R6) | 0 / 0 | `clean (118 file(s) considered)`; `118 files scanned, 0 finding(s)` | 2026-12-04 |
| 304 | red R7: `cmake --build build-apo --config Release`; `build-apo/Release/os_m2_limiter.exe` with the new `test_smooth_gain` (largest sample-to-sample gain change on a 0 dBFS burst) | 0 / 1 | 0 warning lines; `== m2_limiter: 18 checks, 1 failed ==`: `FAIL the gain moves along the look-ahead, not in one sample measured 0.026495 limit 0.002000`, `PASS the burst still lands on the ceiling measured 0.931174` | 2026-12-04 |
| 305 | first ramp attempt (a 64-frame ramp over `need_` sized lookahead + 1): same build; `os_m2_limiter.exe` | 0 / 1 | 0 warning lines; `FAIL the impulse is limited to the ceiling measured 0.970294 limit 0.966051` - the true-peak kernel is centred at `n - taps/2`, so the detector sees a peak 8 samples after the sample that caused it and a 64-frame ramp finishes 8 frames late | 2026-12-04 |
| 306 | `grep -in warning build-apo/r7-green-build.log` (the 0-warning gate on that build) | 0 | one line: `core/src/limiter.cpp(114,23): warning C4456: declaration of 'n' hides previous local declaration` - the ramp loop's `n` shadowed the frame index | 2026-12-04 |
| 307 | after `ramp_ = lookahead_ - kLimiterDetectorLag` (56 frames) and renaming the ramp loop's `n` to `kept`: `cmake --build build-apo --config Release`; `os_m2_limiter.exe` | 0 / 0 | 0 warning lines; `== m2_limiter: 18 checks, 0 failed ==`, `PASS the impulse is limited to the ceiling measured 0.966051 limit 0.966051`, `PASS the gain moves along the look-ahead, not in one sample measured 0.000776 limit 0.002000`, `PASS the burst still lands on the ceiling measured 0.931171 limit 0.966051` | 2026-12-04 |
| 308 | `ctest --test-dir build-apo -C Release` (R6 and R7 in) | 0 | `100% tests passed, 0 tests failed out of 15`, `8.26 sec` | 2026-12-04 |
| 309 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (after R7) | 0 / 0 | `clean (118 file(s) considered)`; `118 files scanned, 0 finding(s)` | 2026-12-04 |
| 310 | red R9: `cmake --build build-apo --config Release`; `build-apo/Release/os_m2_chain.exe` with a mono stream rendered through an asymmetric centre pair (0.5 / 0.25) | 0 / 1 | 0 warning lines; `== m2_chain: 38 checks, 1 failed ==`: `FAIL R9 a mono endpoint is the mean of the two ears measured 1.000000 limit 1.500000` - the mono channel was the left ear alone | 2026-12-04 |
| 311 | after the mono ear average in `core/src/chain.cpp`: same build; `os_m2_chain.exe` | 0 / 0 | 0 warning lines; `== m2_chain: 38 checks, 0 failed ==`, `PASS R9 a mono endpoint is the mean of the two ears measured 1.500000 limit 1.500000`, `PASS mono is upmixed and rendered through the centre pair measured 0.266885 limit 0.100000` (label renamed from "to the left ear"; threshold unchanged) | 2026-12-04 |
| 312 | `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release` (all nine review items in) | 0 / 0 | 0 warning lines; `100% tests passed, 0 tests failed out of 15`, `8.19 sec` | 2026-12-04 |
| 313 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (after R7 and R9, before this doc edit) | 0 / 0 | `clean (118 file(s) considered)`; `118 files scanned, 0 finding(s)` | 2026-12-04 |
| 314 | R8: read SOFA specifications 0.6, section 3.7.2 "Spherical" (public standard, HTTP 200) for the sign R5 assumed | 0 | "Azimuth angle 0...360: Front, eye-level 0; Left, eye-level 90; Back, eye-level 180"; "Elevation angle -90...90: ... Above 90, Below -90" - positive azimuth is **left**, so `sofa_azimuth_to_oshr`'s negation to the container's "+ is right" is correct; the reader's own documentation agrees ("phi (azimuth in degree, measured counterclockwise from the X axis) ... The Y axis (0 1 0) is the left side of the listener"). R5 confirmed, no code change | 2026-12-04 |
| 315 | `python tools/hrtf-convert.py --selftest` (both converted-set gates re-run at the end) | 0 | `== selftest passed ==`, incl. `PASS sofa azimuth 90.0 -> container -90.0` and the four KEMAR rows | 2026-12-04 |
| 316 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (after the WP12 re-review doc edit: Snapshot, rows 295-315, "The task in progress", the WP12 work-package row, the residuals bullet, `docs/DATA.md`, `.plan-mode/plan.md`; only this table's text changed after it) | 0 / 0 | `forbidden-terms: clean (118 file(s) considered)`; `licence gate: 118 files scanned, 0 finding(s)` + `OK` | 2026-12-04 |
| 317 | acceptance audit baseline: `cmake --build build-apo --config Release`; `ctest --test-dir build-apo -C Release`; then `ctest ... --rerun-failed --output-on-failure` | 0 / 8 / 0 | 0 warning lines; `93% tests passed, 1 tests failed out of 15` - `15 - os_m2_chain (Failed)`; the rerun passed 1/1. Does **not** reproduce row 312 | 2026-12-04 |
| 318 | `build-apo/Release/os_m2_chain.exe` 200 times in a loop (Git Bash) | 65 of 200 non-zero | some exits 139 (segmentation fault), the others `FAIL R9 a mono endpoint is the mean of the two ears measured 1.582838 limit 1.500000`: a flaky test, not a stable red | 2026-12-04 |
| 319 | address-sanitizer build of `os_m2_chain` in a scratch tree outside the repo (PowerShell: `cmake -S . -B <scratch> -DCMAKE_TRY_COMPILE_CONFIGURATION=Release "-DCMAKE_CXX_FLAGS_RELEASE=/O2 /Zi /fsanitize=address /DNDEBUG" "-DCMAKE_EXE_LINKER_FLAGS_RELEASE=/DEBUG /INCREMENTAL:NO"`; `cmake --build <scratch> --config Release --target os_m2_chain`; run the exe) | 0 / 0 / 1 | `AddressSanitizer: heap-buffer-overflow` READ of size 4 in `build_set`, `tests/m2_chain.cpp:72`, "56 bytes after 512-byte region": `h[kHrirLag + 48]` = tap 78 of a 64-tap ear (2 x 64 floats = 512 bytes). Red for the fix | 2026-12-04 |
| 320 | after the fixture fix (`kHrirTaps` 64 -> 128, named `kReflectionLag = 48`, `static_assert(kHrirLag + kReflectionLag < kHrirTaps)`): same sanitizer build, `os_m2_chain.exe` 50 times | 0 / 0 | 0 of 50 failed, no sanitizer report; `== m2_chain: 38 checks, 0 failed ==` | 2026-12-04 |
| 321 | `cmake --build build-apo --config Release`; `os_m2_chain.exe` 200 times; `ctest --test-dir build-apo -C Release` | 0 / 0 / 0 | 0 warning lines; 0 of 200 failed; `PASS R9 ... measured 1.500000`, `PASS mono is upmixed and rendered through the centre pair measured 0.187500 limit 0.100000` (was 0.266885 on the corrupted fixture, threshold unchanged); `100% tests passed out of 15`, 7.56 s | 2026-12-04 |
| 322 | the sanitizer build of `os_m2_layout`, `os_m2_upmix`, `os_m2_binaural`, `os_m2_limiter`, `os_m2_chain`, each run once | 0 each | 49 + 20 + 32 + 18 + 38 = **157** checks, 0 failed, no sanitizer report in any | 2026-12-04 |
| 323 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (after the fixture fix, before this doc edit) | 0 / 0 | `clean (118 file(s) considered)`; `OK` | 2026-12-04 |
| 324 | `cmake --build build-apo --config Release --clean-first`; `ctest --test-dir build-apo -C Release`; `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` (after this doc edit; only this row was added after it) | 0 / 0 / 0 / 0 | 0 warning lines; `100% tests passed out of 15`, 5.57 s; `clean (118 file(s) considered)`; `118 files scanned, 0 finding(s)` + `OK` | 2026-12-04 |
| 325 | review of the other agent's fix (rows 317-324), baseline: `cmake --build build-apo --config Release --clean-first` | 0 | 0 lines matching `/warning/i`, 0 matching `/ error /i`, 22 s | 2026-12-04 |
| 326 | `ctest --test-dir build-apo -C Release` (same tree) | 0 | `100% tests passed out of 15`, `Total Test time (real) = 5.94 sec` | 2026-12-04 |
| 327 | `build-apo/Release/os_m2_chain.exe` 200 times (Git Bash loop) | 0 | `runs=200 failures=0`; last run `== m2_chain: 38 checks, 0 failed ==` | 2026-12-04 |
| 328 | one full `os_m2_chain.exe` listing, plus the fixture read (``tests/m2_chain.cpp:43-96``) | 0 | 38 PASS, 0 FAIL, incl. `PASS R9 a mono endpoint is the mean of the two ears measured 1.500000 limit 1.500000` and `PASS mono is upmixed and rendered through the centre pair measured 0.187500 limit 0.100000` (both identical to row 321); `kHrirTaps = 128`, `kReflectionLag = 48`, `static_assert(kHrirLag + kReflectionLag < kHrirTaps, "the reflection must fit in one ear")`, and the pair write lands at tap 128+30 = 158 of a 256-float position buffer | 2026-12-04 |
| 329 | **STEP 0 verdict** (no command: review of rows 317-324 against the reproduced baseline above) | - | **PASS**. Rows 321 and 324 reproduce (0 warnings, 15/15, 0 of 200 runs failed, same measured values); the row 319 heap-buffer-overflow is fixed by construction (30 + 48 = 78 < 128 taps per ear, every write bounded) and no threshold moved; accepted, nothing to fix. | 2026-12-04 |
| 330 | gates after the D10 and WP13 claim edit: `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` | 0 / 0 | `forbidden-terms: clean (118 file(s) considered)`; `licence gate: 118 files scanned, 0 finding(s)`, `OK` | 2026-12-04 |
| 331 | red: first build after the WP13 C++ append, `cmake --build build-apo --config Release` | 0 | 3 warnings, all C4244 float/double conversions in the two new tests (`tests/chain_spatial.cpp`, `tests/m2_procedural.cpp`); 0 errors | 2026-12-04 |
| 332 | after the explicit casts: same build | 0 | 0 warnings, 0 errors | 2026-12-04 |
| 333 | red: `ctest --test-dir build-apo -C Release --output-on-failure` | 8 | `48% tests passed, 12 tests failed out of 23`, `Total Test time (real) = 6.56 sec`; 11 `"***Exception: SegFault"` (os_chain_host, os_chain_edge, os_chain_flags, os_chain_inplace, os_hook_guard, os_chain_spatial, os_chain_spatial_fallback and the four `_engaged` twins) plus os_m2_procedural | 2026-12-04 |
| 334 | diagnosis of the segfault, read-only: `build-apo/Release/os_apo_smoke.exe` against `build-apo/test/Release/LibreSpatialApo.dll`, an unbuffered `stdout` and temporary prints | - | the APO loaded and instantiated; the crash was inside the first `LockForProcess`, at `session_.swap(next); stage_latency_.store(next->stage_active ...)`: after the swap `next` holds the previous (null) session, so the flag read dereferenced null. The prints were removed afterwards | 2026-12-04 |
| 335 | after reading `next->stage_active` before the swap (`apo/src/chain_apo.cpp:479-483`): rebuild; `ctest` | 0 / 8 | 0 warnings; `83% tests passed, 4 tests failed out of 23` (os_chain_flags, os_m2_procedural, os_chain_spatial, os_chain_flags_engaged), `Total Test time (real) = 8.90 sec` - every segfault gone | 2026-12-04 |
| 336 | the three remaining causes, all test-side: `tests/m2_procedural.cpp` spawns the interpreter with `_spawnv` instead of `std::system` (cmd strips a leading quote: "The filename, directory name, or volume label syntax is incorrect."), `tests/chain_edge.cpp:286` expects `engaged ? 40000 + 12345 : 12345` for the locked mock child, and the engaged silence checks in `tests/chain_spatial.cpp` moved above the 100-block allocation loop | - | the tool prints `wrote ...procedural-emit2.oshr: 7 positions at 48000 Hz` when called directly, so the failure was the harness, not the product | 2026-12-04 |
| 337 | green build: `cmake --build build-apo --config Release` | 0 | 0 warnings, 0 errors | 2026-12-04 |
| 338 | green: `ctest --test-dir build-apo -C Release --output-on-failure` | 0 | `100% tests passed out of 23`, `Total Test time (real) = 7.95 sec`; the new tests are os_m2_adapter, os_m2_procedural, os_chain_spatial, os_chain_spatial_fallback and the four `_engaged` twins | 2026-12-04 |
| 339 | `build-apo/Release/os_m2_adapter.exe` | 0 | `== m2_adapter: 10 checks, 0 failed ==`, incl. `PASS the adapter adds exactly one chain block measured 128.000000 limit 128.000000`, `PASS every block size matches the direct 128-frame render measured 0.000000` over {1, 127, 128, 129, 480, 481, 2048}, `PASS the match is bit-exact, not approximate`, `PASS process() allocates nothing measured 0.000000` | 2026-12-04 |
| 340 | `build-apo/Release/os_m2_procedural.exe <python> tools/hrtf-convert.py <scratch>.oshr` | 0 | `== m2_procedural: 20 checks, 0 failed ==`, incl. `PASS every tap matches the tool bit for bit`, `PASS woodworth: 90 deg is 31 samples`, `PASS the set carries the 30-sample measurement lag`, `PASS 192 kHz grows the tap count measured 181.000000` | 2026-12-04 |
| 341 | sanitizer tree: `cmake -S . -B <scratch> -DBUILD_APO=ON ... '-DCMAKE_CXX_FLAGS_RELEASE=/O2 /Zi /fsanitize=address /DNDEBUG'` plus `/DEBUG` on the EXE and the SHARED linker, then the eight new targets | 0 | configure exit 0, build exit 0, 0 warnings; without `-DBUILD_APO=ON` the APO targets do not exist, and without the shared-linker `/DEBUG` every DLL links with LNK4302 | 2026-12-04 |
| 342 | the eight sanitizer runs: os_m2_adapter, os_m2_procedural, os_chain_spatial engaged and fallback, os_chain_host and `_engaged`, os_chain_edge and `_engaged` | 0 | every run exit 0 and **0** `ERROR: AddressSanitizer` lines; `== m2_adapter: 10 checks, 0 failed ==`, `== m2_procedural: 20 checks, 0 failed ==`, the six chain runs `all checks passed` | 2026-12-04 |
| 343 | stability: `ctest --test-dir build-apo -C Release -R '<12 tests>' --repeat until-fail:200 --output-on-failure` | 0 | `100% tests passed out of 12`, `Total Test time (real) = 998.34 sec`, 2400 `Passed` lines and 0 `Failed` - 200 runs of every affected test | 2026-12-04 |
| 344 | red gate: `python tools/forbidden_terms.py .` | 1 | 33 findings, all in the ten `*.log` files I had written at the repository root: the checkout path itself contains a string the gate forbids, so every captured build line tripped it | 2026-12-04 |
| 345 | after moving those ten logs out of the tree (copy to `%TEMP%\ls-logs` then remove), same gate while the stability loop was still running | 1 | 1 finding: `ctest-wp13-200x.log`, the running job's redirect target | 2026-12-04 |
| 346 | final clean rebuild: `cmake --build build-apo --config Release --clean-first` | 0 | 0 `warning C|LNK|MSB` lines, 0 ` error ` lines | 2026-12-04 |
| 347 | final `ctest --test-dir build-apo -C Release --output-on-failure` | 0 | `100% tests passed out of 23`, `Total Test time (real) = 9.07 sec` | 2026-12-04 |
| 348 | `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` | 0 / 0 | `forbidden-terms: clean (125 file(s) considered)`; `licence gate: 125 files scanned, 0 finding(s)`, `OK` | 2026-12-04 |
| 349 | after this doc edit (Snapshot, task, WP13 row, rows 330-348, four quirks, "Not verified"): `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` | 0 / 0 | `forbidden-terms: clean (125 file(s) considered)`; `licence gate: 125 files scanned, 0 finding(s)`, `OK` | 2026-12-04 |
| 350 | **WP13 review, reviewing agent**: baseline `cmake --build build-apo --config Release --clean-first` | 0 | 0 `warning C\|LNK\|MSB` lines - reproduces row 346 | 2026-12-04 |
| 351 | `ctest --test-dir build-apo -C Release --output-on-failure`; both gates | 0 / 0 / 0 | `100% tests passed out of 23`, `Total Test time (real) = 9.21 sec`; `forbidden-terms: clean (125 file(s) considered)`; `licence gate: 125 files scanned, 0 finding(s)` - reproduces rows 347-348 | 2026-12-04 |
| 352 | review finding **WP13-R1** (read-only): `kStageLatency` is a fixed 40000 hns and `LockForProcess` stored it at every rate, while the limiter look-ahead is 64 **frames** (`core/include/os/limiter.h:13`), so 192 frames are 43537 hns at 44.1 kHz and 20000 at 96 kHz; the D10 row already claimed those per-rate values. Every latency check ran at 48 kHz, so nothing caught it. **WP13-R2**: the `stage active` line did not say whether the stage runs on a `.oshr` file or the built-in set, or why a file was rejected - the live WP7 log could not tell them apart | - | two defects, both in `apo/src/chain_apo.cpp` | 2026-12-04 |
| 353 | red: `tests/chain_spatial.cpp` fallback mode locks stereo at 44.1 and 96 kHz and expects 43537 / 20000, and expects `set built-in` in the log; `ctest --test-dir build-apo -C Release -R os_chain_spatial_fallback --output-on-failure` | 8 | `FAIL rate: 192 frames at 44.1 kHz report 43537`, `FAIL rate: 192 frames at 96 kHz report 20000`, `FAIL log: the stage-active line names the HRIR set it runs on`, `chain spatial: 3 failure(s)` | 2026-12-04 |
| 354 | fix: `FramesToHns(reblocker.added_latency_frames() + chain.latency_frames(), rate)` rounded to nearest, computed before the swap; `Rtsession::hrir_set` = `file` or `built-in (<reason>)`, appended to the `stage active` line; rebuild; `ctest -R os_chain_spatial --output-on-failure` | 0 / 0 | 0 warnings; `100% tests passed out of 2`; log reads `stage active: 2 ch 44100 Hz mask 0x3 capacity 2048 set built-in (oshr: cannot read file)` | 2026-12-04 |
| 355 | `cmake --build build-apo --config Release --clean-first` | 0 | 0 `warning C\|LNK\|MSB` lines | 2026-12-04 |
| 356 | `ctest --test-dir build-apo -C Release --output-on-failure` | 0 | `100% tests passed out of 23`, `Total Test time (real) = 8.15 sec` | 2026-12-04 |
| 357 | stability: `ctest --test-dir build-apo -C Release -R "os_chain_\|os_hook_guard\|os_m2_adapter\|os_m2_procedural" --repeat until-fail:50` | 0 | `100% tests passed out of 14`, `Total Test time (real) = 264.92 sec`, 700 `Passed` lines, 0 failed. 50 runs each, not 200; no sanitizer pass after the fix (the row 341 tree was in a scratch folder) | 2026-12-04 |
| 358 | after this doc edit (rows 350-358, task, WP13 row, open defects, Snapshot): `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` | 0 / 0 | `forbidden-terms: clean (125 file(s) considered)`; `licence gate: 125 files scanned, 0 finding(s)`, `OK` | 2026-12-04 |
| 359 | **owner decision D10 = (a)**, "Amend budget to 192": `SPEC.md` section 3 and section 8, `docs/EVALUATION.md` O2 plus a recorded-reason note, `docs/ARCHITECTURE.md` section 5 table (new re-blocking row, total 192, budget 192); then `python tools/forbidden_terms.py .`; `python tools/licence_gate.py .` | 0 / 0 | `forbidden-terms: clean (125 file(s) considered)`; `licence gate: 125 files scanned, 0 finding(s)`, `OK` | 2026-12-04 |
## The task in progress

**WP13 review (rows 350-358): accepted by the reviewing agent after two fixes - WP13-R1, the stage latency now follows the sample rate (43537 hns at 44.1 kHz, 20000 at 96 kHz), and WP13-R2, the `stage active` log line names the HRIR set (`file` or `built-in (<reason>)`).** The second agent re-reads that fix diff (`apo/src/chain_apo.cpp`, `apo/include/chain_apo.h`, `tests/chain_spatial.cpp`) before the WP13 row is marked done; **D10 is settled: the budget is 192 frames (4.0 ms) at 48 kHz (row 359).** Earlier: **WP13 (the M2 chain wired into the APO, offline) is implemented and awaited an independent review (rows 330-349).** Its author also self-reviewed the diff, so per AGENTS.md 4.5 the package row stays open until the other agent has read it. Two owner questions were open then: **D10** (now settled, row 359) and D9 (still open, unchanged).

Next concrete step - prove the offline baseline, then hand the diff over:

```
cmake --build build-apo --config Release --clean-first   # exit 0, 0 warnings
ctest --test-dir build-apo -C Release                    # expect 100% tests passed out of 23
python tools/forbidden_terms.py .                        # exit 0, "clean (125 file(s) considered)"
python tools/licence_gate.py .                           # exit 0, "125 files scanned, 0 finding(s)"
git -c safe.directory=* add -N .
git -c safe.directory=* diff > %TEMP%\librespatial-wp13.diff
git -c safe.directory=* reset
```

Then: the reviewer reads `%TEMP%\librespatial-wp13.diff` against the WP13 row's acceptance line (done, rows 350-358; D10 answered, row 359). Everything only the live run can prove is listed under "Not verified" below, and **WP7 step 1 (live)** still needs the owner's per-session go-ahead plus the `live-apo-check` skill - this pass changed nothing about it.

**WP12 acceptance audit (rows 317-324):** the second diff is accepted after one fix - the
`m2_chain` fixture overflowed its HRIR buffer and made the test flaky (65/200 failures); it is
fixed, sanitizer-clean and 200/200 stable. The WP12 row stays "ready for review" only until the
owner commits; no other reviewer action is open.

**WP12 is re-reviewed and closed (rows 295-315); nothing in it is open.** All nine review items
have a red row and a green row: R1-R4 accepted on the evidence, R5 confirmed against the SOFA 0.6
table (row 314), R6 KEMAR mirroring fixed in the converter (rows 300-302), R7 the limiter now ramps
its gain over 56 of its 64 frames (rows 304-307), R8 the standard was opened and quoted (row 314),
R9 a mono endpoint now gets the mean of the two ears (rows 310-311). Two things are **not** proven:
independent acceptance of this second diff (the agent that wrote it also checked it - the original
author should re-read the diff before the work-package row says done), and anything live.

The next concrete step is the one this repository has waited for since row 36: **WP7 step 1, live**,
which needs the owner's per-session go-ahead and the `live-apo-check` skill, with `Install.ps1`
called directly (never the MSI). First command, always - prove the offline baseline before touching
the machine:

```
cmake --build build-apo --config Release --clean-first
ctest --test-dir build-apo -C Release            # expect 100% tests passed out of 15
```

If the owner prefers to keep the machine untouched, the offline alternative is wiring
`ProcessingChain` into `APOProcess`: the M2 engine exists and passes its checks, the APO still runs
an identity stage (the `APOProcess` bullet under "Open defects and known risks").

The original reviewer commands for WP12, kept for the re-review:

```
cmake --build build-apo --config Release --clean-first
ctest --test-dir build-apo -C Release
python tools/forbidden_terms.py .
python tools/licence_gate.py .
git -c safe.directory=* add -N .
git -c safe.directory=* diff > %TEMP%\librespatial-wp12.diff
git -c safe.directory=* reset
```

The three `git` lines regenerate the hand-off diff from the working tree: they stage intent only
(`add -N`), print the diff and unstage (`reset`); nothing is committed. Read
`core/include/os/{layout,upmix,binaural,limiter,chain}.h` with their `core/src/*.cpp`, the five
`tests/m2_*.cpp`, the appended blocks at the end of `CMakeLists.txt`, and the new `--layout 7.1`
path in `tools/hrtf-convert.py`. Nothing under `apo/`, `installer/`, `app/` or `.github/` changed.
The residuals the review weighed are the WP12 bullets under "Open defects and known risks".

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
| D10 (settled 2026-12-04) | Added latency of the wired M2 chain: one 128-frame re-blocking adapter plus the chain's 64-frame limiter look-ahead is **192 frames (4.0 ms)** at 48 kHz, above the 128-frame budget frozen in `SPEC.md:137-140` and `docs/ARCHITECTURE.md:110`. The adapter cannot be smaller: after T received frames only 128*floor(T/128) output frames exist, so a fixed delay for an arbitrary `u32ValidFrameCount` must be at least 127 frames and block-aligned, i.e. 128. | **Settled 2026-12-04: (a).** The owner's answer: "Amend budget to 192". The budget is now 192 frames (4.0 ms) at 48 kHz in `SPEC.md` section 3 and section 8, `docs/EVALUATION.md` O2 (with the recorded reason) and `docs/ARCHITECTURE.md` section 5 (row 359). Options were: (a) amend the budget to 192 frames / 4.0 ms at 48 kHz with the reason recorded in `SPEC.md` section 3 and `docs/ARCHITECTURE.md` section 5, or (b) shrink the chain block to 64 frames in `core/` (a separate package: upmix, binaural and limiter all move to a 64-frame block) to land at 64 + 64 = 128. | WP13 implements (a)'s behaviour: `GetLatency` reports 192 frames (40000 hns at 48 kHz, 43537 at 44.1 kHz, 20000 at 96 kHz, 10000 at 192 kHz) plus the child's latency. WP13 itself did not edit `SPEC.md` or `docs/ARCHITECTURE.md`; after the owner's answer the reviewing agent amended them (row 359), so WP13 meets the budget. |
| D11 (settled 2026-12-04) | When the user interface is designed and built | The owner's answer: the UI design waits until "certain functions are working in regards of sound enhancement, all tests etc", and "make design plan from now on". **Plan now, build close to release.** The plan is [`docs/UI-PLAN.md`](UI-PLAN.md): the build gate (WP7 live green, `docs/EVALUATION.md` O1-O10, the M3 sound functions, the perceptual check), the settings-window structure, the `config.json` schema 2 and status-channel designs, and questions Q1-Q6 for the owner. | Until the gate in `docs/UI-PLAN.md` section 1 is met, the UI stays the v1.0 tray (bypass toggle and updates); planning (phase P0) may run alongside the audio work, but no settings-window code is written and nothing in the APO or installer changes for the UI. |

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
| WP12 | M2 binaural engine in `core/`, offline: layout detect from mask/count, 2.0 -> virtual 7.1 upmix, partitioned overlap-save binaural renderer, true-peak limiter, one processing chain with a bit-exact bypass (`core/`, `tests/` new C++ tests, `CMakeLists.txt` append, `tools/hrtf-convert.py`) | captain + executor, 2026-12-04 | **ready for review 2026-12-04** - built test-first, every step with its failing row and its
passing row (rows 248-275): layout from mask/count, upmix, binaural, limiter, chain with a
bit-exact bypass; ctest **15/15**, gates clean over 118 files; diff at
`%TEMP%\librespatial-wp12.diff`. **Review 2026-12-04 (second agent): revise, five defects fixed
test-first** (rows 284-292): R1 a set with no position below the head was refused (the LFE
direction was searched), R2 native 7.1 LFE was dropped, R3 the common lag mixed two thresholds,
R4 leaving bypass replayed stale delay lines (0.717 peak), R5 SOFA azimuths were not converted
(+ left vs + right). 153 checks, ctest 15/15, gates clean. **Second pass 2026-12-04: R1-R9 all
closed test-first** (rows 295-315): R1-R4 accepted on the evidence (R2 = LFE through the centre pair
at unity, residual recorded), R5 confirmed against the SOFA 0.6 azimuth table (row 314), R6 the KEMAR
path is binaural again - right(a) = left((360 - a) mod 360) with one joint onset over the pair
(rows 300-302, +-20 samples of ITD at +-90 deg), R7 the limiter ramps its gain over 56 of its 64
frames because the true-peak kernel looks 8 samples back (largest per-sample gain change 0.026495 ->
0.000776, rows 304-307), R8 the standard was opened and quoted, R9 a mono endpoint gets the mean of
the two ears (rows 310-311); `m2_chain` 38 and `m2_limiter` 18 checks (the other three unchanged at
32/49/20, row 297), ctest 15/15, gates clean over 118 files. **Independent acceptance of this second
diff is outstanding** - the reviewer also wrote it; the original author should re-read the diff
before this row says done |
| WP13 | wire the M2 `ProcessingChain` into the APO, offline: `apo/include/`, `apo/src/`, new `tests/` files, a `CMakeLists.txt` append, and `core/` only for the built-in procedural HRIR set (nothing under `installer/`, `app/` or `.github/`) | second agent, 2026-12-04 | **claimed 2026-12-04**; the contract was read before any code and is quoted here. RT rules `docs/ARCHITECTURE.md:47-51`: "`LockForProcess` is the only place that may allocate, load files, or fail. On failure it must still leave the *previous* configuration usable." "`APOProcess` must not: allocate, free, lock, log to disk, call COM, or throw." Failure ladder `docs/ARCHITECTURE.md:52-56`: "1. Missing/corrupt `.oshr` -> run with the built-in procedural HRTF (no file needed)." "3. Any RT failure -> whole APO becomes a pass-through memcpy for the rest of the stream, and a single throttled line is written to `logs\apo.log` from the deferred (non-RT) logger." Child order `docs/ARCHITECTURE.md:90-91`: "It hands the child the same format, and runs **our stage first, then the displaced effect** on our output ... (when bypass is on, only our stage is skipped)." Latency `docs/ARCHITECTURE.md:112-113`: "we report algorithmic latency, not the driver's", measured against `SPEC.md:137-140` "bit-exact bypass; **added algorithmic latency <= 128 frames (2.67 ms) @ 48 kHz**" and `SPEC.md:215`. M2 scope `SPEC.md:285-286`: "**M2 - Binaural MVP (4 wk):** layout detect + convolution + procedural/SADIE/KEMAR, 7.1->binaural, stereo upmix, limiter; section 8 automated checks." Data layout `docs/ARCHITECTURE.md:137-142`: "`hrtf\procedural-48000.oshr  # generated on first run, always present`", and audiodg is LocalService so no `C:\Users\*` path may appear. Default behaviour `docs/PLATFORM.md:165` (`bypass` default `false`) and `docs/PLATFORM.md:167-171`: "**What `bypass` means (R25).** `false`: our stage runs, then the displaced effect. ... A fresh install starts enabled (`bypass: false`), the same as the APO's own default when the file is missing or unreadable." The default is therefore fixed by the contract and WP13 does not decide it; the one new owner question is **D10** (latency budget). Acceptance: clean rebuild 0 warnings, ctest (new N), both gates, every new test 200 times and once under the address sanitizer. State: **offline implementation complete 2026-12-04; reviewed 2026-12-04 by the other agent, accepted after fixes WP13-R1 (per-rate latency) and WP13-R2 (HRIR set in the log), rows 350-358; D10 settled 2026-12-04 (192 frames, row 359); done once the author re-reads that fix diff**. Rows 331-349: ctest 23/23, clean rebuild 0 warnings, the 12 affected tests 2400/2400 runs and once under the address sanitizer with 0 reports, both gates clean over 125 files; added latency 192 frames (D10); nothing committed and no live step. The author wrote and self-reviewed this diff, so the row stays open until the other agent accepts it (AGENTS.md 4.5). |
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

- **WP13 review, open (not fixed, outside WP13's scope).**
  - `core/src/oshr.cpp:43` opens the `.oshr` with `std::fopen(path.c_str())`, which Windows reads in
    the ANSI code page, while the APO passes a UTF-8 path. A `%ProgramData%` with non-ASCII
    characters would make every set unreadable; the stage then runs on the built-in set and, since
    row 354, the log says so. Fix in `core/` with `_wfopen` on a widened path, test-first.
  - Doc drift: `docs/PLATFORM.md:201` says the APO reads `%ProgramData%\LibreSpatial\config.json`;
    `ConfigPath()` in `apo/src/chain_apo.cpp` already appends `config\config.json`. WP8 owns the table.
  - Untested path: an engine block larger than the lock-time capacity (2048 frames with the
    default child buffer) skips the stage and resets it; no test sends 2049 frames.
  - No ctest entry runs under the address sanitizer (also listed under WP12's residuals).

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
- `APOProcess` still `memmove`s and runs an identity local stage. The M2 engine exists but the
  APO does not call it: wiring `ProcessingChain` into `APOProcess` and proving it inside `audiodg`
  is the next package, and it needs the live machine (WP7 territory).
- `kChildBufferFrames` is a fixed 2048-frame cap: a block larger than that skips the child with no
  flag and no log line (WP9 review residual risk 3). The engine's period is ~480 frames, so no
  current path reaches the cap; the M2 engine does not change `APOProcess`, so the decision is
  still open (WP12 did not touch `apo/`).
- **WP12 residuals** (offline only, for the reviewer): (1) the upmixer's surround decorrelation is
  a fixed all-pass plus a 15/17 ms delay - it decorrelates and stays magnitude-flat, but nothing
  here measures perceptual envelopment, and `Ls`/`Rs` carry the side signal itself while `BL`/`BR`
  are 0.707 of the opposite pair; (2) the renderer takes the nearest measured direction and
  refuses a set whose nearest is further than 45 deg, so a set that does not sample
  0/+/-30/+/-90/+/-135 deg degrades to nearest neighbour instead of the bilinear interpolation
  SPEC section 4 calls for (not implemented); (3) the limiter's true-peak detector is a 16-tap,
  4-phase windowed sinc, flat to 0.0002 dB at 1 kHz and -0.004 dB at 12 kHz, so a peak between
  the four phases can sit a few hundredths of a dB above the ceiling; (4) `ProcessingChain`
  renders mono, stereo and 7.1 only and refuses quad/5.1 with an error string - that is the M2
  scope of SPEC section 10, not a silent fallback; (5) all 147 checks use procedural HRIRs, so
  nothing in them says anything about a measured HRTF set (SPEC section 8 disqualifies KEMAR as a
  numerical reference anyway). Review 2026-12-04: R1-R4 added six checks (153); the second pass closed R6-R9 (rows 295-315,
  `m2_chain` 38, `m2_limiter` 18) and added two findings of its own, both now part of the design:
  a mono endpoint is the **mean** of the two ears (6 dB below either ear on centre content, and the
  fold-down cannot be undone downstream), and the limiter's ramp is **56 frames, not 64**, because
  its true-peak kernel is centred 8 samples back - an implementation constant, not a latency change
  (the 64-frame latency check is untouched). The unity-gain LFE was challenged in the second pass
  and kept: it is a linear map of the bed and the coherent LFE+FC sum is absorbed by the limiter,
  while the residual (no +10 dB LFE calibration, no 80 Hz low-pass) stays recorded here.
  Acceptance audit (rows 317-323): the `m2_chain` fixture wrote past its 64-tap ears (fixed, 128
  taps + `static_assert`). Residuals still open: the limiter's ramp is exact for a peak the kernel
  places 8 samples back, but the 4x phases reach 8.75 samples back, so a peak between two samples
  can get up to 1/56 of its reduction late (unmeasured, same order as residual 3); no test runs
  under the sanitizer in ctest, so a buffer overrun in a test fixture is only caught by luck.
- `-Action Restore` leaves `%ProgramData%\LibreSpatial\config\config.json` in place on
  purpose (tray settings); the MSI is what removes the directory.
- `main` holds 6 commits and matches `origin/main` (row 292); the WP12 work and its review fixes
  are uncommitted. Before any later commit or push, run both gates again.
- The live steps need this machine: elevation, and an active endpoint whose slot already holds
  an effect (`{<test-endpoint>}` = the test display). Build, gates, MSI and the release workflow are
  portable.

### Not verified (WP13 - only the live WP7 run can prove these)

- **The engine loading and running the chain.** Every check above drives the APO through its COM
  interfaces in a test process. `audiodg`'s own host, its thread priority and its `APOProcess`
  cadence are unproven, and the 192-frame figure is arithmetic, not a measurement.
- **Real endpoint formats.** The tests use synthetic `WAVEFORMATEXTENSIBLE` and float32 buffers. A
  device that negotiates packed 16/24-bit, a rate the procedural set has not been asked for, or a
  channel mask the layout detector has not seen is untested; the fallback is the designed answer,
  but no real hardware has exercised it.
- **The audible result.** Nothing has been heard. No check says the binaural image is correct, that
  the upmix is plausible or that the limiter is inaudible; the offline tests prove bounded,
  bit-exact and allocation-free behaviour only.
- **The bypass switch on a live install.** `config.json` handling is tested through the file system,
  not against an `audiodg` whose `LocalService` account reads `%ProgramData%`, and the stage-state
  line has never been read out of `logs\apo.log` written by the engine.
- **CPU cost.** `SPEC.md:137-140` allows 3 % of one core; nothing was measured inside the real host.
- **The child chain under the engine.** `os_chain_host`, `os_chain_inplace` and `os_chain_flags`
  prove the contract with a mock child; the real displaced effect, its latency and buffer sharing
  are unproven.
- **D10 (settled 2026-12-04, budget 192 frames).** The 192 frames are arithmetic plus the offline
  `os_m2_adapter` measurement; the latency the engine actually sees has not been measured live.

## Environment quirks that cost time last time

- Git Bash rewrites MSVC flags such as `/O2` into `C:/Program Files/Git/O2` when they are passed
  to `cmake -D...`; run a sanitizer configure from PowerShell. MSVC's `/fsanitize=address` also
  fails the compiler check in the Debug try-compile (`/RTC1`), so pass
  `-DCMAKE_TRY_COMPILE_CONFIGURATION=Release`, and put the `clang_rt.asan_dynamic-x86_64.dll`
  folder of the MSVC toolset on `PATH` before running the exe.
- A test that passes once is not stable: `os_m2_chain` passed ctest in rows 296-312 while 1 run in
  3 failed (row 318). Loop a new test (e.g. 200 runs) before recording it green.

- `std::system` is `cmd /c`: a command line that begins with a quoted program path loses its quotes
  and its arguments get mangled ("The filename, directory name, or volume label syntax is
  incorrect."), which reads like a broken tool. Spawn with `_spawnv` (plus `<process.h>`) and an
  argv array instead.
- Ten `*.log` files at the repository root made `tools/forbidden_terms.py` report 33 findings: the
  checkout path itself contains a string the gate forbids, so every captured build line trips it.
  Write captured logs outside the tree (`%TEMP%`).
- The sanitizer build needs `/DEBUG` on the **shared** linker too
  (`-DCMAKE_SHARED_LINKER_FLAGS_RELEASE=/DEBUG /INCREMENTAL:NO`), or every DLL links with
  `LNK4302` and reports carry no symbols; `-DBUILD_APO=ON` is required or none of the APO
  targets exist.
- `build-apo/test/Release/LibreSpatialApo.dll` is the test tree's APO; the shipped one is
  `build-apo/Release/`. Loading the wrong name prints `LoadLibrary 0x7E`.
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
- `m2test::check(bool ok, const char* name, double measured, double limit)` takes the condition
  first: passing a raw `double` compiles and always passes, which faked six checks once. Write
  `check(a == b, ...)`, never `check(static_cast<double>(x), ...)`.
- `tools/hrtf-convert.py`'s `align_onset` returns a new list instead of mutating its argument; a
  gate that ignores the return value reads the unaligned data and looks like a passing check.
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
