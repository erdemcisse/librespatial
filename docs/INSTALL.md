# Installing LibreSpatial

LibreSpatial is a Windows audio effect. Windows will only load an audio effect that is
**signed by Microsoft's driver-signing programme**, unless the machine-wide signature check
is switched off. A certificate and a hardware-submission cycle cost money and weeks per
release, so v1.0 ships **unsigned with your explicit consent**, and the installer shows you
exactly what that changes before it changes it. This page is the honest version of that
conversation, and the contract the MSI (work package WP5) and `installer/Install.ps1` (WP2)
are built and tested against. Owner decisions D1-D8 are recorded in `docs/STATUS.md`.

## Requirements

| | |
| --- | --- |
| OS | Windows 11 x64, build 22000 or newer (Windows 10 21H2+ also works) |
| Runtime | **.NET 10 Desktop Runtime (x64)** for the tray app (D2). The MSI checks for it and stops with a message and a download link when it is missing; it never installs a runtime itself. |
| Disk | measured from the first built MSI (WP5); no figure until then |
| Rights | administrator for install, repair, update and uninstall |
| Not supported | ARM64 in v1.0; exclusive-mode/ASIO apps; Bluetooth headsets that apply their own DSP |

## Which device and which slot (D6)

The MSI changes **one** output device: the **default output device at install time**. Other
devices are left untouched; adding them later is a tray feature after v1.0. The device is
passed to the elevated phase as the property `TARGET_ENDPOINT` (a device id):

- Set on the command line, it wins (deployment tools, tests).
- Otherwise the tray resolves the default output device as the signed-in user and passes it.
- When no interactive user started the install (for example a deployment service running as
  SYSTEM) and `TARGET_ENDPOINT` is not set, the install fails before any change, with a message
  naming the property.
- On an upgrade the package fills `TARGET_ENDPOINT` itself: Apply writes the device id into
  `HKLM\SOFTWARE\LibreSpatial` (`EndpointGuid`) and a registry search reads it back, so a
  self-update needs no property from the caller (review U2).

Repair, upgrade and uninstall use the device recorded in
`HKLM\SOFTWARE\LibreSpatial\OriginalAPO` at install time (`EndpointGuid` names the same device).

Every output device has five effect slots: **LFX, GFX, SFX, MFX, EFX**. The installer
picks the slot by trying, in this order, and stopping at the first one that already holds an
effect: **EFX (`…,7`) → MFX (`…,6`) → SFX (`…,5`) → LFX (`…,1`)**. Whatever was in that slot
becomes the *child* effect: our effect loads it and runs it after our own stage, so the
device's existing tuning is not lost. If no slot holds an effect, nothing is installed and
the MSI fails with a message (there is nothing to chain, and an empty slot is outside v1.0).

The install is **all or nothing**: if any step below fails, every change made so far is
undone before the MSI reports the failure, including every file, folder, ACL and registry
value the install created (the rollback column below).

## The consent screen (D5, verbatim text to implement)

> LibreSpatial is an unsigned audio effect. To load it, Windows requires that the audio-effect
> signature check be disabled on this PC (`DisableProtectedAudioDG = 1`).
>
> What this means: Windows will no longer verify the signature of *any* audio effect before
> loading it, and applications that require a protected audio path — some DRM-protected
> playback — may refuse to play through the affected output device.
>
> What this does not mean: it does not disable Windows security features elsewhere, and it
> does not let anyone install software without your action.
>
> Uninstalling LibreSpatial puts this setting back to the value it had before.
>
> [ ] I understand, install anyway

- **Who shows it:** the MSI, in its full user interface. The install button stays disabled
  until the box is ticked; ticking it sets `ACCEPT_UNSIGNED=1`.
- **Silent installs** (`/qn`, `/passive`) show no dialogs, so an administrator must pass
  `ACCEPT_UNSIGNED=1` on the command line. Without it a custom action ends the install as a
  *user exit* (exit code **1602**) before anything is written. A launch condition would end
  with 1603, which is why this is a custom action and not a launch condition.
