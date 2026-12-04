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

## 2026-12-04 - WP12, the M2 binaural engine (offline)

Decisions taken while building `core/` test-first:

- **Five slices, each with a failing row and a passing row** (rows 252-275): layout from the
  channel mask, the 2.0 -> 7.1 upmix, the binaural renderer, the true-peak limiter, the chain.
  Every red came from a deliberately minimal first cut (a stub `detect_layout`, an upmixer with no
  side path, a renderer without onset alignment, a sample-peak limiter, a chain that allocated a
  scratch vector per call), so each failure named a number instead of "not implemented".
- **The mask is trusted only when it is a known shape and its popcount equals the channel count**
  (`os/layout.h`). Anything else falls back to the count and records why in `LayoutInfo::reason`,
  so a driver that reports a stereo mask on an 8-channel stream cannot silently mis-map channels.
- **Onsets are aligned per direction, not per set**: each speaker's HRIR pair is shifted by the
  smaller of its two ear onsets, which removes the measurement lag (~30 samples on the classic
  sets) and keeps that direction's ITD. One set-wide lag would flatten every direction's ITD.
- **The limiter has 64 frames of look-ahead** (ARCHITECTURE section 5) and a 4x oversampled
  detector made from a 16-tap, 4-phase windowed sinc. The kernel was measured before it was
  fixed: flat to 0.0002 dB at 1 kHz, -0.004 dB at 12 kHz, so 16 taps were enough and the working
  set stays small. Signals under the ceiling leave multiplied by exactly 1.0, which is what makes
  the quiet-path and bypass rows bit-exact.
- **Bypass is the first branch in `process()` and copies with `memcpy`**, and "no allocation" is
  proven by an overridden `operator new` in `tests/m2_chain.cpp`, not by a comment: it counts 32
  allocations on the first cut and 0 after it, which is the evidence SPEC section 8 asks for.
- **`tools/hrtf-convert.py --layout 7.1`** emits the seven speaker directions with a Woodworth ITD
  and a one-reflection pinna model, so converter and tests share a set that carries no data
  licence at all (docs/DATA.md). Nothing from a measured HRTF set is committed.
- **Scope kept**: `apo/`, `installer/`, `app/` and `.github/` untouched, nothing elevated, nothing
  played, nothing committed. The chain is not wired into `APOProcess`, so this is offline evidence
  only and the live proof stays with WP7.

- Open for the review: bilinear HRIR interpolation between measured directions (SPEC section 4)
  is not implemented - the renderer takes the nearest direction within 45 deg; and the upmixer's
  decorrelation is not measured perceptually, only for magnitude flatness and delay.

  the hand-off; docs in that diff are current-state, not clean deltas. The WP10 and WP11 diffs
  were both re-checked with `git apply --check` after the earlier WP10 artifact was found corrupt.
- The WiX tool is available offline, so the MSI is built and validated (`wix msi validate`, exit
  0, 217088 bytes) instead of being described as unbuildable.

## 2026-12-04 - WP12 re-review: R1-R9 closed

Decisions taken while re-reviewing the WP12 fixes (rows 295-315):

- **Baseline first.** The clean rebuild, `ctest` 15/15 and both gates reproduced rows 290/294
  exactly before any edit. Nothing was built on a suspected baseline.
- **R1 accepted.** The LFE resolves to the centre index *before* the nearest-neighbour search, so a
  set with no position below the head no longer refuses. Searching a virtual (0, -90) position
  instead would have demanded a direction such a set does not contain.
- **R2 accepted with a recorded residual.** The LFE is a bit copy of the centre pair at unity gain:
  a linear map of the bed, with the coherent LFE+FC sum left to the limiter. A +10 dB calibration
  and an 80 Hz low-pass would each need their own evidence before they could be argued for. Cost,
  stated rather than hidden: an authoring monitor fed from this path reads low on LFE-only content.
- **R3 accepted.** One `find_onset` over the interleaved pair, then both ears shifted by the same
  lag: one threshold, one common lag, ITD preserved.
- **R4 accepted.** `reset()` on the first active block after bypass; both stage resets are fill-only,
  so the cost is one block of silence, which the check now asserts exactly.
- **R6, red before green.** The KEMAR files hold one ear each and the converter wrote
  `values + values`. The mirror was built on the data set's own documentation (quoted in
  `docs/DATA.md` and row 300): right(a) = left((360 - a) mod 360). The second defect in that path was
  the per-ear onset alignment - zeroing each ear's own onset destroys the ITD even when the pair is
  mirrored - so the pair is now aligned once, jointly.
