# Platform facts this implementation depends on

Everything below was established on this workstation and is what the code, the installer and the
tests are written against. It is recorded here so the work never needs to consult anything outside
this repository: if a claim here turns out to be wrong, the failure will show up in the acceptance
checks in `docs/EVALUATION.md` or in the live verification described at the end.

Nothing here is product-specific. It is the Windows audio model plus the handful of behaviours that
cost time to discover.

## 1. Endpoint effect model

Endpoints live under
`HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render\{endpoint-guid}`.
Each endpoint has a `Properties` subkey (friendly name, device instance) and, when it has an effect
chain, an `FxProperties` subkey.

| Value name | Meaning |
| --- | --- |
| `{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},1` / `,2` | legacy LFX / GFX slot |
| `{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},3` | "system effects" / endpoint descriptor GUID |
| `{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},5` / `,6` / `,7` | SFX / MFX / EFX slot |
| `{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},13` / `,14` / `,15` | composite effect lists seen on some endpoints (arrays) |
| `{d3993a3f-99c2-4402-b5ec-a92a0367664b},5` / `,6` | processing-mode set, REG_MULTI_SZ, normally `{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}` |
| `{9c119480-ddc2-4954-a150-5bd240d454ad},7` | opaque REG_BINARY blob that some drivers write next to EFX |
| `{b725f130-47ef-101a-a5f1-02608c9eebac},10` | human-readable chain description |

Rules the code relies on:

- If any of `,5`, `,6`, `,7` is present, the legacy `,1` and `,2` values are ignored by the engine.
- `,5`, `,6` and `,7` each hold one CLSID as a string; the composite keys `,13`-`,15` are the
  multi-string lists. This endpoint's `,5` was `REG_SZ` before any install (STATUS row 431). Source:
  the `PKEY_FX_StreamEffectClsid` and `PKEY_CompositeFX_StreamEffectClsid` property pages.
- Placement: SFX is per-stream and pre-mix (the only stage allowed to change the channel count);
  MFX is post-mix per mode; EFX is post-mix, after sample-rate conversion, before the limiter.
- `audiosrv` reads these values when it (re)builds the chain. `Restart-Service audiosrv` is the
  supported way to make a change take effect; `audiodg` is restarted with it.
- Device state as reported by `IMMDeviceEnumerator`: 1 = active, 4 = not present, 8 = unplugged.
  Non-active endpoints are not worth touching in a live check.
- Third-party edits here are not a supported Microsoft configuration: a driver reinstall or some
  Windows updates rewrite the key, so the installer must keep a byte-level backup and the MSI must
  restore it on uninstall.

Observed on this machine: 17 render endpoints, of which two are active with a real chain. The wired
test-display endpoint carries SFX `{C9453E73-8C5C-4463-9984-AF8BAB2F5447}` (a Windows mixer APO),
MFX `{13AB3EBD-137E-4903-9D89-60BE8277FD17}`, no EFX, and mode sets `,5`/`,6` set to
`{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}`. A Bluetooth endpoint carries only EFX
`{889C03C8-ABAD-4004-BF0A-BC7BB825E166}`. Every other endpoint was unplugged or not present.

## 2. Writing `FxProperties` from an installer

The key is owned by `NT AUTHORITY\SYSTEM` and its DACL grants administrators **SetValue and ReadKey
only**. Consequences, all measured:

- `Set-ItemProperty` and `New-ItemProperty` fail with "Requested registry access is not allowed"
  because they ask for `KEY_WRITE`.
- `reg.exe add` and `reg.exe import` fail the same way (they ask for `KEY_ALL_ACCESS`).
- `[Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($sub, ReadWriteSubTree, SetValue)` succeeds,
  and that handle can both `SetValue` and `DeleteValue`, including multi-string writes.
- `Set-Acl` succeeds (the DACL can be rewritten) but is unnecessary and changes machine state, so
  the installer does not use it.

Therefore every write to `FxProperties` goes through a helper that opens the key with exactly
`RegistryRights::SetValue`. `reg export` still works for backups because it only reads.

Two further traps:

- `RegistryKey.PSPath` is a provider path (`Microsoft.PowerShell.Core\Registry::HKEY_LOCAL_MACHINE\…`).
  Provider cmdlets (`Test-Path`, `Get-ItemProperty`) and the .NET registry API need different
  spellings (`HKLM:\…` and `HKEY_LOCAL_MACHINE\…` respectively), and mixing them up silently
  produces `$null` reads rather than an error. The install helpers normalise the prefix.
- `HKLM\SYSTEM\CurrentControlSet\Control\MMDevices\…` is **not** the same key. Writing there
  succeeds and changes nothing that the audio engine reads. Only the `SOFTWARE` path above matters.

`IPropertyStore`-based access to the same key (the CAPX route) needs the caller to be running as
SYSTEM or the endpoint owner; the installer therefore writes the values directly and restarts the
service.

## 3. Registering an APO