- **Declining** in the dialog (cancel) ends with **1602** and changes nothing.
- **Record:** Apply (`Install.ps1`, implemented in WP2; WP5 passes the parameter) writes
  `ConsentUnsigned` (REG_SZ, UTC date, ISO 8601) under `HKLM\SOFTWARE\LibreSpatial` when the
  MSI calls it with `-AllowUnsigned`, which it does only with `ACCEPT_UNSIGNED=1`, that is after consent
  was given in the dialog or by an administrator's silent install. The updater passes
  `ACCEPT_UNSIGNED=1` only when that value exists, so an update never introduces a consent
  that nobody gave. Uninstall deletes the record with the rest.
- **A refused UAC prompt is not a decline:** it is reported as **1223**, never as 1602.

## What the MSI does, in order (R15-R17)

Each custom action (CA) that changes the machine is *deferred* (runs elevated, inside the
transaction) and has a *rollback* CA that Windows Installer runs if anything later in the
same transaction fails. `Install.ps1` holds the logic; the MSI only calls it with
`-BackupDir`, `-DllPath`, `-EndpointGuid` (from `TARGET_ENDPOINT`), the chosen slot, and
`-AllowUnsigned` (only when `ACCEPT_UNSIGNED=1`; without it Apply neither changes
`DisableProtectedAudioDG` nor writes `ConsentUnsigned`, so the MSI never calls Apply without
it). Rollback actions run in reverse order of their steps; where a rollback must restart
`audiosrv`, the restart is part of that rollback, not a separate one. WP5
confirms the WiX scheduling elements and the conditions' exact property expressions from
dated sources; the order, the conditions' meaning and the rollbacks below are the contract.

**Files in use.** Two things can hold our files open: the audio engine (the effect DLL, while
any stream on the device plays) and every signed-in user's tray. Windows Installer checks for
files in use before any deferred action runs, so stopping `audiosrv` inside the transaction is
too late on its own. Required outcome, checked by WP5 on a machine where the effect is loaded
and the tray is running in **two** signed-in sessions, in full UI and in `/passive /norestart`:
**install, upgrade, repair and uninstall end with exit 0, never 3010, never a reboot prompt,
and never a files-in-use or Restart Manager dialog** (such a dialog counts as a failure,
because one of its choices ends in 3010). The mechanism (for example, the tray registering with Restart
Manager and closing on request, and the effect DLL carrying its version in its file name so a
new version never overwrites a loaded file) is WP5's to prove from dated sources; any
mechanism that meets the outcome is acceptable.

### Fresh install (no earlier version present)