- **R7 was the interesting one.** The first ramp (64 frames, one entry per frame in flight) failed the
  *existing* impulse check at 0.970294, and that failure located the real constant: the true-peak
  kernel is centred 8 samples back, so the detector sees a peak 8 samples after the sample that
  caused it, and a 64-frame ramp lands 8 frames late. The ramp is therefore
  `lookahead_ - kLimiterDetectorLag` = 56 frames, and the ceiling and latency checks are untouched.
  Cost: the gain reaches its floor 8 frames early - marginally more conservative than the look-ahead
  requires, which is the safe direction.
- **R8 confirmed R5 rather than correcting it.** SOFA 0.6 section 3.7.2 puts azimuth 90 deg at
  "Left, eye-level". The sign the first review assumed was right; it is now a quoted source instead
  of a reviewer's memory (row 314).
- **R9 chose the ear average over refusing mono.** Mono is in the M2 contract, and taking one ear
  discards half the energy and biases the image. The average is bit-exact on an identical pair, so
  every earlier mono check stayed green.
- **A 0-warning gate earns its place.** It caught a C4456 shadow in the new ramp loop (row 306) that
  no test would have reported; renaming the loop's `n` to `kept` was required before the gate went
  green.
- **What this pass did not do:** no independent acceptance (the agent that reviewed also wrote the
  fixes - the original author should re-read the diff), no live step, no commit, no bilinear HRIR
  interpolation and no LFE calibration. Both remain open where they were.



## 2026-12-04 - WP12 acceptance audit

- Accepted R1-R9 as fixed. One defect found outside the nine items: `tests/m2_chain.cpp`'s
  fixture wrote a reflection at tap 78 of a 64-tap ear (heap overflow, flaky `os_m2_chain`,
  65/200 runs failing). Fixed with 128 taps and a `static_assert`; STATUS rows 317-324.
- Constraint for later test work: loop a new test many times, and run the M2 tests once under
  the address sanitizer, before recording them green.

## 2026-12-04 - WP13: the M2 chain wired into the APO (offline)

- **D10, the latency decision.** The chain consumes exactly 128 frames per call, and the engine's
  period is about 480 frames and varies with `u32ValidFrameCount`. After T frames arrive only
  128*floor(T/128) can have been rendered, so a fixed added delay for an arbitrary period is at
  least 127 frames and block-aligned is 128; plus the limiter's 64-frame look-ahead that is
  192 frames (4.0 ms at 48 kHz) against the frozen 128-frame budget. Options recorded with D10:
  amend the budget with a reason, or shrink the chain block to 64 frames in `core/` as its own
  package. WP13 implements the first and edits neither `SPEC.md` nor `docs/ARCHITECTURE.md`.
- **The segfault was not a DSP bug.** `std::unique_ptr::swap` leaves `next` holding what the member
  held before - null on the first lock - so reading `next->stage_active` after the swap dereferenced
  null inside `LockForProcess` and took eight tests down with it. Reading the flag before the swap
  fixed all of them. After a swap the moved-from object is the old state, never the new one.
- **`std::system` is not a spawn.** `std::system` runs the line through `cmd /c`, and `cmd` strips
  quotes when the command begins with a quoted program path, so the converter run died with a
  shell syntax error rather than a Python error. `_spawnv` with an argv array (and `<process.h>`)
  is the direct call.
- **Build logs are repository content to the gates.** Ten `*.log` files at the repository root made
  the forbidden-terms gate report 33 findings, because the checkout path itself contains a string
  the gate forbids. Logs belong outside the tree (row recorded).
- **Test order is part of the test.** The engaged-stream silence checks ran after a 100-block
  allocation loop, so they measured a stream a hundred blocks past its first block; moving them
  above the loop made them prove what they claim.
- **What this pass did not do:** no independent acceptance (the author reviewed its own diff), no
  live step, no commit, and nothing that only `audiodg` can prove (see "Not verified" in STATUS).

## 2026-12-04 - WP14: WP13 follow-ups (offline)

- **Item b has no red row by design.** `apo/src/chain_apo.cpp:550-557` already skips the stage and
  resets it when `frames > capacity_frames`, so a 2049-frame test passes on the first run. Instead of
  a fake red, the new assertions were proven live: inverting the bit-exact check made
  `os_chain_spatial_fallback` fail with "FAIL oversized: the local stage is skipped and the block
  passes through", and reverting restored green. A first probe ran only `os_chain_spatial` (mode
  engaged) and passed - the check lives in `RunFallback`, so the probe must name the test that runs
  the edited function.
- **The address sanitizer is per target, not a global flag.** Emptying `CMAKE_CXX_FLAGS` to set
  `/fsanitize=address` removed CMake's own `/EHsc` and produced `warning C4530`; `link.exe` also has
  no such switch and answered `LNK4044 ... ignored`. The option now adds compile flags per target
  after the targets exist, and the linker only gets `/DEBUG /INCREMENTAL:NO`.
