---
name: apo-change
description: Change the audio processing object (apo/), the DSP core (core/) or their C++ tests. Covers the real-time rules, the child-chain contract, test-first workflow and how to keep test output out of the live log.
---

# Changing the APO or the DSP core

Contract: `docs/PLATFORM.md` sections 3-5 and `docs/ARCHITECTURE.md`. If code and those
documents disagree, trust the code and its tests, and report the drift as its own finding.

## Workflow

1. Write the failing test first, run it, see it fail for the reason you expect.
   - Chain behaviour: `tests/chain_host.cpp` (loads the built DLL, uses the mock child in
     `tests/mock_child_apo.cpp`, which halves the signal and reports latency 12345).
   - Pure parsing/registry-text logic: `tests/chain_unit.cpp`.
   - DSP: `tests/test_main.cpp` and `harness/null_harness.cpp`.
2. Make the smallest change that turns it green.
3. `cmake --build build-apo --config Release` (0 warnings) and `ctest --test-dir build-apo -C Release`.
4. Both gates. Ledger rows for the red run and the green run.

## Real-time rules (APOProcess and everything it calls)

- No allocation, no locks, no file or registry IO, no logging, no COM calls that can block.
  Allocate in `LockForProcess`; read settings through atomics published by the watcher thread.
- Never return early in a way that skips the child. The engine's period is ~480 frames at
  48 kHz, larger than the 128-frame local block; oversized blocks skip only the local stage
  (fixed 2026-12-04, guarded by the 480-frame check in `chain_host`).
- A child failure costs the previous effect, never the stream: log once at lock time, release
  the child, keep bit-exact passthrough.

## Chain invariants

- The displaced CLSID comes from `HKLM\SOFTWARE\LibreSpatial\OriginalAPO\{endpoint-guid}`
  (`slot|clsid|backup`), resolved via the init block's device collection (`via=device`), then
  the single-record fallback (`via=single`). Our own CLSID there would recurse.
- The child gets the same init block bytes and is locked from `LockForProcess`. Latency is
  additive (`GetLatency` = 13333 + child).
- Known defects from `docs/AUDIT-2026-12-04.md` section 3, to fix test-first (work package WP8):
  - **A30** formats: accept `WAVE_FORMAT_EXTENSIBLE` with the IEEE-float subformat, not only the
    plain float tag; the live endpoint runs extensible.
  - **A1** observability: log in `CreateInstance` and `QueryInterface`; research whether an
    endpoint-slot APO must expose a system-effects interface before adding one.
  - **A12** the child is created at lock time from a byte copy of the init block whose COM
    pointers were never `AddRef`'d; create and initialise it in `Initialize`.
  - **A14-A16** the child is locked with the engine's descriptors, run in place without checking
    its in-place flag, and may change channel count.
  - **A20** `via=single` counts subkeys while the installer writes values.
  - **A27/A28** `Is*FormatSupported` must fill `*supported` correctly and agree with
    `LockForProcess`.
- `chain_host` locks with `u32MaxFrameCount = 128` and then processes 480 frames; a test for
  engine-sized blocks should lock with the engine-sized maximum too.

## Logging and paths

- `detail::LogLine` writes `%ProgramData%\LibreSpatial\logs\apo.log`; if that cannot be opened it
  writes `librespatial-apo.log` in the process temp directory with the Win32 error.
- `detail::ProgramDataRoot()` is the one place that finds `%ProgramData%` (environment first,
  Known Folder API second). Use it for every path; do not read the variable again elsewhere.
- Tests must not write the live log. A test that loads the shipped DLL can only be redirected
  through `ProgramData` (ctest sets it to `build-apo\test-programdata`), because
  `LIBRESPATIAL_LOG_DIR` is compiled out of a shipped build; test-build binaries honour both
  and log to `build-apo\test-logs`.
  Any new test that loads a DLL gets the same `set_tests_properties(... ENVIRONMENT ...)` line in
  `CMakeLists.txt`, and `tests/live_log_check.py` proves a run leaves the live file unchanged.
- Test hooks `LIBRESPATIAL_CHILD_CLSID` / `LIBRESPATIAL_CHILD_DLL` select the mock child; the
  engine never has them set.

## Registration

`DllRegisterServer` writes the AudioEngine record and `DllPath` itself (`RegisterAPO` does not),
with exactly one interface in `iidAPOInterfaceList`. The module path comes from
`GetModuleHandleExW(FROM_ADDRESS)`, never `GetModuleFileNameW(nullptr)`.
