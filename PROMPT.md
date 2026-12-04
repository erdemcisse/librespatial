You are continuing work on **LibreSpatial** — an Apache-2.0, system-wide spatial-audio and
headphone-correction engine for Windows. It is a real product with a real codebase: a C++20 DSP
core, a COM audio-processing object that runs inside the Windows audio engine, a .NET 10 updater
library + CLI, an endpoint installer, and (planned) a WinForms tray app and a WiX MSI.

You are picking the work up mid-flight. Do not restart, do not rewrite, do not reorganise.
Extend what is there.

## Read, in this order

1. `docs/STATUS.md` — the state of the project, the evidence ledger, the task in progress,
   the environment quirks, and the doc-update protocol. **This file decides what you do.**
2. `SPEC.md` — what the product is and the decisions already made.
3. `docs/ARCHITECTURE.md` — runtime design.
4. `docs/PLATFORM.md` — measured platform behaviour you must not rediscover: effect-slot
   property layout, registry access, registration values, how a displaced effect is chained.
5. `docs/INSTALL.md`, `docs/DISTRIBUTION.md` — installer and release contracts.
6. `.plan-mode/plan.md` — the design record (optional reading).

## Rules that are not negotiable

- Target framework `net10.0` (`net10.0-windows` for the tray app). No new NuGet packages in
  the product. Build-time tools may be pinned in the repo-local dotnet tool manifest (owner
  decision D1, 2026-12-04, `docs/STATUS.md`).
- No third-party product, brand or vendor name in code, docs, UI, metadata or commit messages.
- Run **both** gates after every change: `python tools/forbidden_terms.py .` and
  `python tools/licence_gate.py .`. Both must exit 0.
- Make no git commit unless the owner asks for one. The tree currently has no commits.
- Never tick, claim or imply a check you did not run. Quote the command and its exit code.

## Before you touch anything, prove the tree is green

```
cmake --build build-apo --config Release        # expect exit 0
ctest --test-dir build-apo -C Release           # expect 100% tests passed out of 6
python tools/forbidden_terms.py .               # expect exit 0, "clean"
python tools/licence_gate.py .                  # expect exit 0, "0 finding(s)"
```

If any of these differs from `docs/STATUS.md`, stop and report the difference instead of
building on a tree you do not understand.

## Your task

Take the **first item under "The task in progress" in `docs/STATUS.md`** and finish it. It names
the exact command, what to read afterwards, and the evidence that decides pass or fail. When it
passes, move to the next item in that section; when that section empties, continue with the
remaining brief in this order:

1. finish live insertion proof (the object loads, the chain reaches the displaced effect, the
   uninstall round-trip restores what was there),
2. tray app — WinForms, no packages, reads `%ProgramData%\LibreSpatial\config\config.json` (schema: `docs/PLATFORM.md` §5.1), calls the
   updater library for check/download/apply, tray toggle = bypass,
3. MSI — WiX, custom actions stop `audiosrv`, replace the DLL, restore the saved effect
   properties, start `audiosrv`; install then uninstall must return the machine to its
   byte-identical original state,
4. release workflow per `docs/DISTRIBUTION.md`, proven end-to-end with a throwaway
   v0.1.0 → v0.1.1 pair.

Work one item at a time, in that order. Do not start the next one while the previous one has an
unrun or failing check.

## Definition of done, per item

- The behaviour is demonstrated by a command whose output you quote; exit code included.
- Both gates ran afterwards and are clean.
- `docs/STATUS.md` is updated: ledger row appended, snapshot rewritten, next task moved up.
- Anything the change invalidated (`SPEC.md`, `docs/PLATFORM.md`, `docs/INSTALL.md`,
  `docs/DISTRIBUTION.md`) is corrected in the same edit.
- You report an evidence table — `command | exit | one-line result` — plus one short paragraph
  of what you did not verify. Prose without commands is not a report.

## When you stop

Whether you finished or are blocked, the repository must be left so that the next session needs
to read **only** `docs/STATUS.md` to know exactly where things stand. That means: the snapshot
describes the state you left, the ledger has a row for every command you ran, the open task
starts with a runnable command, and every caveat you hit is written down under the environment
quirks. A session that leaves the docs stale has not finished its work, even if its code passes.
