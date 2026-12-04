# LibreSpatial — Functional & Architecture Spec (v0.2)

**LibreSpatial** is an open-source Windows audio engine that makes any pair of headphones
or any speaker setup sound markedly better system-wide — spatial rendering, per-device
correction and scene presets — built from published spatial-audio literature and
permissively licensed datasets only (§9).

Evidence base: platform documentation (§3.1), published DSP literature and the public
datasets in §9.4. Implementers work from **this document** and from public sources only.

Licence: **Apache-2.0** (decided, §9.3). Data: **SADIE II default** (Apache-2.0, §9.4).

---

## 1. Product definition

An app that, once enabled, processes **all system audio** on the selected
output device:

- **v1 (MVP):**
  1. Stereo/Multichannel → **binaural** rendering on headphones (HRTF)
  2. **Speaker mode**: correction EQ + dynamic bass + stereo width + upmix to the real
     layout (§1.1) — same engine, no HRTF
  3. **Per-headphone correction profiles** (parametric EQ), auto-matched by
     Bluetooth name / USB VID-PID, manual override always available
  4. A small set of **scene presets** (Neutral / Movies / Games), each =
     rendering + EQ + dynamics parameters
  5. **Bypass** switch, tray toggle, no accounts, at most one update check per day
- **Non-goals for v1** (legal or scope reasons):
  - Decoding or encoding any compressed surround bitstream (§9.3)
  - HDMI/IEC61937 passthrough packaging
  - Full room simulation for speakers; cross-talk cancellation ships off by default
    (speakers are corrected and upmixed, not simulated as a room)
  - Auto-microphone calibration (v2 candidate)
  - VST3 hosting (SDK is dual-licensed GPL/proprietary — excluded by §9.4)

### 1.1 Speaker mode (v1 scope)

Same chain, different tail: for `FormFactor != Headphones` the HRTF stage is bypassed and the
output stays multichannel.

```
[endpoint capture] → layout detect → scene profile → upmix matrix
                  → per-speaker distance/gain trim → correction EQ → limiter
```

- **Upmix**: stereo → 5.1/7.1 via a mid/side decorrelation matrix (centre taken from M,
  surrounds from S delayed 12–18 ms, LFE low-passed at 80 Hz and never louder than −10 dB
  relative). Cheap, stable, and measurably better than plain channel duplication.
- **Distance/gain trim**: per-channel delay (≤ 20 ms) and gain (±6 dB) so the listening
  position can be placed between asymmetric speakers.
- **Cross-talk cancellation**: implemented but **off by default** — it depends on speaker
  angle and listener position, and a wrong setting sounds worse than none.
- **Auto-detect** via `PKEY_AudioEndpoint_FormFactor` with a manual override, because
  Bluetooth endpoints routinely misreport themselves as speakers.

## 2. Processing shape (standard stages)

A system-wide enhancer decomposes into independent, standard stages, and our chain keeps
that decomposition so every stage can be measured alone:

```
[endpoint capture] → layout detect → scene profile → upmix matrix
                   → binaural HRTF convolution → device correction EQ
                   → (scene EQ) → limiter → [endpoint render]
```

Adopted concepts: endpoint-attached effect (runs without the UI),
BT-name/USB-ID → profile lookup, fixed scene-profile matrix
(input-layout × device-class × scene), profiles delivered as versioned
blobs to the engine, runtime-staged copies of active profiles.

## 3. Audio integration (Windows) — corrected in v0.2

The v0.1 text described two routes that do not exist as written. What is actually true:

- **CAPX is the Windows 11 APO API family**, not an app-facing effects API:
  `IAudioSystemEffects3` (`GetControllableSystemEffectsList`,
  `SetAudioSystemEffectState`), a per-endpoint Fx property store
  (Default/User/Volatile substores) written by a Hardware Support App, plus
  notifications, logging, threading and AEC helpers. "Any new APOs that ship on a
  device for Windows 11 are required to be compliant with the APIs listed in this
  topic, validated via HLK." It is **APO-side and driver-shipped**; it does not let a
  user-mode app register an effect.