| # | Step | Condition | Rollback |
| --- | --- | --- | --- |
| 1 | Launch check: .NET 10 Desktop Runtime present | always | - |
| 2 | Consent dialog, or `ACCEPT_UNSIGNED=1` when silent (else 1602); resolve `TARGET_ENDPOINT` | always | - (nothing written yet) |
| 3 | Copy files to `%ProgramFiles%\LibreSpatial\`; write the tray autostart value `LibreSpatial` under `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Run` (both through Windows Installer's own tables) | always | Windows Installer removes them |
| 4 | **Apply**: back up the device's `FxProperties` into `%ProgramData%\LibreSpatial\backup\`; register the effect class; write our class ID into the chosen slot, and the slot's mode-set entry when it is absent; record the previous `DisableProtectedAudioDG` and set it to 1; create `config\config.json` if absent and `logs\`, with the ACLs in the files table; write `ConsentUnsigned` | not installed, not an upgrade | **Restore** (below), then **remove everything Apply created**: `%ProgramData%\LibreSpatial` (when Apply created it) and `HKLM\SOFTWARE\LibreSpatial`; then restart `audiosrv` |
| 5 | Restart `audiosrv` (sound drops for about two seconds; the script waits until the service reports Stopped before it starts it, and a failed start is an error) | as 4 | none of its own (the rollback of 4 restarts) |
| 6 | **Verify**: the device reports our class ID in the chosen slot. Failure fails the CA, which triggers the rollbacks of 3-5 | as 4 | - |
| 7 | Offer "Start LibreSpatial now" on the last dialog; it starts the tray from the user-interface phase, so it runs as the signed-in user, never elevated | full UI only | - |

### Uninstall

| # | Step | Condition | Rollback |
| --- | --- | --- | --- |
| 1 | **Restore** from the **newest** backup for the device (the state just before our latest Apply; see Repair): write its `FxProperties` values back; return `DisableProtectedAudioDG` to its recorded value (delete it if it was absent); remove the mode-set entry if Apply added it; unregister the effect class (both `AudioEngine\AudioProcessingObjects\{…}` and `Classes\CLSID\{…}`, whether or not the DLL still exists) | removing, **not** an upgrade | re-Apply from the recorded state |
| 2 | Restart `audiosrv`, which also unloads the effect DLL | as 1 | restart again |
| 3 | **Verify restored**: the device's `FxProperties` matches that backup value by value. A mismatch fails the uninstall and rolls it back | as 1 | - |
| 4 | Remove the program files and the autostart value | always | Windows Installer restores them |
| 5 | **Purge** (D7): delete `%ProgramData%\LibreSpatial` (backups included) and `HKLM\SOFTWARE\LibreSpatial`. It is the **last** deferred action, so nothing that can fail runs after it; it is a plain deferred action, not a commit action (commit actions are skipped when rollback is disabled by policy). It deletes reparse points (junctions, links) as entries and never follows them, so a user-planted link in `config\` cannot redirect the deletion | as 1 | none (nothing runs after it) |

### Upgrade (a newer version replaces an installed one, R16)

The package schedules the old product's removal at `afterInstallInitialize`
(`Schedule="afterInstallInitialize"`), so it runs before the new files are installed and a DLL
the audio engine still holds is never replaced in place. The earlier version's uninstall steps
1-3 and 5 are **skipped**, because the device should
keep its effect, its backup and the user's `config.json`. Only the files change:

| # | Step | Rollback |
| --- | --- | --- |
| 1 | Copy the new version's files next to the old ones; the effect DLL's file name carries the version, so nothing loaded is overwritten | Windows Installer removes them |
| 2 | Point the effect's registration at the new DLL, restart `audiosrv` (which unloads the old DLL and loads the new one), **Verify** as in install step 6 | point it back at the old DLL, restart again |
| 3 | Remove the old version's files, now that nothing holds them | Windows Installer restores them |

If the device's slot no longer holds our class ID at upgrade time (a driver update rewrote
it), the upgrade does not re-apply silently: Verify fails and the upgrade rolls back. The user
runs **Repair**.

### Repair (Apps → LibreSpatial → Modify → Repair)

| # | Step | Condition | Rollback |
| --- | --- | --- | --- |
| 1 | Windows Installer's own file and registry repair | always | its own |
| 2 | **Verify**; if our class ID is in place, stop here | always | - |
| 3 | The slot holds a vendor effect again (a driver or Windows update rewrote `FxProperties`): **Apply** with a **new** backup next to the old ones, restart `audiosrv`, Verify | step 2 found no class ID of ours | **Slot-only restore**: write back the slot values from that new backup and delete it; registration, `DisableProtectedAudioDG` and the install record stay as they were; restart `audiosrv` |

Apply refuses to run while any slot already holds our class ID, so a backup can never record
our own effect as the original. Uninstall restores the **newest** backup: after a driver
update, the driver's settings are the device's real state, and restoring an older backup
would undo the driver update. The byte-identical comparison below is therefore taken against
the state just before the latest Apply.

## Byte-identical uninstall: what is compared (R1)

Taken before install (and again before any Repair that re-applies) and after uninstall.
Every row must match; the comparison is the command shown.

| # | What | Before | After uninstall | Compared with |
| --- | --- | --- | --- | --- |
| 1 | `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render\<device>\FxProperties` of the installed device | exported | exported | `reg export <key> <file> /y`, then `fc /b` of the two files |
| 2 | The value `DisableProtectedAudioDG` under `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio` (only this value: Windows may change others in that key by itself) | recorded | equal | `reg query <key> /v DisableProtectedAudioDG`: same output, or exit 1 both times |
| 3 | `HKLM\SOFTWARE\LibreSpatial` | absent | absent | `reg query` exits 1 |
| 4 | `HKLM\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects\{7F3C1A52-…}` | absent | absent | `reg query` exits 1 |
| 5 | `HKLM\SOFTWARE\Classes\CLSID\{7F3C1A52-…}` | absent | absent | `reg query` exits 1 |
| 6 | `%ProgramFiles%\LibreSpatial` | absent | absent | `Test-Path` is False |
| 7 | `%ProgramData%\LibreSpatial` (and with it every ACL the install granted) | absent | absent | `Test-Path` is False |
| 8 | The effect's fallback log `librespatial-apo.log`, in the folder `GetTempPathW` returns for the audio engine's account. WP8 measures that folder on this machine (audit item A3 may also move the log) and writes the measured path here | absent | absent | `Test-Path` on the measured path is False |
| 9 | The tray autostart value `LibreSpatial` under `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Run` | absent | absent | `reg query <key> /v LibreSpatial` exits 1 |
| 10 | `audiosrv` status and start type | recorded | equal | `Get-Service audiosrv \| Select Status, StartType` |
| 11 | The product's entry in Apps / Programs and Features | absent | absent | `Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*' \| Where-Object DisplayName -eq 'LibreSpatial'` returns nothing |

