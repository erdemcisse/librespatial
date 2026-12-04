# `apo/` — the Windows audio processing object

This directory holds the COM shell that audiodg.exe loads. It is **not built by default**:
the build needs the Windows Driver Kit for `audioenginebaseapo.h` and
`baseaudioprocessingobject.h`.

```powershell
# once the WDK is installed
cmake -S . -B build -A x64 -DBUILD_APO=ON
cmake --build build --config Release
```

## What the shell has to do (M1 acceptance)

1. **Register** under `HKLM\SOFTWARE\Classes\CLSID\{our-guid}\InprocServer32` and
   `HKLM\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects\{our-guid}`.
2. **Chain**: create the CLSID saved by the installer, hand it the same media types; run our
   stage first, then the displaced effect on our output (`docs/ARCHITECTURE.md` §4).
3. **Negotiate honestly** in `IsInputFormatSupported` / `IsOutputFormatSupported`:
   float32, endpoint rate, 1/2/4/6/8 channels. Anything else: unsupported.
4. **Lock** in `LockForProcess`: load `%ProgramData%\LibreSpatial\config.json`, the matching
   `.oshr`, and the device profile; size the convolver and EQ; allocate the scratch arena.
   If any of that fails, fall back to the procedural HRTF, then to bypass.
5. **Process** in `APOProcess` with zero allocation, zero locks, zero IO, and never
   change the channel count: binaural goes into channels 0/1 of the output buffer, the
   remaining channels are zeroed, and the framework's own downmix passes L/R through.
6. **Degrade**: `FailOver()` switches the session to bypass so the rest of the stream is a
   `memcpy`, and records one event for the deferred logger.

## Files

| File | Purpose |
|---|---|
| `include/chain_apo.h` | interface surface and session state |
| `src/chain_apo.cpp` | implementation (M1) |
| `src/dllmain.cpp` | `DllGetClassObject`, `DllRegisterServer`, `DllUnregisterServer` |
| `installer/Install.ps1` | probe → save originals → register → restart `audiosrv` → verify → rollback |

## Licensing note

`baseaudioprocessingobject.h` comes from the Windows SDK under its own terms and is
listed in `NOTICE`. Everything else here is Apache-2.0: the shell implements the documented
interfaces directly instead of building on a sample base class.

## Testing without a signed driver

Test-signing or `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio\DisableProtectedAudioDG=1`
is what makes an unsigned APO load; that is an explicit, reversible installer option, not a
default. The decision to ship 1.0 that way (versus an attestation-signed package) is the M1
gate described in `SPEC.md §11`.
