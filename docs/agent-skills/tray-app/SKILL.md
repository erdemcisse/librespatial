---
name: tray-app
description: Build the WinForms tray application (net10.0-windows, no packages) that toggles bypass through config.json and drives the updater library. Covers the config contract with the APO, file-write rules, elevation boundaries and how to test without a desktop session.
---

# Tray application

Brief (PROMPT.md): WinForms, `net10.0-windows`, **no NuGet packages**, reads
`%ProgramData%\LibreSpatial\config\config.json`, calls the updater library for check / download /
apply, tray toggle = bypass. Contracts: `docs/ARCHITECTURE.md`, `docs/DISTRIBUTION.md`
sections 4-5, `docs/INSTALL.md` (consent text, files and ACLs), `docs/PLATFORM.md` section 5.

## Settled by WP1 (2026-12-04)

The open questions this skill used to list are answered in the contracts; read them, do not
re-decide them:

- `config.json` location, keys, casing, writer per key, install default and toggle meaning:
  `docs/PLATFORM.md` §5.1. It holds only `schemaVersion` and `bypass`; updater settings live
  only in `settings.json` (`docs/DISTRIBUTION.md` §5); install facts live only in
  `HKLM\SOFTWARE\LibreSpatial`.
- The installer creates the file only when it is absent, so it never overrides the toggle.
- Updates are handed off to a helper copy of the updater CLI, and the tray exits
  (`DISTRIBUTION.md` §4, "Hand-off, not wait"). The helper waits on msiexec, writes
  `result.json`, and starts the tray again; the tray reports exit codes 0 / 3010 / 1602 / 1223
  from that file as listed there.

## The config contract with the APO (summary; §5.1 wins)

- The APO's scanner (`ParseBypassFlag` in `apo/src/chain_apo.cpp`) finds the first `"bypass"`
  key and accepts the literal `true` or `false`. Write exactly the two keys, camelCase, with an
  explicit naming policy: `System.Text.Json` writes PascalCase by default.
- UTF-8 **without** BOM.
- Write `config.json.tmp` in the same folder, then `File.Replace`, retrying up to 3 times 50 ms
  apart. A file the APO cannot parse keeps its previous state.
- Refuse to rewrite a file whose `schemaVersion` is higher than the tray knows.
- Only the `config\` folder is user-writable; if the write fails, show it and never pretend
  the toggle worked.
- Add the round-trip test: serialise the tray's model and feed the bytes to the APO's parser
  (`os_chain_unit`).

## Updater integration

Use the existing library, do not re-implement it: `ReleaseFeed` (check, ETag, 24 h gate,
`force` for the manual button), `PackageDownloader` (size + SHA-256 against `SHA256SUMS.txt`),
`UpdateInstaller` with `IProcessLauncher` (msiexec with UAC). `IClock` and `IProcessLauncher`
exist so the tray logic is testable without a network or an installer.

- Nothing in the tray elevates: Windows Installer raises its own UAC prompt when the helper
  starts msiexec.
- Announce the ~2 s audio gap (audiosrv restart) before apply, never during playback without
  asking.
- Repair is not a tray feature in v1.0 (SPEC.md §6 scope: toggle and update). Users run Repair
  from Apps → LibreSpatial → Modify (`INSTALL.md`).

## Testing without a desktop

Keep logic out of the form: a plain class owns the state (bypass, update state machine,
config IO) and is covered by a self-test runner in the style of
`app/LibreSpatial.Updater.Tests` (no packages, `--selftest`, exit code = failures). The form
only binds. Acceptance commands to add to STATUS.md:
`dotnet build app/LibreSpatial.Tray -c Release` (0 warnings) and the self-test run.
A manual smoke (tray icon appears, toggle flips `bypass` in the file within 1 s) is a ledger row
with the file contents before and after.
