# Architecture

## 1. Runtime picture

```
 player (WASAPI stream)
        │  float32, N channels @ endpoint rate
        ▼
 ┌──────────────────────── audiodg.exe (LocalService) ────────────────────────┐
 │  stream SFX chain ──► mixer ──► mode MFX chain ──► SRC ──► EFX chain ──► CAudioLimiter ──► device
 │                                    ▲                        ▲                             │
 │                                    └─ our APO in the first occupied slot: EFX→MFX→SFX→LFX ┘
 └────────────────────────────────────────────────────────────────────────────────────────────┘
        ▲ FxProperties registry values select the CLSIDs (written by the installer)
        │
 LibreSpatial APO (same DLL) ── chains to the displaced effect it replaced ──► UI/tray (separate process,
 reads/writes only %ProgramData%\LibreSpatial\config\config.json)
```

Two processes, one contract: the APO reads configuration; the UI writes it. There is no
IPC channel that the APO blocks on — a plain watcher thread polls `config.json` every 500 ms
and publishes the bypass flag through an atomic, which the real-time path reads
(`PLATFORM.md` §5). This is deliberate: anything synchronous between UI and audiodg turns a
UI hiccup into an audio glitch. The slot rule is `INSTALL.md`'s ladder (D6).

## 2. Components

| Component | Process | Responsibility | M0 state |
|---|---|---|---|
| `core/` | (library) | Layout detection, binaural convolution, EQ cascade, limiter, `.oshr` loading | convolution + EQ + `.oshr` + tests done |
| `apo/` | audiodg | COM shell, chaining, format negotiation, fail-safe, bypass | scaffold |
| `app/` | user session | Updater library + CLI; tray (WP4); later endpoint list, profile editing, preview player | updater done, tray not started |
| `installer/` | — | Probe slots, save originals, register COM, restart audiosrv, verify, restore | `Install.ps1` done (WP2 fixes pending); MSI not started (WP5) |
| `tools/` | dev | `hrtf-convert`, `licence_gate` | gate done, converter in progress |

## 3. APO contract (what audiodg will and will not allow)

- In-proc COM, single DLL, static CRT (`/MT`), x64 build (ARM64 after v1.0), no `/clr`.
- Required interfaces: `IAudioProcessingObject`, `IAudioProcessingObjectConfiguration`,
  `IAudioProcessingObjectRT`. `IAudioSystemEffects` (RegisterForNotifications /
  UnregisterForNotifications) is optional for a plain sAPO and is deferred to M3, when the
  UI needs change notifications; `IAudioSystemEffects3` is the CAPX surface we expose once
  we are HLK-compliant.
- `IsInputFormatSupported` / `IsOutputFormatSupported` must answer honestly for every
  combination the framework can offer: float32 in/out at the endpoint rate, channel counts
  1/2/4/6/8. Anything else → unsupported, and the framework leaves the stream untouched.
- `LockForProcess` is the only place that may allocate, load files, or fail. On failure it
  must still leave the *previous* configuration usable.
- `APOProcess` must not: allocate, free, lock, log to disk, call COM, or throw. All buffers
  come from `prepare/process` preallocated state; the scratch arena is sized at
  `LockForProcess` from `(channels, block, taps)`.
- **Failure ladder** (the reason a bad profile must never kill audio):
  1. Missing/corrupt `.oshr` → run with the built-in procedural HRTF (no file needed). The
     stage line says which it was: `set file` when a set was read, `built-in (no set file
     installed for <rate> Hz)`, `built-in (set file denied (win32 <n>))` or
     `built-in (oshr: ...)` otherwise.
  2. Corrupt profile or unsupported rate → EQ stage bypassed, spatial stage kept.
  3. Any RT failure → whole APO becomes a pass-through memcpy for the rest of the stream,
     and a single throttled line is written to `logs\apo.log` from the deferred (non-RT) logger.
  4. Ten load/lock failures → Windows disables SFX/MFX/EFX on the endpoint itself
     (`PKEY_Endpoint_Disable_SysFx=1`). Not handled in v1.0: no `INSTALL.md` step detects it
     yet; Verify would show our class ID still in place while nothing loads.