- **`ActivateAudioInterfaceAsync` is app-side only.** It is how an app reaches an
  endpoint's audio client, which is how an app can talk to an endpoint's stream at all.
  It does not load an APO.
- **APO loading is driven by the endpoint's `FxProperties` registry values.** Under
  `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render\{endpoint-guid}\FxProperties`,
  the values `{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},5` (SFX), `,6` (MFX), `,7` (EFX)
  name the CLSIDs to instantiate; if any of the modern trio is present, the legacy
  `,1` (LFX) and `,2` (GFX) values are **ignored**. Changes are consumed by `audiosrv`
  (`Restart-Service audiosrv`). `{d3993a3f-99c2-4402-b5ec-a92a0367664b},5/,6` are
  processing-mode sets (MULTI_SZ), normally `{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}`.
- **Placement semantics**: SFX = per-stream, pre-mix, the only stage allowed to change
  channel count. MFX = post-mix per mode. EFX = post-mix, post-SRC, and **before
  `CAudioLimiter`**.
- **Signature policy**: audiodg loads APOs in a service context; Microsoft's position is
  that they "need to be signed… Microsoft will production-sign your driver… if you submit
  it to Hardware Dev Center". The community path is
  `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio\DisableProtectedAudioDG = 1`,
  which disables the signature check — "applications requiring a secure audio path may
  change their behaviour or refuse to output audio".
- **Fragility**: third-party `FxProperties` edits are "not officially supported… an
  'happy accident'", and are overwritten when the audio driver is reinstalled (some
  Windows updates reinstall audio drivers).
- **Runtime constraints**: in-proc COM in audiodg; RT thread must not block, allocate,
  page-fault or do I/O; the APO may only modify buffers, never device settings;
  **10 failures** of `CoCreateInstance` / `IsInputFormatSupported` / `LockForProcess`
  ⇒ Windows sets `PKEY_Endpoint_Disable_SysFx=1` and turns effects off. audiodg runs as
  `LocalService` and cannot read `C:\Users\<name>` — config lives in `%ProgramData%`
  (or the endpoint store) with an `NT SERVICE\Audiosrv` ACL.
- **Measured baseline on the dev machine** (build 26200.9974): `DisableProtectedAudioDG`
  absent; 22 APOs under `HKLM\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects`;
  Microsoft endpoints occupy the slots we want — `{C9453E73-8C5C-4463-9984-AF8BAB2F5447}`
  ("WM LFX APO", `WMALFXGFXDSP.dll`) at `,5`, `{13AB3EBD-137E-4903-9D89-60BE8277FD17}`
  ("WM GFX APO") at `,6`; the Bluetooth endpoint carries EFX `{889C03C8-…}` =
  "Microsoft Audio Proxy Discover Effects APO" (`MsApoFxProxy.dll`), the effect-discovery
  proxy that CAPX property writes target.

### 3.1 Route decision

| Route | Mechanism | Prereqs | Verdict |
|---|---|---|---|
| **R1 sAPO in `FxProperties`** | COM DLL in audiodg, chained to the effect it replaced | admin; `DisableProtectedAudioDG=1` **or** signed package | **v1** |
| R2 spatial-audio provider | INF/CAPX declares a spatial APO; appears in *Spatial sound* | signed componentized APO package (`Class=AudioProcessingObject`, `{5989fce8-9cd0-467d-8a6a-5419e31529d4}`), HLK/attestation, Partner Center | post-1.0 |
| R3 virtual endpoint / kernel driver | own PortCls device | signed kernel driver | rejected for v1 |
| R4 injection / API hooking | hook `IAudioClient` per app | none | rejected |

**Chosen topology**: EFX (`…},7`) on the target endpoint, **chaining** to the effect
that was there (previous values saved to `HKLM\SOFTWARE\LibreSpatial\OriginalAPO`), so
existing effects survive and uninstall is exact. **Channel count is never changed**: binaural
output is written into channels 0/1 with the remaining virtual channels zeroed, and the
engine's own downmix passes L/R through. SFX (`…},5`) is the fallback placement, chosen
by an installer probe ladder **SFX → MFX → LFX** because endpoints differ.

