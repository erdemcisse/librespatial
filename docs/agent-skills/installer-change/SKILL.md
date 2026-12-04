---
name: installer-change
description: Change installer/Install.ps1 or any code that writes the endpoint registry, the signature-check value or the LibreSpatial state key. Covers the registry access rules, the path-form traps, backup and restore semantics, and the offline test.
---

# Changing the endpoint installer

Contract: `docs/PLATFORM.md` section 2, `docs/INSTALL.md`. Live runs: `live-apo-check`.

## Registry rules that were measured, not assumed

- `FxProperties` grants administrators SetValue and ReadKey only. `Set-ItemProperty`,
  `New-ItemProperty`, `reg add` and `reg import` are refused. Every write goes through
  `Open-WriteKey`, which opens the key with exactly `RegistryRights::SetValue`; the same handle
  deletes values and writes multi-strings.
- Three spellings of one key: `HKLM:\…` (provider cmdlets), `HKEY_LOCAL_MACHINE\…` (reg.exe),
  and the provider path `Microsoft.PowerShell.Core\Registry::HKEY_LOCAL_MACHINE\…` from
  `.PSPath`. Mixing them returns `$null` instead of failing. `Open-WriteKey` must hand
  `OpenSubKey` a bare `SOFTWARE\…` name: the capture from `HKLM:\…` starts with `:\` and must be
  trimmed (the bug fixed 2026-12-04).
- `HKLM\SYSTEM\CurrentControlSet\Control\MMDevices\…` is not the key the engine reads.
- Deleting the empty `HKLM\SOFTWARE\LibreSpatial` with `Remove-Item` was refused while
  `reg delete` worked (STATUS row 35). Any cleanup that can fail must not skip the final
  `audiosrv` restart: put the restart in a `finally`.
- Under strict mode, start `regsvr32` with `Start-Process -PassThru -Wait` and read `.ExitCode`.

## Semantics to preserve

- Every action is a dry run unless `-Apply` is passed.
- `-EndpointGuid` accepts `{guid}` and `{0.0.0.00000000}.{guid}`.
- Apply refuses when any slot of a target already holds our CLSID (otherwise the backup records
  our own CLSID as the original).
- The value that was in the slot is captured **before** the overwrite and written to
  `OriginalAPO` - never our own CLSID.
- The previous `DisableProtectedAudioDG` is recorded once (`PreviousDisableProtectedAudioDG`,
  `absent` or the DWORD) and Restore always returns it, with or without `-AllowUnsigned`.
- Restore replays the JSON backup; if it holds no slot values it parses the `.reg` export.
  A value that was absent before must be absent after (slots and the mode set).
- The acceptance bar is a byte-identical `reg export` of `FxProperties` against the baseline.

## Test

`tests/installer_check.ps1` (ctest `os_installer_check`) parses the script, loads its functions
without running the action switch, and checks the pure helpers against a synthetic UTF-16 export.
Extend it for every helper you add or fix; it needs no elevation and writes nothing.