### 3.1 What the compiler proved (SDK 10.0.26100.0, `um/audioenginebaseapo.h`)

These are the details no amount of reading the docs got right; each one cost a build.

| Assumption | Reality |
| --- | --- |
| `APO_FLAG_FRAMES_PER_PROCESSING_PASS` exists | It does not. The vocabulary is `APO_FLAG_INPLACE=0x1`, `APO_FLAG_SAMPLESPERFRAME_MUST_MATCH=0x2`, `APO_FLAG_FRAMESPERSECOND_MUST_MATCH=0x4`, `APO_FLAG_BITSPERSAMPLE_MUST_MATCH=0x8`, `APO_FLAG_MIXER=0x10`, `APO_FLAG_DEFAULT` = the three MATCH bits (0x0000000e). We advertise `APO_FLAG_DEFAULT` and leave `APO_FLAG_INPLACE` unset: the displaced effect is given a buffer of its own unless it says it works in place (review A15). |
| `Initialize(IAudioProcessingObjectData*)` | `Initialize(UINT32 cbDataSize, BYTE* pbyData)`. |
| `IAudioMediaType::IsEqual(other)` | `IsEqual(IAudioMediaType*, DWORD*)` — two arguments, out-param is `DWORD`. |
| Buffer flags are plain `UINT32` | `APO_CONNECTION_PROPERTY::u32BufferFlags` is the `APO_BUFFER_FLAGS` enum (0 = valid, 1 = silent); assigning an integer needs a cast. |
| `IAudioProcessingObjectRT` = `APOProcess` | Plus `CalcInputFrames(UINT32)` and `CalcOutputFrames(UINT32)`, both identity here. |
| `GetEffectsList` is on `IAudioSystemEffects` | It is not; that interface only has the two notification methods. |
| Derive from `CBaseAudioProcessingObject` | It exists in the SDK (`um/baseaudioprocessingobject.h`) but pulls in ATL. Implementing the three interfaces directly is smaller and has no ATL dependency. |
| Link and you are done | `RegisterAPO`/`UnregisterAPO` come from `audiobaseprocessingobject.lib`, which references the pre-UCRT `_vsnwprintf`, so that library additionally needs `legacy_stdio_definitions.lib`. Exports go in `apo/apo.def` because the definitions must match the `combaseapi.h` declarations exactly. |

Measured with these fixes: `LibreSpatialApo.dll` builds to 32,256 bytes and
`tests/apo_smoke.cpp` passes 17/17 activation checks (class factory, all three interfaces,
registration properties, latency, format gates) without registering anything.


## 4. Chaining

The displaced effect (on the dev machine's monitor output: one class ID in SFX and one in MFX,
EFX empty; ledger row 18) already fills the slot we take. We do not remove it: at install time we read the
current `FxProperties` CLSID for the chosen slot, store it as the value named after the
endpoint GUID under `HKLM\SOFTWARE\LibreSpatial\OriginalAPO` (`<slot>|<CLSID>|<backup path>`),
and register ourselves. Our APO loads the saved CLSID itself: it reads the `DllPath` of that
class's audio-effect record, loads the DLL with `LoadLibraryExW`, asks its `DllGetClassObject`
for the class factory and creates the effect; only when that fails does it fall back to
`CoCreateInstance` (`apo/src/child_chain.cpp`). It hands the child the same format, and runs **our stage first, then the displaced effect** on our output
(`APOProcess` in `apo/src/chain_apo.cpp`; when bypass is on, only our stage is skipped).
Consequences:

- previous effects (vendor "audio enhancements") keep working — no support burden from users who
  lost their laptop's tuning.
- Uninstall restores the exact original values; nothing is "reconstructed".
- If the saved CLSID fails to instantiate, we log once and continue without it (the previous
  effect disappears for that stream only).