Constraints: float32 passthrough where possible; bit-exact bypass; **added algorithmic
latency ≤ 192 frames (4.0 ms) @ 48 kHz** (v0.1's 1024-frame/10 ms budget was too loose —
it left no room for the WASAPI buffer; amended from 128 frames by owner decision D10,
2026-12-04: the engine hands over a varying number of frames per call, so a 128-frame chain
block needs a fixed 128-frame re-blocking delay in front of the 64-frame limiter look-ahead.
A 64-frame block would have met 128 frames; the owner chose to keep the 128-frame block); CPU ≤ 3 % of one core on a 2020 mid-range laptop
(§8).

## 4. DSP engine ("the core")

New, original code. `core/` is C++20 with zero Windows dependencies; host adapters on top.
**Stack decided**: C++20 (APO must be in-proc COM in audiodg; MS-PL sample base; Rust
would add FFI risk at the ABI boundary), static CRT, SSE2 baseline with AVX2 runtime
dispatch, BSD-3 FFT (KissFFT) — **FFTW is excluded (GPL)**.

| Stage | Implementation baseline | Prior art |
| --- | --- | --- |
| Channel-state / layout detect | APO buffer metadata | none known |
| Upmix (2.0 → virtual 7.1) | mid/side matrix for C, all-pass + 12–20 ms delay decorrelation for Ls/Rs; classic pre-2000 art | low |
| Binaural rendering | partitioned overlap-save convolution, 128-frame uniform partitions, public HRTF sets (§9.1) | published since the 1990s; see module notes |
| Externalisation | 6–8 early reflections + short diffuse tail, level-matched (deliberately not "reverb") | low |
| Head tracking (v2) | optional HID/IMU fusion | low |
| Parametric EQ | RBJ biquad cookbook (public domain) | none |
| Limiter | look-ahead, 4× oversampled true-peak ceiling −0.3 dBTP | none |

HRTF handling: native container `.oshr` (v1, flat, versioned, self-describing) produced
offline by `tools/hrtf-convert`; SOFA (AES69) import via libmysofa (BSD-3) **in the tool,
not in the APO**. HRIRs are resampled once per endpoint rate into
`%ProgramData%\LibreSpatial\hrtf\<set>-<rate>.oshr`; never at stream start. Onsets are
lag-aligned — KEMAR's raw files carry ~30 samples of leading delay that would otherwise
eat the latency budget. 15° spherical grid + bilinear interpolation (SADIE), 5° (KEMAR).

## 5. Profiles & data (100% ours)

No third-party artefacts are shipped: no binaries, blobs, GUIDs, icons or database dumps
from anything we did not build or licence ourselves.

- **Correction profile format**: per-band biquad list + metadata (JSON, versioned,
  source + licence recorded per profile).
- **Device matching store**: SQLite, our own schema
  (`device_match`: kind ∈ {bt_name_regex, usb_vidpid, lineout}, profile_id, priority).
- **Scene profiles**: our own numeric parameters.
- **Headphone EQ data**: AutoEq is MIT *as code*, but its bundled measurements come from
  oratory1990 / crinacle / InnerFidelity / RTINGS with their own provenance. We ship the
  **importer and the parametric-EQ engine**, not a measurement database; users import
  AutoEQ/REW/EqualizerAPO files. Our device DB is rebuilt from user entries and public
  model names; the table is ours.
- Community contributions carry credit + inbound-license-equal-outbound.

## 6. App & UX

- **Tray app, WinForms** (`net10.0-windows`, framework-dependent on the .NET 10 Desktop
  Runtime, no packages; D2). v1.0 scope is the brief's: the bypass toggle, and check /
  download / apply update through the updater library.
