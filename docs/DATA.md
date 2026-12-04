# Data provenance and licences

Everything the installer ships or offers as a download is listed here with its licence and
the exact obligations it puts on us. Rule: **defaults must be permissive and
attribution-only**; share-alike and unclear sets are opt-in at most.

## HRTF sets

| Set | Source | Licence | Obligation | Role |
|---|---|---|---|---|
| **SADIE II** | University of York, SADIE project | **Apache-2.0** | retain NOTICE + attribution | **default** (20 subjects, 44.1/48/96 kHz, 15° grid, native SOFA) |
| **MIT KEMAR** | Gardner & Martin 1994, MIT Media Lab | "no restrictions on use, provided the authors are cited" | cite authors, keep notice verbatim | fallback/default-lite (710 positions, −40…+90° azimuth, 512-tap, 44.1 kHz/16-bit, ~65 dB SNR) |
| HUTUBS | TU Berlin | CC BY 4.0 | attribution, no endorsement claim | opt-in pack (96 subjects, SOFA) |
| CIPIC | UC Davis | © 2001 Regents of UC; reproduction incl. commercial permitted with notice | reproduce notice | opt-in pack (site is dead; use archive, keep notice) |
| IRCAM Listen | IRCAM | CC BY 4.0 per record (verify each record) | attribution per record | opt-in pack |
| 3D3A | Princeton 3D3A Lab | CC BY 4.0 | attribution | opt-in pack (38 subjects, 96 kHz) |
| Neumann KU100 | TH Köln | CC BY 3.0 | attribution | opt-in pack |
| ARI | Austrian Academy of Sciences | **CC BY-SA 4.0** | derivative files inherit SA | **do not default**; opt-in only if SA is acceptable for that download |
| SONICOM | Imperial College London | "All rights reserved" | none granted | **never shipped** |
| Procedural / synthetic | our own maths (Woodworth ITD, spherical-head shadow, pinna-notch model) | Apache-2.0 (ours) | none | always available, no data licence at all |

Format conversion (resampling, onset removal, `.oshr` container) is done by
`tools/hrtf-convert.py`; converted SADIE files remain Apache-2.0 and ship with the NOTICE.

## Headphone correction data

AutoEq is MIT **as code**, but its measurements originate from oratory1990, crinacle,
InnerFidelity and RTINGS, each with its own terms. Therefore:

- we ship the **importer** and the **parametric-EQ engine**, not a measurement database;
- users import AutoEq / REW / EqualizerAPO text files locally;
- our device database is built from public model names plus user-contributed entries, each
  with `source` and `licence` fields;
- no table, schema or row set from any commercial product's database is copied (EU
  sui-generis database right protects a substantial investment in obtaining/verifying data).

## Inbound contributions

| Kind | Required fields |
|---|---|
| HRTF set | name, author, source URL, licence, conversions applied |
| Measurement / target curve | device, measurement rig, source, licence |
| Correction profile | device IDs (BT name / USB VID-PID), bands, author, licence |

Contributions are Apache-2.0 unless the file states a compatible permissive licence.
Rejected on sight: anything with no stated licence, anything copied out of a third-party
binary, anything whose terms forbid commercial redistribution while we ship a default.
