---
name: msi-package
description: Build the MSI that installs the effect DLL, writes the endpoint slot with a backup, and on uninstall returns the machine to its byte-identical original state. Lists the facts that must be researched first and the definition of byte-identical.
---

# MSI package

Brief (PROMPT.md): WiX; custom actions stop `audiosrv`, replace the DLL, restore the saved
effect properties, start `audiosrv`; install then uninstall returns the machine to its
byte-identical original state. Contracts: `docs/INSTALL.md`, `docs/DISTRIBUTION.md`
sections 1-2 and 6.

## Research before building (no facts from memory)

Each item gets a dated source in `docs/STATUS.md` before code depends on it:

- Which WiX version to pin, and its licence terms. Decision D1 settles *how*: one version in
  the repo-local dotnet tool manifest, restored with `dotnet tool restore` on this machine and
  in CI, and listed in `LICENSING.md` "Build-time tools". Still to research: the current
  supported version and its terms, from dated sources.
- How a deferred, elevated custom action runs PowerShell (or a small native/.NET action) and
  how rollback actions are declared, so a failed install leaves the slot restored.
- `ProductVersion` limits (`MAJOR.MINOR.BUILD`; MAJOR and MINOR <= 255, BUILD <= 65 535; the beta encoding in DISTRIBUTION.md §2 depends on BUILD) and the
  upgrade code / major-upgrade rules the v0.1.0 -> v0.1.1 proof relies on.

## Reuse, do not duplicate

The registry logic already exists and is tested: `installer/Install.ps1` (Apply / Restore /
Verify) and `tests/installer_check.ps1`. The MSI should call it (or a library extracted from it)
rather than re-encode slot writes in installer tables. Its rules are in the
`installer-change` skill.

Things the script does today that an MSI must change:

- Backups default to the repository's `build\apo-backup`. The MSI passes `-BackupDir`
  pointing at `%ProgramData%\LibreSpatial\backup\`, which must be Administrators/SYSTEM
  only (`INSTALL.md`, "Files, folders and who may write them"); WP2 changes the script.
- The DLL path defaults to the build tree; the MSI passes `-DllPath` to its installed copy.
- `Remove-Item` on `HKLM\SOFTWARE\LibreSpatial` can be refused and abort before the `audiosrv`
  restart (STATUS row 35). Fix it in the script before wrapping it.

## Byte-identical, sequences and consent: the contract

All three are settled in `docs/INSTALL.md` (WP1, decisions D5-D7); build and test against it,
do not keep a second copy here:

- **Byte-identical:** the 11-row table "Byte-identical uninstall: what is compared", each row
  with its comparison command, and the named exclusions. Anything the MSI starts to touch is
  added to that table in the same change.
- **Sequences:** the install, uninstall, upgrade and repair tables, each custom action with its
  condition and rollback. WP5 confirms the WiX scheduling elements from dated sources; the
  order and conditions are fixed. Test rollback with a forced failure in each deferred action.
- **Consent:** the MSI dialog shows the verbatim text; silent installs need
  `ACCEPT_UNSIGNED=1`; decline → 1602 with nothing written; the `ConsentUnsigned` record.

A dry run of the byte comparison on the live machine follows the `live-apo-check` skill and
needs the owner's go-ahead.