An APO is an in-process COM server plus a registration record. `RegisterAPO()` (exported from
`audioenginebaseapo.h`) writes the record under
`HKLM\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects\{clsid}` with FriendlyName, Copyright,
versions, `Flags`, connection limits, `u32MaxInstances` and `iidAPOInterfaceList`. It does **not**
write two things that matter:

- **`DllPath`** — audiodg loads the object through this value, not through COM registration.
- the standard `HKLM\SOFTWARE\Classes\CLSID\{clsid}` key, which hosts other than audiodg need.

So `DllRegisterServer` writes both itself and `DllUnregisterServer` removes them. Two details cost
a debugging round each:

- `GetModuleFileNameW(nullptr, …)` returns the **host** image. Inside `regsvr32` that is
  `regsvr32.exe`, so `DllPath` pointed at the wrong file and audiodg loaded nothing. The module path
  must come from `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, &some_function, …)`.
- `u32NumAPOInterfaces` must be 1 with `iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject)`.
  With 0, the object is created but never queried for the interface that would run it, and the
  failure is silent.
- `RegisterAPO` returns an error for a CLSID that is already registered, so re-registration
  (`regsvr32 /s` over an upgrade) has to `UnregisterAPO` first.

`regsvr32.exe /s <dll>` and `regsvr32.exe /s /u <dll>` are the registration entry points; the
installer verifies the resulting `DllPath` value immediately, because a silent `regsvr32` failure
otherwise only shows up as missing audio.

## 4. Chaining another APO

The design displaces the CLSID that already occupies a slot and runs it as a child. To do that the
displaced CLSID has to survive the overwrite: the installer writes
`HKLM\SOFTWARE\LibreSpatial\OriginalAPO\{endpoint-guid}` = `slot|clsid|backup-path` before it
changes `FxProperties`, and the APO reads it back in `Initialize`.

Loading the child:

- Audiodg reaches APOs through `DllPath`; some registered APOs (for example the audio-effect proxy
  on the Bluetooth endpoint) have **no** `HKLM\SOFTWARE\Classes\CLSID` entry at all, so
  `CoCreateInstance` alone is not enough. The loader reads `DllPath` from the AudioEngine record,
  `LoadLibraryExW(…, LOAD_WITH_ALTERED_SEARCH_PATH)`, and calls `DllGetClassObject`.
  `CoCreateInstance` remains as a fallback for APOs that are registered the normal way.
- The child must be initialised with the **same init block** audiodg passed to us. A child that is
  never initialised cannot lock and silently produces no effect.
- Latency is additive: `GetLatency` returns our own latency plus the child's, and the child's is
  fetched right after `Initialize`.
- The child needs its own `APO_CONNECTION_DESCRIPTOR` set for `LockForProcess` and its own
  `APO_CONNECTION_PROPERTY` structs for `APOProcess`; passing audiodg's input property as the
  child's output property is wrong because the struct carries the buffer pointer.
- The engine's processing period is about 10 ms (480 frames at 48 kHz), larger than the block
  the local stage is sized for. The child must run on every block regardless of size; an early
  return for "oversized" blocks silently removes the displaced effect while every log line
  still reads `child lock ok` (found in review 2026-12-04, covered by `os_chain_host`).
- Any child failure must leave the stream alive: log once, release the child and keep writing
  bit-exact passthrough. Audio must never stop because an optional effect could not start.

Two traps in this area:

- writing our own CLSID into the `OriginalAPO` record makes the APO instantiate itself as its own
  child, which recurses at lock time;
- the record must be written from the value that was in the slot, not from the value the installer
  is about to write.

## 5. Watching the user's bypass switch

The RT thread cannot open files, so the APO starts a plain thread when the chain locks, polls the
file's last-write time every 500 ms, parses one boolean, and publishes it through
`std::atomic<bool>`. The RT path reads the atomic only. The thread is joined in
`UnlockForProcess`, so no work outlives the stream.

### 5.1 The `config.json` contract (the only description; R22-R25)