**Excluded on purpose, by name:** registry key last-write times (a restore rewrites the same
bytes, which changes the timestamp but not the state); Windows Installer's own bookkeeping
(the cached package under `%SystemRoot%\Installer`, its logs, its rollback records); event
log entries; Prefetch; and each user's `%LOCALAPPDATA%\LibreSpatial` (per-user updater data,
which an elevated uninstall cannot reach for every profile; documented, not compared).

Anything a later change makes the install touch must be added to this table in the same
change, with its comparison command.

## Developer / manual install

The MSI wraps the same script, so you can run it yourself while developing:

```powershell
# 1. see what is there (no writes, all endpoints)
powershell -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Probe

# 2. dry run for one endpoint: prints every write it would perform
powershell -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Apply `
    -Slot EFX -EndpointGuid '{0.0.0.00000000}.{your-endpoint-guid}' -AllowUnsigned

# 3. do it
powershell -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Apply `
    -Slot EFX -EndpointGuid '{0.0.0.00000000}.{your-endpoint-guid}' -AllowUnsigned -Apply

# 4. check that the endpoint really points at us
powershell -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Verify `
    -EndpointGuid '{0.0.0.00000000}.{your-endpoint-guid}'

# 5. put everything back exactly as it was
powershell -ExecutionPolicy Bypass -File installer\Install.ps1 -Action Restore `
    -EndpointGuid '{0.0.0.00000000}.{your-endpoint-guid}' -Apply
```

Every action is a dry run unless `-Apply` is passed. Without `-EndpointGuid` (or the
`TARGET_ENDPOINT` environment variable) Apply targets the **default output device**, exactly
as the MSI does. The slot is chosen by the ladder above — EFX, then MFX, SFX, LFX — and Apply
**refuses** when none of those slots holds an effect: an empty device cannot be installed
into. `-Slot` pins a single slot for tests; `-EndpointGuid` pins one device and accepts both
`{guid}` and the device-id form `{0.0.0.00000000}.{guid}`. Apply refuses on an endpoint where
any slot already holds our CLSID, before it writes anything. `-Action Restore` prefers the JSON
backup; if it is missing or holds no slot values it parses the `.reg` export and writes the
values back itself (`reg import` is refused by the key), which is why both are written. Apply
records the previous `DisableProtectedAudioDG` value under `HKLM\SOFTWARE\LibreSpatial` on the
first install, and Restore always returns it to that value, with or without `-AllowUnsigned`.
The script installs the DLL under its versioned file name (`LibreSpatialApo-<version>.dll`), so
an upgrade never overwrites the file a running audio engine may still hold.

## Files, folders and who may write them (R9, D7)

