# Licensing map

Main licence: **Apache-2.0** (root `LICENSE`): including its express patent grant keeps
the project compatible with the permissive components it builds on and with downstream
redistribution.

## Per-directory map

| Path | Licence | Notes |
|---|---|---|
| `core/` | Apache-2.0 | Original DSP code, no OS dependencies. |
| `apo/` | Apache-2.0 | Original COM shell. |
| `app/` | Apache-2.0 | C# updater library, CLI and WinForms tray app; no package references. |
| `installer/` | Apache-2.0 | `Install.ps1` today; the WiX source for the MSI arrives with work package WP5. |
| `tools/` | Apache-2.0 | Python tooling; `licence_gate.py` enforces this file. |
| `docs/` | CC BY 4.0 for prose, Apache-2.0 for code samples | |
| `core/vendor/` | per-component: KissFFT BSD-3, libmysofa BSD-3 (tools only) | Denylist-enforced. |

Dependencies that must **not** enter the tree: FFTW (GPL), VST3 SDK (dual GPL/proprietary),
anything LGPL/AGPL/SSPL, any CC BY-SA file used as a default data set, and any dataset
whose terms are "all rights reserved" (currently: SONICOM).

## Build-time tools (decision D1)

The shipped product takes no packages. Tools used only to build it may be pinned in the
repo-local dotnet tool manifest (`.config/dotnet-tools.json`) and are listed here, each with its
exact version, its licence and the dated source that licence was read from. A tool that is not
in this table is not allowed in the build.

| Tool | Version | Licence | Source, date read | Used for |
| --- | --- | --- | --- | --- |
| WiX Toolset (`wix` CLI, pinned in `.config/dotnet-tools.json`) | 7.0.1 | MS-RL (.NET Foundation) | <https://github.com/wixtoolset/wix/releases/tag/v7.0.1> (release dated 2026-10-26) and <https://github.com/wixtoolset/wix/blob/main/LICENSE.TXT>, both read 2026-12-04 | Builds the MSI from `installer/wix/`; never shipped, never referenced by product code |

## How the code is written

1. Platform behaviour comes from vendor-neutral documentation and the measurements in
   `docs/PLATFORM.md`: what the engine does with an effect in the endpoint chain, which
   registry rights it needs, how a displaced effect is loaded again.
2. DSP comes from the published literature cited next to each module, plus our own
   measurements.
3. No code, string, GUID, blob, icon, table or file is taken from another product or its
   package; binaries and databases are excluded by `.gitignore`.
4. The product name, UI, metadata and docs carry no third-party trademark beyond a
   nominative reference in `NOTICE`.

## Data policy

HRTF sets, headphone target curves and correction profiles each carry a licence record
(`docs/DATA.md`) and are surfaced in the UI with attribution. Defaults must be
Apache-2.0 / MIT / public-domain-equivalent. Share-alike and unclear-licence sets are
opt-in downloads at most, and never defaults — a derived file inherits the share-alike
obligation, which would contaminate the default installer.

## Enforcement

`python tools/licence_gate.py` (run in CI) fails the build when:

- a denylisted licence identifier appears in a tracked file,
- a binary larger than 1 MB is tracked anywhere,
- a tracked file lives under a path reserved for local material (`research/`, `bin/`,
  `data/`),
- a file under `core/vendor/` lacks a vendored-licence record.

## Contributions

Inbound = outbound (Apache-2.0) unless a file is explicitly under a compatible
permissive licence. Contributor licence records live in `docs/DATA.md` for data and in
each file header for code. Every contribution must be written from public documentation
and the measurements recorded in `docs/PLATFORM.md`; nothing may be lifted out of a
third-party binary or package.