**Location:** `%ProgramData%\LibreSpatial\config\config.json`. The `config\` folder is the only
part of `%ProgramData%\LibreSpatial` that standard users may write (the tray runs as the user);
backups and logs are not (see `INSTALL.md`, "Files, folders and who may write them"). The audio
engine's account (Local Service) can read it; no per-user path may ever appear here, because
audiodg cannot read `C:\Users\*`.

**Format:** UTF-8 without BOM, a single JSON object, **camelCase** keys, nothing else in it:

```json
{
  "schemaVersion": 1,
  "bypass": false
}
```

| Key | Type | Default | Written by | Read by |
| --- | --- | --- | --- | --- |
| `schemaVersion` | integer, `1` | `1` | the installer when it creates the file; the tray when it rewrites it | the tray (refuses a higher version than it knows and leaves the file alone) |
| `bypass` | `true` / `false` (JSON literals, never strings) | `false` | the tray (user toggle); the installer only when it creates the file | the APO |

- **What `bypass` means (R25).** `false`: our stage runs, then the displaced effect. `true`: our
  stage is skipped and the displaced effect still runs, so the device sounds exactly as it did
  before install. The tray menu item is **"LibreSpatial enabled"**, checked when `bypass` is
  `false`. A fresh install starts enabled (`bypass: false`), the same as the APO's own default
  when the file is missing or unreadable.
- **One writer per key, no other keys (R22).** Updater settings (`autoCheck`,
  `allowPrerelease`, `lastCheckUtc`, …) live only in the user's `settings.json`
  (`DISTRIBUTION.md` §5). Install facts (device, slot, displaced effect) live only in
  `HKLM\SOFTWARE\LibreSpatial`, which users cannot write. The installer **never overwrites an
  existing file**, so upgrade and repair keep the user's choice.
- **Casing and types (R23).** Writers must set a camelCase naming policy explicitly
  (`System.Text.Json` writes PascalCase by default, and the APO's parser is case-sensitive). A
  test serialises the tray's model and feeds the bytes to the APO's parser (`os_chain_unit`).
- **Concurrent access (R24).** Writers write `config.json.tmp` in the same folder and replace
  the target with **`File.Replace` only** (the replace-file system call), retrying up to 3 times
  50 ms apart when the reader holds the file. A plain move with overwrite
  (`File.Move(…, overwrite: true)`, `MoveFileEx` with replace-existing) is not allowed here: it
  generally fails with access denied while any handle is open on the target, even one that
  shares delete access. The APO opens the file for reading with read, write **and delete**
  sharing, so a replace never fails because of it, and reads it whole. When the file is missing,
  partial or does not parse, the APO keeps its previous value **and tries again on the next
  poll**: it records the file's last-write time only after a successful parse, so a failed
  read is never mistaken for "already seen". Because the file holds exactly the two keys above,
  the parser's "first `"bypass"` key" rule cannot be fooled by a string value; the tray never
  writes any other content.
- **Missing file.** `File.Replace` needs an existing target. When `config.json` is absent (a
  user may delete it), the tray writes the temp file and moves it into place **without**
  overwrite; if that move fails because the file has appeared meanwhile, it falls back to
  `File.Replace`. The APO treats a missing file as "keep the previous value".

**Where the code does not match this yet:**

| Contract | Today | Owner |
| --- | --- | --- |
| Path `config\config.json` | fixed 2026-12-04: the APO reads `%ProgramData%\LibreSpatial\config\config.json` (`ConfigPath`, `apo/src/chain_apo.cpp:106-113`; `apo/README.md` describes the same path) | WP8 |
| Read with delete sharing | `std::ifstream`, which does not share delete access | WP8 |
| Last-write time recorded only after a successful parse | `PollConfig` records it before opening the file, so a failed open or parse loses that change until the file is written again | WP8 |
| Installer creates the file only when absent, `bypass: false`, two keys | rewritten on every Apply with `bypass: true` and updater fields; Users get modify on the whole tree | WP2 |
| Tray writer with `File.Replace` | no tray yet; the updater's own `settings.json` writer uses `File.Move` with overwrite (`UpdaterStore.cs`), which is fine for a per-user file nobody else holds open | WP4 |

## 6. Live evidence collected during step 1

- `Install.ps1 -Action Probe` runs unelevated and exits 0; it lists every render endpoint with the
  CLSID in each slot and reports whether the signature check is active.
- With the APO written into the SFX slot of the active test-display endpoint and `audiosrv` restarted,
  `tasklist /m LibreSpatialApo.dll` showed `audiodg.exe` hosting the DLL — the chain reached our
  object. `Restart-Service audiosrv` was the only trigger needed.
- The tone used for the live check is deliberately quiet: 0.002 amplitude (about -54 dBFS), and the
  loopback captures it back at `peak_dbfs=-53.98`, so the check neither disturbs the room nor hides
  attenuation.
- Self-tests keep their lines out of the live log by redirecting `ProgramData`: ctest sets it to
  `build-apo\test-programdata` for every test that loads the shipped DLL, because
  `LIBRESPATIAL_LOG_DIR` is compiled out of a shipped build; test-build binaries also honour
  that variable and log to `build-apo\test-logs`. Before either existed they wrote
  `child lock ok` into the live log. `tests/live_log_check.py` proves the suite leaves the
  live file byte-identical. Read the live log by audiodg's PID.
- The log at `%ProgramData%\LibreSpatial\logs\apo.log` is UTF-8 on purpose so `Select-String` and
  `grep` can read it; it records chain resolution, child creation and the latency it reported.

## 7. What still needs to be proven

- That `Initialize` receives an `APOInitSystemEffects2` block whose `pDeviceCollection` names the
  endpoint, so the displaced CLSID can be resolved from the device rather than only from the
  installer's record. The log line `Initialize size=… data=yes` is the probe for this.
- That the displaced Windows mixer APO still runs after being locked as a child inside our chain,
  which is the difference between "our APO is loaded" and "the effect chain reaches the previous effect".
- Byte-identical restore of `FxProperties` after an MSI install/uninstall pair.