| Path | Contents | Writable by |
| --- | --- | --- |
| `%ProgramFiles%\LibreSpatial\` | effect DLL, tray app, updater (`osupdate.exe` and its files, `LibreSpatial.Updater.dll`) | Administrators, SYSTEM |
| `%ProgramData%\LibreSpatial\backup\<device>\<timestamp>\` | `FxProperties` backup (JSON + `.reg`); each Apply adds a new timestamped folder and never overwrites one | **Administrators, SYSTEM only**: Restore writes these values into the audio registry elevated, so no standard user may change them |
| `%ProgramData%\LibreSpatial\config\` | `config.json` (schema: `docs/PLATFORM.md` §5.1) and, only during a write, `config.json.tmp` | Users may create and modify files here (the tray runs as the user and replaces the file atomically); nothing else is ever stored in this folder. Elevated code (Apply, Repair, Purge) never follows a reparse point inside it: it checks for one before creating the file or setting an ACL, and deletes links as entries |
| `%ProgramData%\LibreSpatial\hrtf\` | optional on-disk HRTF sets, one `<set>-<rate>.oshr` per rate. **v1.0 installs none and creates no such folder**: the effect builds the procedural set in memory and logs `set file` only when it reads one. A set placed here by hand must be readable by Local Service (the audio engine's account) — `icacls <folder> /grant *S-1-5-19:(OI)(CI)(RX)` — or the stage logs `set file denied (win32 5)` and runs the built-in set | Administrators, SYSTEM |
| `%ProgramData%\LibreSpatial\logs\` | the effect's log. The resolver tries this folder, then `%SystemRoot%\Temp`, then the loader's `%TEMP%`; when every candidate is refused the line goes to `%TEMP%\librespatial-apo.log` and quotes each candidate's verdict | Local Service (the audio engine's account), Administrators, SYSTEM |
| `HKLM\SOFTWARE\LibreSpatial` | install record: previous `DisableProtectedAudioDG`, `OriginalAPO` (one value per device), `ConsentUnsigned` | Administrators, SYSTEM |

## Known consequences of an unsigned install

Say these out loud before someone discovers them:

- **SmartScreen** shows "Windows protected your PC" on the download. *More info → Run anyway.*
  A signed build removes this; see `SPEC.md` §9.5.
- **Antivirus heuristics** occasionally flag unsigned audio effects. The build is reproducible
  from the tagged source; `SHA256SUMS.txt` is published with every release.
- **Driver or Windows updates** can rewrite `FxProperties` and silently unload the effect.
  Run **Repair** from Apps → LibreSpatial → Modify.
- **`audiosrv` restart** on install, update, repair and uninstall: a ~2 s audio gap.
- **Protected content** may refuse to play on the enhanced endpoint. There is no bypass for
  that; it is the same trade every unsigned audio effect on Windows makes.

## Updating

The app checks the project's GitHub releases at most once per 24 hours (and only when you
allow it), verifies the MSI against the published SHA-256, and hands it to Windows Installer
after your click, with a UAC prompt. The protocol, including what happens on a corrupt
download or a rate-limited API, is in [`DISTRIBUTION.md`](DISTRIBUTION.md).

## Uninstalling

`Settings → Apps → LibreSpatial → Uninstall` runs the uninstall table above: it restores the
newest backed-up `FxProperties`, returns `DisableProtectedAudioDG` to its previous value,
removes the class registration, restarts `audiosrv`, removes the program files, then deletes
`%ProgramData%\LibreSpatial` **including the backups** and `HKLM\SOFTWARE\LibreSpatial` (D7).
Nothing is kept for a later reinstall; a reinstall takes a fresh backup.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| No sound on the endpoint | `-Action Verify`; confirm `DisableProtectedAudioDG = 1`; restart `audiosrv` |
| Effect loads but nothing changes | another spatialiser is active on the endpoint, or *Enable audio enhancements* is off (`PKEY_AudioEndpoint_Disable_SysFx`) |
| Sound is quieter than before | loudness-matched output is intentional; check the limiter is not engaged, then compare at the same LUFS |
| Installer says access denied | the `MMDevices` key is owned by `TrustedInstaller`; values can be written by admins, but creating `FxProperties` needs ownership — run the installer elevated, and if the key is missing, let Windows create it by playing audio once on that endpoint first |

## Not yet proven on a real machine

Everything above is implemented in `installer/Install.ps1` and exercised offline by
`tests/installer_check.ps1` (109 assertions, no registry writes, no elevation). The following
needs the owner's go-ahead, elevation and a live device, so it has no evidence row yet:

| Step | Why it is open |
| --- | --- |
| MSI install, upgrade and uninstall round trip | the package builds but has never been installed; the compare table earlier in this file is the script for that run |
| Effect active inside the audio engine | apply, stream, the log line `child lock ok`, then restore (item WP7) |
| Slot ladder on this machine | the default device reports every slot empty, so Apply refuses by design; proving the ladder needs a device that already holds a vendor effect |
| Update hand-off against a real release | the tray's update path is covered by self-tests; the first tagged release is the live proof |

A live run leaves the installer's log lines, the backup folders and the `OriginalAPO` values
behind as evidence; `docs/STATUS.md` carries one ledger row per command actually run.
