# Evaluation protocol (frozen thresholds)

Every number here is a *gate*, not a wish. Changing one requires a recorded reason in the
PR that changes it ("we relaxed X because Y failed at Z"), and the reason must not be
"the implementation couldn't reach it".

Two families of measurement, kept strictly separate:

- **Objective** — synthetic signals, analytic or independently implemented references.
  These run in CI on every commit.
- **Perceptual** — human listening tests with a pre-registered design. Runs once per
  milestone, not per commit.

## 1. Objective gates

| # | Property | Gate | How it is measured |
|---|---|---|---|
| O1 | Bypass null | bit-exact vs input buffer | feed noise, compare float bits; if any unavoidable rounding exists, ≤ −120 dBFS and ≤ 1 LSB |
| O2 | Added latency | ≤ 192 frames @48 kHz (4.0 ms); was 128, see note | impulse position before/after; windowed cross-correlation for the general case |
| O3 | Convolution correctness | ≤ −100 dBFS relative error | partitioned engine vs a **separately written** naive direct sum; M0 measures −132 dBFS |
| O4 | Filter response | ≤ 0.25 dB (Q ≤ 4), ≤ 0.5 dB (Q ≥ 8) | response from the time-domain impulse response vs the analytic target |
| O5 | Interaural symmetry | \|ILD\| ≤ 0.5 dB, \|ITD\| ≤ 1 sample | mirrored azimuth pair (+θ, −θ): swap channels, compare |
| O6 | Linearity | ≤ −90 dBFS spurs (1 kHz, −6 dBFS) | FFT of 1 s, harmonic bins vs noise floor |
| O7 | Sample-rate handling | images ≤ −100 dBFS | 44.1→48 and 48→96 paths, swept tones |
| O8 | Directional signature | ≥ 6 dB rear notch at 4 kHz band average | 12 directions, energy averages front vs rear hemisphere |
| O9 | Level discipline | true peak ≤ 0 dBTP, limiter pump ≤ 0.5 dB | 4× oversampled true peak; gain-reduction envelope statistics |
| O10 | CPU | ≤ 3 % of one core | `QueryProcessCycleTime` over 60 s on a pinned core, 48 kHz stereo; M0 stands at ~114 ns/frame (0.55 % of a 3 GHz core) |

O2 note (owner decision D10, 2026-12-04): relaxed from 128 to 192 frames. The audio engine
hands over a varying number of frames per call (about 480, sometimes 1 to 2048), and the chain
renders fixed 128-frame blocks, so a fixed delay that works for every call size is one full
block (128 frames), in front of the limiter's 64-frame look-ahead. 128 frames was reachable by
shrinking the chain block to 64; the owner chose the larger budget over that rework. This is a
design choice, not a target the implementation failed to meet.

### Reference independence (the anti-circularity rule)

The reference renderer used for O3/O4 must share **no code** with the engine: a naive
time-domain convolution loop, a hand-written DTFT, and closed-form filter responses only.
The v0.1 spec had the reference share `spatial-core`, which would have made O3 pass by
construction. Any test that cannot state its reference independently is not a test.

### What does not count as evidence

- KEMAR measurements as a *numerical* reference: ~65 dB measurement SNR, 16-bit files, an
  unknown measurement chain. Fine as a stimulus, useless as ground truth.
- A reverb-only implementation scoring well in a "spaciousness" question — that is the
  control condition (D), and it must lose.
- Listeners recognising the commercial renderer and scoring it up. Conditions are opaque
  and order-randomised.

## 2. Perceptual protocol

- **Panel**: n ≥ 12, screened (self-reported normal hearing; a 20-tone audiometric sweep is
  optional), naive to the hypothesis where possible.
- **Stimuli**: 6 excerpts (2 music, 2 film, 2 game), 20 s, monophonic-compatible content,
  each presented once per condition per subject.
- **Conditions**: A = LibreSpatial, B = a commercial spatial renderer (name hidden, treated
  purely as an opaque stimulus), C = plain stereo (floor), D = reverb-only control (a
  deliberately cheap "spacious" effect that must lose to A).
- **Loudness**: every condition normalised to −23 LUFS ± 0.1 LU **after** its own limiter;
  levels re-verified per stimulus, not per condition.
- **Design**: balanced Latin square over conditions; 6 attributes (externalisation,
  localisation accuracy, timbre fidelity, envelopment, artifacts, overall preference);
  5-point scales, plus forced-choice preference per excerpt.
- **Primary endpoint (pre-registered)**: externalisation score of A is non-inferior to B
  with a margin of 10 percentage points (≈ 0.5 SD). Secondary: A > C on externalisation and
  envelopment; D < A on both; artifacts(A) not worse than B.
- **Analysis**: mixed-effects model with subject as random intercept; report effect sizes
  and CIs, not only p-values. Pre-registration lives in the milestone PR before data
  collection.

## 3. Traps designed out

| Trap | Countermeasure |
|---|---|
| Circular reference renderer | reference shares no code (above) |
| Borrowed externalisation from a generic reverb | condition D must lose |
| "Sounds wider" mistaken for "sounds better" | separate envelopment from timbre fidelity and artifacts |
| Non-inferiority claim with too few subjects | n ≥ 12, margin fixed before data collection |
| Loudness-driven preference | −23 LUFS ± 0.1 after the limiter, verified per stimulus |
| Generic HRTF sounding "wrong" read as a DSP defect | report individualisation gap separately; procedural + SADIE both tested |
| Cherry-picked excerpts | 6 excerpts fixed before the first run |

## 4. Regression policy

- O1–O10 run on every push; a regression blocks the merge.
- The listening protocol runs at M2 (first binaural build) and M4 (beta) on the same
  excerpts, so the second run is comparable to the first.
- Published results include the raw per-subject scores and the analysis script, so the
  claim can be recomputed.
