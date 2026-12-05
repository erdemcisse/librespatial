# UI design plan

Owner decision **D11** (2026-12-04, `docs/STATUS.md`): the user interface is **planned from
now on** and **built close to release**, after the sound enhancement works and its tests pass.
This document is that plan. It decides structure, states and data flow, and it lists what the
owner still has to answer. It contains no screens and no code; mockups come at phase P1 below,
after the build gate.

Contracts this plan must not contradict: `SPEC.md` sections 1, 5 and 6, `docs/PLATFORM.md`
section 5.1 (`config.json`), `docs/DISTRIBUTION.md` sections 4-5 (updates and `settings.json`),
`docs/INSTALL.md` (who may write what), `docs/ARCHITECTURE.md` (real-time rules). If this plan
and a contract disagree, the contract wins and the disagreement is a finding.

## 1. When the UI gets built (the gate)

Planning work (this document, the schema and status-channel designs below) may happen at any
time. Building the settings window starts only when all of these are true and recorded in the
ledger:

1. **WP7 step 1 is green live**: the effect loads in the audio engine, the chain runs, the log
   shows `stage active`, and the bypass toggle changes the sound on a real stream.
2. **The objective gates O1-O10 in `docs/EVALUATION.md` pass** in CI or on this machine, with
   CPU (O10) measured inside the real engine.
3. **The M3 sound functions work offline and live**: headphone profiles and their matching,
   the four presets, and speaker mode, each with tests.
4. **The perceptual check for the milestone** (`docs/EVALUATION.md` perceptual family) has run
   once, so the presets the UI exposes are known to sound right.

Until then the UI is the v1.0 tray only (section 3). Nothing in this plan changes the APO or
the installer before the gate.

## 2. Principles

- **The sound is the product; the UI only steers it.** Every control maps to one parameter the
  engine already has and tests already cover. No control ships for a feature without its test.
- **Local-first** (`SPEC.md` section 6): no sign-in, no telemetry by default, update checks
  opt-in and at most daily.
- **Honest states.** "Off", "not installed on this device", "no audio playing", "conflict" and
  "error" are different states and look different. A failed read is never shown as a value.
  The UI never claims a change took effect before the file write and the engine's next read
  confirm it.
- **Native and quiet.** Standard Windows controls in the framework already chosen (WinForms on
  `net10.0-windows`, no packages, D2). The look follows the system: light or dark theme,
  accent colour, high contrast, text scaling, per-monitor DPI. Visual direction is set at P1 with
  the owner, not here.
- **Logic out of the forms.** As in the tray today: plain classes own state and file IO and are
  covered by the self-test runner; forms only bind.

## 3. v1.0 scope (already built, closes before release)

The tray menu: status line, **"LibreSpatial enabled"** (checked when `bypass` is `false`),
check / download / apply update, open configuration folder, exit.

**Known gap:** the current menu item reads "Bypass processing" (`app/LibreSpatial.Tray/TrayForm.cs:43`),
the inverse of the contract wording in `SPEC.md` section 6 and `docs/PLATFORM.md` section 5.1.
It is fixed in the tray package before release, test-first, not as part of the settings window.

## 4. Information architecture (settings window, M3)

One window, opened from the tray ("Settings..."), with a left navigation list and one page per
entry. The tray keeps the one-click on/off toggle.

| Page | What it shows and controls | Engine parameter it maps to | Ready when |
| --- | --- | --- | --- |
| **Overview** | on/off, current device, active preset, live state (playing / idle / conflict / error), added latency, CPU | `bypass`; status channel (section 6) | WP7 green |
| **Devices** | every render endpoint, whether LibreSpatial is installed on it, its slot, headphones or speakers, per-device on/off; "add this device" runs the installer action (UAC) | per-endpoint config (section 5); `HKLM\SOFTWARE\LibreSpatial` (read only) | D6 multi-device install exists |
| **Sound** | the four presets (Neutral / Cinema / Game / Music-upmix); headphones vs speaker mode | preset id; mode | M3 presets tested |
| **Headphones** | matched profile and why it matched (Bluetooth name, USB VID/PID), manual override, import a parametric EQ file | profile id; EQ biquads | M3 matching tested |
| **Spatial** | HRTF set (procedural / SADIE / KEMAR), preview player with a draggable source | HRTF set id | sets packaged and tested |
| **Speakers** | layout, per-speaker distance/gain trim, cross-talk cancellation (off by default) | speaker-mode parameters (`SPEC.md` 1.1) | speaker mode tested |
| **Diagnostics** | conflicts (section 7), engine log tail, versions, "copy diagnostics" for a bug report (no personal paths) | status channel; `logs\apo.log` (read only) | WP7 green |
| **Updates** | the existing update flow, auto-check opt-in, pre-release opt-in | `settings.json` (`DISTRIBUTION.md` section 5) | done (tray) |
| **About** | licence, credits for HRTF sets and profiles, source link | none | any time |

