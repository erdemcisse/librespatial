# LibreSpatial

[![CI](https://github.com/erdemcisse/librespatial/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/erdemcisse/librespatial/actions/workflows/ci.yml)
[![License: Apache-2.0](https://img.shields.io/github/license/erdemcisse/librespatial)](LICENSE)
![Platform: Windows 10/11 x64](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-blue)
![.NET 10](https://img.shields.io/badge/.NET-10-512BD4)

A system-wide spatial-audio and headphone-correction engine for Windows: stereo and
multichannel become binaural through a real HRTF, any pair of headphones gets a correction
curve picked by device name or USB ID, and the whole thing sits in the audio engine so every
player benefits — the same slot commercial "sound enhancer" packages occupy.

Open source under Apache-2.0, with no proprietary data in the repository and nothing that
requires a licence key, an account, or a phone-home.

**Status: M0 complete, M1 shell complete, live insertion proven at the chain level** — the
effect loads inside the audio engine with playback intact (`docs/STATUS.md`, ledger rows 6–8).
Build, 5/5 C++ checks, 21/21 updater checks and both repository gates are green on this
machine; the remaining work is the uninstall round-trip, the tray app, the MSI and the release
proof. Continuing work? Read [`PROMPT.md`](PROMPT.md) and [`docs/STATUS.md`](docs/STATUS.md)
first — they are the handover.

## What is here

| Path | Runs in | What it does | State |
| --- | --- | --- | --- |
| `core/` | anywhere | Partitioned convolution, RBJ biquads, FFT, `.oshr` profile format | built, 24/24 unit checks |
| `harness/` | dev | Null test, latency index, real-time factor, memory | built, 183× real time |
| `apo/` | `audiodg.exe` | COM shell, format negotiation, chaining, fail-safe bypass | built (32 KB DLL), 17/17 activation checks |
| `installer/` | admin shell | Probe slots, back up originals, register, restart `audiosrv`, restore | built, dry run verified on 17 endpoints |
| `tools/hrtf-convert.py` | dev | KEMAR `.dat` / SOFA → `.oshr`, with provenance metadata | built, self-test + C++ interop |
| `tools/licence_gate.py` | CI | Blocks copyleft/proprietary payloads and untracked binaries | built, 31 files, 0 findings |
| `app/` | user session | Endpoint list, EQ editor, preview, tray | M3 |

`SPEC.md` is the specification; `docs/ARCHITECTURE.md` the runtime design; `docs/EVALUATION.md`
the frozen accept/reject thresholds; `docs/DATA.md` and `NOTICE` the provenance rules.

## Build and verify

Needs CMake ≥ 3.21 and Visual Studio 2022 (MSVC). Everything except the APO builds with
the C++ toolchain alone.

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
python tools/licence_gate.py .
```

The APO shell needs the Windows SDK APO headers (present in the SDK's `um` folder) and is
opt-in:

```bat
cmake -S . -B build-apo -G "Visual Studio 17 2022" -A x64 -DBUILD_APO=ON
cmake --build build-apo --config Release
build-apo\Release\os_apo_smoke.exe build-apo\Release\LibreSpatialApo.dll
```

Installing it on an endpoint is a separate, explicit step:

```powershell
# read-only: shows the APO CLSID in every slot of every render endpoint
powershell -File installer\Install.ps1 -Action Probe
# writes, after backing up every value it replaces
powershell -File installer\Install.ps1 -Action Apply -EndpointName "Headphones" -Apply
powershell -File installer\Install.ps1 -Action Restore -Apply
```

## Measured on the development machine

| Check | Result |
| --- | --- |
| Convolution vs an independently written naive DFT convolution | −132.2 dBFS relative error |
| Added latency of the convolver | 0 frames (latency index 165 matches the expected 165) |
| Real-time factor, 128-frame blocks, 512-tap IR | 183.1× |
| Cost per frame | 113.8 ns (≈ 0.5 % of one core at 48 kHz stereo) |
| Working memory | 56,320 bytes |
| Unit checks | 24/24 pass |
| APO activation checks | 17/17 pass |
| `ctest` | 3/3 pass with `-DBUILD_APO=ON` (2/2 without) |
| Licence gate | 31 files, 0 findings |

## What this cannot do

- Exclusive-mode and ASIO players bypass the audio engine entirely; so does anything with
  "secure audio path" enabled.
- Bitstreamed formats (compressed surround over S/PDIF or HDMI) never reach an APO.
- Bluetooth headphones apply their own DSP after Windows hands the stream over. Spatial
  rendering can be inaudible there unless the headset's own processing is off.
- Third-party `FxProperties` edits are unsupported by Microsoft and are reverted by audio
  driver reinstalls and some Windows upgrades. `Install.ps1 -Action Verify` reports drift
  instead of pretending the install stuck.
- An unsigned APO loads only on machines where the signature check is off; shipping to
  strangers needs a signed driver package (M4).

## Licence rules, in one paragraph

Apache-2.0 for everything in this repository. Data that ships (default HRTF set, correction
curves) must be permissively licensed and attributed in `NOTICE`; datasets under
"all rights reserved" are never redistributed. Every default ships with its licence record in `NOTICE`. See
`LICENSING.md` and `docs/DATA.md`.

**Using LibreSpatial in your own project, commercial or not:** you may, under Apache-2.0.
Keep the `LICENSE` and `NOTICE` files with what you distribute (they credit this project),
keep the copyright notices in the source files, and mark the files you changed.