- **A ctest label run can lie.** `ctest -L asan` with no labelled test printed "No tests were
  found!!!" and exited 0, so the red row is the printed message, not the exit code. The green row
  carries the count (19/19).
- **Item a widens paths, it does not restructure the reader.** `open_utf8` converts with
  `MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS)` and calls `_wfopen`; an invalid or empty UTF-8
  path returns null and the existing "cannot open" error path reports it. No `\\?\` prefix: paths
  beyond `MAX_PATH` remain outside this change and are recorded as an open defect.
- **The config-path cell was one of three stale rows.** Rows 202 and 203 of the same table describe
  drift that no longer exists (`CreateFileW` with delete sharing; stamp recorded after a successful
  parse). WP14 owns only the path cell, so those two are reported under "Open defects" for WP8.
- **The other agent committed mid-pass.** `ebc78b9` (18:31) carries the whole WP12/WP13 tree, so the
  instructed `git diff` over six paths printed nothing; the review compared `51e4619..ebc78b9`
  instead. Nothing in this pass committed, and the commit does not change the reviewed content.
- **What this pass did not do:** no live step, no commit, no change under `apo/src` or `core/` beyond
  the two file-open call sites, no edit to `SPEC.md`, `docs/ARCHITECTURE.md` or `docs/EVALUATION.md`.


## 2026-12-04 - WP14 review (first agent)

- **An acceptance command must live in the repository.** The sanitizer runner sat in an ignored build
  folder with this machine's paths in it. The `asan` tests now carry their own `PATH` through
  `ENVIRONMENT_MODIFICATION` (folder of `cl.exe`), so `ctest -L asan` is the whole command.
- **A label covers the change it is meant to check.** `os_unit` tests the only product change in WP14
  and is now labelled; `os_null_harness` stays out because it gates speed, not memory safety.

## 2026-12-04 - WP7 step 1 live attempt (captain)

- **The live proof found a registration gap, not a DSP gap.** The effect registers, `verify: ok` and the
  endpoint's SFX slot carries our CLSID, yet `audiodg` never loads the DLL over four streams and writes
  no line; `peak_dbfs=-53.98` in both bypass states. The ordered observations of
  `docs/AUDIT-2026-12-04.md` section 3 were run in order: (1) module absent from `tasklist /m` for the
  audiodg pid, (2) a WPR file+registry trace with no attributable read, (3) logger output only from
  `regsvr32` in the primary path and all three fallbacks empty, (4) the engine does not recycle
  (pid 12292 across 60 s).
- **A stated hypothesis was falsified and is recorded as such.** "The engine's account cannot traverse
  `%ProgramData%\LibreSpatial\apo`" looked plausible from `docs/INSTALL.md:231` versus the installer's
  SY+BA ACL, but granting `S-1-5-19` read changed nothing, so the folder ACL is not the cause. The
  program-files-versus-programdata question stays open for the owner and is not a fix.
- **Three installer defects blocked the live step and were fixed because the repository's own documents
  prescribe the behaviour:** `Open-WriteKey` now opens `FxProperties` with `ReadWriteSubTree` +
  `SetValue` (`docs/PLATFORM.md:47-61`), `Invoke-Apply` creates `HKLM\SOFTWARE\LibreSpatial` before the
  first record write, and `Invoke-RestoreOne` writes exported values back instead of `reg import`.
  `tests/installer_check.ps1` covers all three (226 checks).
- **Restore is the gate, and it passed byte-for-byte:** `FxProperties` and the Audio key compare clean
  against the pre-run exports; the install record, CLSID and audio-engine record are gone; `audiosrv`
  runs; `%ProgramData%\LibreSpatial` is back to one log file (with the lost 19430-byte content recorded
  as a deviation, row 421).
- **Next design decision, not a patch:** register like a shipped APO (Flags 15, Major 1 / Minor 0,
  per-APO `APOInterface0`, no `DllPath`) and add logging in `CreateInstance`/`QueryInterface` before
  another live run. Guessing around an unloaded module costs a session; the registration table is
  evidence another agent can check offline.


## 2026-12-04 - review of WP7 step 1 (first agent)

- **The slot is one CLSID.** Apply wrote `,5` as a multi-string list (ours plus the displaced effect);
  the platform keeps lists in the composite keys. The APO already chains the displaced effect, so
  the slot now holds our CLSID alone as `REG_SZ`, and every restore path returns the original type.
- **Look at the values the engine reads before changing the registration.** The registration lead
  compared us with installed products' records; values come from public documentation instead.