- **Bypass toggle semantics:** the menu item reads "LibreSpatial enabled" and is checked when
  `config.json` has `bypass: false`. Unchecking it sets `bypass: true`: our stage is skipped
  and the displaced effect keeps running, so the device sounds exactly as before install. A
  fresh install starts enabled. Schema and write rules: `docs/PLATFORM.md` §5.1.
- Later milestones grow it into a settings window in the same framework: endpoint list with
  per-endpoint state, HRTF picker, EQ editor (biquad + import), 4 presets (Neutral / Cinema /
  Game / Music-upmix), CPU + latency readout, spatial preview player with a draggable 3D
  source.
- Conflict detection the UI must refuse to double-process: `PKEY_AudioEndpoint_Disable_SysFx`
  off ("Enable audio enhancements"), another spatialiser active on the endpoint, exclusive-mode
  and ASIO apps (documented as out of reach), Bluetooth endpoints with their own DSP.
- Local-first: no sign-in, opt-in update check, no telemetry by default.

## 7. Component map

```
core/            (C++20, no OS deps)   DSP stages, .oshr loading, EQ, limiter
apo/             (C++ COM)             sAPO shell: IAudioProcessingObject(+RT,+Config,
                                       +IAudioSystemEffects: open, audit A1), chaining, fail-safe
app/             (C#, WinForms)        updater library + CLI, tray; later UI, endpoint watcher, preview player
installer/       (PowerShell; WiX)     probe, save originals, register, verify, restore; MSI wraps the script
tools/                                 hrtf-convert, eq-gen, licence-gate
```

## 8. Test & quality bar

Objective thresholds are frozen in `docs/EVALUATION.md` before implementation and may only
change with a recorded reason. Summary: bit-exact bypass; ≤ 192 frames added latency (D10);
|ILD| ≤ 0.5 dB / |ITD| ≤ 1 sample symmetry; convolution correctness vs an **independently
written** offline renderer (v0.1's "reference shares `spatial-core`" was a
pass-by-construction bug — the reference must share no code with the engine); EQ
|error| ≤ 0.25 dB; spurs ≤ −90 dBFS; rear-notch depth ≥ 6 dB; true peak ≤ 0 dBTP; CPU ≤ 3 %.

Perceptual: n ≥ 12, loudness-matched to −23 LUFS ±0.1 LU after the limiter, balanced Latin
square, six attributes, conditions A = ours, B = commercial renderer as an opaque stimulus
only, C = plain stereo floor, **D = reverb-only control that must lose**. Pre-registered
primary endpoint: externalisation non-inferiority vs B, margin 10 points (0.5 SD).
KEMAR's ~65 dB measurement SNR disqualifies it as a numerical reference — correctness
tests use analytic/synthetic HRIRs.

## 9. Licence, provenance and data

- **Licence: Apache-2.0** for the whole project, with file-scoped notices for the BSD-3
  components (KissFFT in `core/vendor/`, libmysofa used by tooling only). Enforced by
  `tools/licence_gate.py`.
- **Own code only.** Every design decision traces to a published source — textbooks, AES
  standards, vendor-neutral platform documentation, public datasets — recorded next to the
  module that uses it. Nothing is taken from a shipped binary, string table, GUID set or
  database dump of another product.
- **Platform behaviour is documented, not inferred.** What the Windows audio engine expects
  from an effect in the endpoint chain — registration values, property layout, the rights
  needed to write them, how a displaced effect is loaded again — lives in
  [docs/PLATFORM.md](docs/PLATFORM.md), measured on a live machine and reproducible.
- **No third-party artefacts** are shipped: no binaries, icons or database dumps we did not
  build or licence. CI fails on denylisted licences and on any tracked binary above 1 MB.

### 9.1 Third-party data — audit result (v0.2)

