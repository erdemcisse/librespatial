// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// The built-in procedural HRIR set: the failure ladder's first rung, "missing or corrupt .oshr
// -> run with the built-in procedural HRTF (no file needed)" (docs/ARCHITECTURE.md §3). It is
// not a measurement and claims nothing about a listener; it exists so the chain always has a
// set, at the stream's own rate, with no file and no resampling.
//
// tools/hrtf-convert.py --emit --layout 7.1 produces the same taps for the same rate. That is
// not a coincidence to keep in mind, it is a checked property: tests/m2_procedural.cpp runs the
// tool and compares the two sets tap for tap at 48 kHz. Change one, change both.
#pragma once

#include "os/oshr.h"
#include "os/types.h"

namespace os {

// The measurement delay a real set carries, kept so the binaural stage's onset alignment has
// something to remove and so the emitted file and the built-in set agree.
inline constexpr usize kProceduralLag = 30;
// One reflection, this many samples behind the direct arrival.
inline constexpr usize kProceduralReflection = 24;
// The far ear, 6 dB down.
inline constexpr f32 kProceduralShadow = 0.5f;
inline constexpr f32 kProceduralReflectionGain = 0.25f;
// The tap budget at and below 96 kHz. Above that the set grows the tap count instead of writing
// past the end of an ear (a 90-degree ITD is 126 samples at 192 kHz).
inline constexpr usize kProceduralTaps = 128;

static_assert(kProceduralLag + kProceduralReflection < kProceduralTaps,
              "the direct arrival and its reflection must fit in one ear at 48 kHz");
static_assert(kProceduralTaps <= kMaxTaps, "the procedural set must fit the convolution limit");

// Woodworth's spherical-head delay, in samples, at azimuth_deg (0 = front, +90 = right).
// Clamped to 90 degrees, which is what the tool does as well.
u32 procedural_itd_samples(f32 azimuth_deg, u32 sample_rate);

// The tap count of the set at this rate: kProceduralTaps, or more when the far ear's ITD needs
// the room (192 kHz).
usize procedural_tap_count(u32 sample_rate);

// Seven directions, both ears, elevation 0, at sample_rate. A zero rate yields an empty set.
OshrSet make_procedural_set(u32 sample_rate);

}  // namespace os