- Driver reinstall can wipe `FxProperties`; **Repair** (Apps → LibreSpatial → Modify) re-applies
  with a fresh backup, as described in `INSTALL.md`.

## 5. Latency budget

| Stage | Frames @48 kHz | Why |
|---|---|---|
| Convolution block | 0 added | overlap-save inside the block; verified by the harness ("impulse stays at source sample") |
| HRIR onset | 0 | onset lag removed offline by `hrtf-convert` (KEMAR carries ~30 samples of it) |
| Re-blocking adapter | 128 | the engine's period varies per call; one fixed 128-frame block turns it into the chain's block (`apo/include/reblock.h`) |
| Limiter look-ahead | 64 | true-peak look-ahead, 4× oversampled |
| EQ | 0 | minimum-phase biquads |
| **Total algorithmic** | **192** (4.0 ms) | budget 192 (owner decision D10, 2026-12-04; was 128) |

The WASAPI period (typically 480 frames = 10 ms) dominates end-to-end latency; we report
algorithmic latency, not the driver's.

## 6. Memory and CPU

- `ConvolverMatrix` working set at 2-in/2-out, 512 taps, block 128: **56 320 bytes**
  (measured by `null_harness`). 8-in/2-out with 512 taps is ~4× that — still trivial.
- Measured on the dev machine (Release, x64): **~114 ns/frame** for 2-in/2-out, 512-tap
  convolution = **183× real-time**. The EQ cascade and limiter are a few ns/frame each.
  The gate in CI is a floor (≥20× real-time), not a target.
- Everything is sized at `LockForProcess`; the RT thread never touches the allocator.

## 7. Configuration surface

v1.0 ships only what the bypass switch and the installer need:

```
%ProgramData%\LibreSpatial\
  config\config.json          # the bypass switch; schema in PLATFORM.md §5.1 (Users may write config\)
  backup\<device>\<ts>\       # FxProperties backup, JSON + .reg (Administrators/SYSTEM only)
  logs\apo.log                # written by the deferred logger only (Local Service may write)
```

Later milestones add read-only data next to it, installed by the MSI and never written by users:

```
  hrtf\<set>-<rate>.oshr      # optional on-disk sets, one file per rate
  profiles\<id>.json          # per-headphone EQ profiles (biquad list + provenance)
  devices.sqlite              # matching store: bt_name_regex / usb_vidpid / lineout
```

v1.0 installs none of these and creates no `hrtf\` folder: nothing on disk is required for the
spatial stage, which builds the procedural set in memory at `LockForProcess` (section 3, failure
ladder step 1). An on-disk set is the later milestone; the MSI will install the files and the
`hrtf\` ACL with them. Until then a set placed there by hand must be readable by `LocalService`
(see `INSTALL.md`, "Files, folders and who may write them"), or the stage logs
`set file denied (win32 5)` and falls back.

ACLs: the folder-by-folder table in `INSTALL.md` ("Files, folders and who may write them") is
the single source. audiodg runs as `LocalService` and cannot read `C:\Users\*`, so **no per-user
path may appear in the APO's configuration** — this is a hard design rule, not a preference.

## 8. Out of reach by design (documented in the UI, not hidden)

Exclusive-mode WASAPI and ASIO streams bypass the shared-mode chain; apps that require a
"secure audio path" may refuse to output when `DisableProtectedAudioDG=1`; Bluetooth
endpoints with their own DSP may apply their own tuning after us. The UI states these
limits rather than pretending the effect is universal.

## 9. Verification hooks in the repo

- `tests/test_main.cpp` — 24 checks: FFT round-trip, filter response vs an independent
  DTFT, convolver vs naive convolution (−132 dBFS rel), identity-IR null, `.oshr`
  round-trip + checksum rejection, onset detection/alignment.
- `harness/null_harness.cpp` — null, latency and throughput gates on a realistic workload.
- `tools/licence_gate.py` — no denylisted licences, no binaries, no evidence files, no
  missing SPDX headers.
- CI (`.github/workflows/ci.yml`) runs all three on Windows and Linux.