| Dataset | Licence | In installer? |
|---|---|---|
| **SADIE II** (Univ. of York) | **Apache-2.0** | **Yes — default.** 20 subjects, 44.1/48/96 kHz, 15° grid, native SOFA |
| MIT KEMAR (Gardner & Martin 1994) | "provided without any usage restrictions… we request that you cite the authors" | Yes — fallback, 710 positions, −40°…+90°, 512-tap/44.1 kHz/16-bit, ~65 dB SNR |
| HUTUBS (TU Berlin) | CC BY 4.0 | Opt-in pack |
| CIPIC (UC Davis) | © 2001 Regents of UC; reproduction permitted incl. commercial; notice required | Opt-in pack |
| IRCAM Listen | CC BY 4.0 per record | Opt-in pack |
| 3D3A / Princeton | CC BY 4.0 | Opt-in pack |
| Neumann KU100 (TH Köln) | CC BY 3.0 | Opt-in pack |
| ARI (OeAW) | **CC BY-SA 4.0** — derived files inherit SA | Keep out of defaults |
| **SONICOM** (Imperial) | **"All rights reserved"** | **Never** |

Procedural/synthetic HRTF (our own maths: Woodworth ITD, spherical-head shadow,
pinna-notch model) is always available and carries no data licence at all.

### 9.2 Distribution & privacy
- Installer = WiX MSI; uninstall restores the saved `FxProperties` byte-for-byte and
  re-verifies. Endpoint detach is a tested acceptance criterion, not an afterthought.
- **Unsigned with explicit consent** for v1: the installer writes `DisableProtectedAudioDG = 1`,
  backs up the previous value, restores it on uninstall, and states the consequence (protected
  DRM playback may refuse the enhanced endpoint) before writing anything. An
  attestation-signed package is the M5 path that removes the switch entirely — see
  `docs/INSTALL.md` for the consent text and the known consequences.
- **Auto-update from GitHub releases only**: at most one unauthenticated `releases/latest`
  request per 24 h, SHA-256 verified, applied by the MSI behind a UAC prompt; no telemetry,
  no identifiers. Contract in `docs/DISTRIBUTION.md`.
- Device detection uses local names/IDs only; no cloud sync in v1.

## 10. Milestones

- **M0 — Skeleton (2 wk):** repo, licence/CI gates, `core/` interfaces + biquad + bypass,
  loopback harness, no audio yet. *(done — measured: 24/24 unit checks, harness 183× real
  time with a 0.0 null error and 0 added latency, 56,320 B working set, licence gate clean.)*
- **M1 — APO proof (3 wk):** EFX placement on one endpoint, chained; bypass bit-exact;
  installer/uninstaller round-trip; driver-reinstall recovery. **Gate: signed-vs-unsigned
  default decision.** *(shell done — `LibreSpatialApo.dll` builds against SDK 10.0.26100.0 and
  passes 17/17 activation checks without registering anything; installer probe verified on
  all 17 render endpoints of the dev machine. Remaining: live EFX insertion, round-trip,
  driver-reinstall recovery.)*
- **M2 — Binaural MVP (4 wk):** layout detect + convolution + procedural/SADIE/KEMAR,
  7.1→binaural, stereo upmix, limiter; §8 automated checks.
- **M3 — Profiles (3 wk):** device watcher, matching store, AutoEQ import,
  Cinema/Game/Music presets, UI, preview player.
- **M4 — Beta (3 wk):** listening panel, signed-package build target, docs, name
  review.

## 11. Decisions (resolved in v0.2) and what is still open

Resolved (v0.2, owner-confirmed): licence = Apache-2.0; default HRTF = SADIE II (Apache-2.0)
with MIT KEMAR fallback; core language = C++20; integration = R1 sAPO at EFX with SFX
fallback; distribution = win32 MSI (not Store — Store adds effect-lifecycle constraints that
do not fit an out-of-band APO); **signing = unsigned with explicit consent for v1**, signed
package as the M5 path; **scope = headphones and speakers** (§1.1); **individualisation
deferred to post-v1** (the 20 SADIE II subjects plus a by-ear picker); the platform notes in `docs/PLATFORM.md` are the single record of what the
engine expects from an effect.

Still open:
1. Final product name.
2. Whether the M5 signed build is the only paid convenience or the project stays free.
3. ARM64 in 1.x, or the release after.