Pages whose "ready when" is not met are not shown at all; no greyed-out placeholders for
features that do not exist.

## 5. Settings data: `config.json` schema 2 (design, not implemented)

Schema 1 holds only `schemaVersion` and `bypass`, one writer per key, and the APO's scanner
finds the first `"bypass"` key. The settings window needs more. Design constraints for
schema 2:

- **Still one writer per key, still no updater keys** (those stay in `settings.json`).
- **Per endpoint**: keyed by endpoint GUID, because presets and profiles differ per device.
- **The APO's parser must stay allocation-free on the RT side**: the watcher thread parses and
  publishes values through atomics or a prepared-and-swapped settings block. Values that need
  allocation (a new HRTF set, a new EQ) are applied at the next `LockForProcess` or through a
  double-buffered swap prepared on the watcher thread, never inside `APOProcess`.
- **Migration**: the tray refuses a higher schema than it knows (as today); the APO reads
  `bypass` from both schema 1 and 2; the installer still never overwrites the file.
- **Tests first**: a byte-level round-trip test (tray writer -> APO parser) per key, as
  `os_chain_unit` does for schema 1.

Open for the design step (P0): the exact key list, whether parameters change live or at the
next stream, and how a deleted endpoint's entry is cleaned up.

## 6. Status channel: from the engine back to the UI (design, not implemented)

The Overview and Diagnostics pages need live facts only the APO knows: stage active or not,
which HRIR set, sample rate and channels, reported latency, processed-block count, CPU per
block. Constraints: the RT thread never does IO; the APO runs as Local Service; the tray runs
as the user.

Candidate design to evaluate at P0: the APO's existing non-RT watcher thread writes a small
`status\<endpoint-guid>.json` at most once a second (atomic replace, the same rules as
`config.json`), from counters the RT thread updates with relaxed atomics. Questions to settle
first: the folder's ACL (Local Service writes, users read), whether CPU measurement inside
`APOProcess` stays within the RT rules, and what the UI shows when the file is stale (engine
idle vs engine gone).

## 7. Conflict detection (`SPEC.md` section 6)

The UI must detect these and refuse to double-process, each with its own message and fix:

- audio enhancements turned off for the device (`PKEY_AudioEndpoint_Disable_SysFx`),
- another spatialiser active on the endpoint,
- exclusive-mode and low-latency driver apps (documented as out of reach, not an error),
- Bluetooth endpoints with their own processing.

Detection logic lives in a testable class with registry reads injected, like the updater's
`IClock` / `IProcessLauncher` seams.

## 8. Accessibility and quality bar

- Full keyboard operation, logical tab order, visible focus.
- Every control has an accessible name and role (UI Automation), checked with the platform's
  inspection tools.
- High-contrast themes and 200 % text scaling without clipping; per-monitor DPI.
- No information carried by colour alone (states have text and an icon shape).
- The preview player has a keyboard alternative to dragging the source.
- Strings live in one resource file from the start, so a translation (owner question Q3) needs
  no code change.

## 9. Phases

| Phase | When | Output | Done means |
| --- | --- | --- | --- |
| **P0 - plan** | now, in parallel with audio work | this document; schema 2 draft (section 5); status-channel design (section 6); owner answers to section 10 | owner has read and answered; no product code changed |
| **P1 - design** | after the gate in section 1 | wireframes for each page in section 4, then visual mockups in the system light, dark and high-contrast themes | owner approves the mockups |
| **P2 - build** | after P1 approval | schema 2 in APO + tray (test-first), status channel, settings window pages in the order of the table, each behind its "ready when" | self-tests green, gates clean, manual smoke rows in the ledger |
| **P3 - check** | before release | accessibility pass (section 8), a short usability session, live end-to-end on this machine | findings fixed or recorded as known issues |

## 10. Questions for the owner (to answer during P0)

- **Q1** Settings window as planned (section 4), or keep everything in an extended tray menu?
- **Q2** Should per-device settings exist from the first settings release, or one global setting
  until multi-device install (D6) ships?
- **Q3** Languages at release: English only, or English and German?
- **Q4** Preview player audio: a bundled licence-clean clip, a generated test signal, or both?
- **Q5** Speaker mode in the first UI release, or headphones only first?
- **Q6** Does the CPU/latency readout belong on Overview, or only in Diagnostics?
