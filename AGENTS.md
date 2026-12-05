# Instructions for coding agents

This file is for any coding agent working in this repository, alone or alongside another
agent. It is short on purpose: it tells you what to read, which rules cannot bend, how two
agents share the work without colliding, and which project skill to load for which job.

## 1. Read before anything else

1. `docs/STATUS.md` - where things stand, the evidence ledger, the task in progress, the
   environment quirks. **It decides what you do.**
2. `PROMPT.md` - the brief, the non-negotiable rules and the definition of done.
3. The project skill for your work package (section 5), then the documents it names.

Do not restart, rewrite or reorganise. Extend what is there.

## 2. Rules that do not bend

- **Clean room.** Every contribution comes from public documentation and the measurements in
  `docs/PLATFORM.md` (see `LICENSING.md`, "How the code is written"). Never inspect, unpack,
  disassemble or take anything from another product, its binaries or its packages, and never
  use a skill or tool built for that purpose on this repository.
- **No third-party product, brand or vendor name** in code, docs, UI, metadata or commit
  messages - this includes the names of AI models and agent tools. Say "the second agent".
- `net10.0` (`net10.0-windows` for the tray app, framework-dependent). No new NuGet packages in
  the product, no new third-party dependency of any kind without the owner's written yes.
  Build-time tools may be pinned in the repo-local dotnet tool manifest (decision D1).
- **Owner decisions D1-D8** in `docs/STATUS.md` are settled; do not reopen them without the owner.
- **Push after every finished pass.** The owner's standing instruction (2026-12-05): commit
  and push each completed pass to `origin` on the current branch - no force-push, no side
  branch, no PR unless asked.
- **Both gates after every change**, and both must exit 0:
  `python tools/forbidden_terms.py .` and `python tools/licence_gate.py .`
- **Evidence or it did not happen.** Every claim in `docs/STATUS.md` is a ledger row with the
  exact command, its exit code and the number it printed. Never add a row for a command you did
  not run. A failing or skipped check is reported as such, with its output.
- **Live machine changes need the owner's go-ahead per session.** Anything that writes
  `HKLM`, disables the audio signature check (`DisableProtectedAudioDG`), restarts `audiosrv`
  or plays sound is a live step: see the `live-apo-check` skill.

## 3. The green baseline

Prove it before you build on it, and again before you stop:

```
cmake --build build-apo --config Release        # exit 0, 0 warnings
ctest --test-dir build-apo -C Release           # 100% tests passed (count is in STATUS.md)
python tools/forbidden_terms.py .               # exit 0, "clean"
python tools/licence_gate.py .                  # exit 0, "0 finding(s)"
```

If a result differs from the latest ledger rows, stop and report the difference.

## 4. Working as one of two agents

The roadmap is split into work packages in `docs/STATUS.md` ("Work packages"). Before you
start one:

1. **Claim it**: write your agent label and the date in its row. Work on nothing that another
   row has claimed.
2. **Own its files only.** Each package lists the paths it may change. Shared files
   (`CMakeLists.txt`, `docs/STATUS.md`, `PROMPT.md`, `.github/workflows/*`) are edited by
   appending or by one small, clearly scoped edit; re-read the file right before you edit it.
3. **One live operator at a time.** Only the agent holding the `LIVE` row may run elevated
   commands, touch the registry or restart `audiosrv`. Release the row when the machine is back
   at its baseline (byte-compared, see the skill).
4. **Hand over through `docs/STATUS.md` only.** A finding that matters to the other agent goes
   in the ledger or under "Open defects", not in a chat transcript.
5. **Review each other.** When a package is done, the other agent reviews its diff against the
   package's acceptance commands before the row is marked done.

## 5. Project skills

Load the skill before starting the matching work. Each is a procedure plus pointers; the facts
live in the documents it names, so a skill never overrides `docs/PLATFORM.md`.

| Skill | Load it when you |
| --- | --- |
| [`live-apo-check`](docs/agent-skills/live-apo-check/SKILL.md) | install, verify or restore the effect on this machine, or read the live log |
| [`apo-change`](docs/agent-skills/apo-change/SKILL.md) | change anything under `apo/`, `core/` or the C++ tests |
| [`installer-change`](docs/agent-skills/installer-change/SKILL.md) | change `installer/Install.ps1` or anything that writes the registry |
| [`tray-app`](docs/agent-skills/tray-app/SKILL.md) | build the WinForms tray app or touch `config.json` |
| [`msi-package`](docs/agent-skills/msi-package/SKILL.md) | build the MSI, its custom actions or the uninstall round-trip |
| [`release-workflow`](docs/agent-skills/release-workflow/SKILL.md) | change CI, cut a release, or prove an update end to end |

## 6. Before you stop

Follow the doc-update protocol at the end of `docs/STATUS.md`: snapshot rewritten, one ledger
row per command you ran, the next task at the top of "The task in progress" starting with a
runnable command, every caveat you hit under "Environment quirks", both gates re-run.
