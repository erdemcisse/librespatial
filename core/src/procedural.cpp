// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// The C++ half of the built-in procedural set. It mirrors the emit path of
// tools/hrtf-convert.py (synthetic_hrir / woodworth_itd_samples) value for value; the parity is
// what tests/m2_procedural.cpp measures.
//
// Every write into an ear is bounds-checked against that ear's tap count: the Python tool is
// only defined up to 96 kHz because a fixed 128-tap ear cannot hold a 126-sample ITD, and the
// fix here is a larger ear, not a longer write.

#include "os/procedural.h"

#include <cmath>
#include <utility>

namespace os {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHeadRadiusM = 0.0875;   // the tool's HEAD_RADIUS_M
constexpr double kSpeedOfSound = 343.0;   // the tool's SPEED_OF_SOUND

// The seven 7.1 speaker directions the tool emits, in the tool's order. LFE has no direction.
struct Direction {
    f32 azimuth_deg;
};

constexpr Direction kDirections[] = {
    {-30.0f},  // FL
    {30.0f},   // FR
    {0.0f},    // FC
    {-135.0f}, // BL
    {135.0f},  // BR
    {-90.0f},  // SL
    {90.0f},   // SR
};

// Bounded single write: silently dropped when the ear is too short for it, which is exactly the
// failure the 64-tap fixture had.
void AddTap(f32* ear, usize taps, usize index, f32 value) noexcept {
    if (index < taps) ear[index] += value;
}

}  // namespace

u32 procedural_itd_samples(f32 azimuth_deg, u32 sample_rate) {
    double theta = std::fabs(static_cast<double>(azimuth_deg));
    if (theta > 90.0) theta = 90.0;
    theta *= kPi / 180.0;
    const double samples =
        (kHeadRadiusM / kSpeedOfSound) * (theta + std::sin(theta)) * static_cast<double>(sample_rate);
    // The tool rounds with int(round(x)): half to even. nearbyint in the default mode is the
    // same rounding, so the two agree on a tie as well.
    return static_cast<u32>(std::nearbyint(samples));
}

usize procedural_tap_count(u32 sample_rate) {
    const usize tail = kProceduralLag + kProceduralReflection + 1;
    const usize itd = static_cast<usize>(procedural_itd_samples(90.0f, sample_rate));
    const usize needed = tail + itd;
    return needed > kProceduralTaps ? needed : kProceduralTaps;
}

OshrSet make_procedural_set(u32 sample_rate) {
    OshrSet set;
    if (sample_rate == 0) return set;
    const usize taps = procedural_tap_count(sample_rate);
    set.sample_rate = sample_rate;
    set.channels = 2;
    set.ir_len = static_cast<u32>(taps);
    set.metadata_json =
        "{\"name\":\"procedural-7.1\",\"licence\":\"Apache-2.0\","
        "\"author\":\"LibreSpatial\","
        "\"method\":\"Woodworth ITD, 6 dB shadow, one reflection\"}";
    set.positions.reserve(sizeof(kDirections) / sizeof(kDirections[0]));
    for (const Direction& direction : kDirections) {
        OshrPosition position;
        position.azimuth_deg = direction.azimuth_deg;
        position.elevation_deg = 0.0f;
        position.hrirs.assign(2 * taps, 0.0f);
        const usize itd = static_cast<usize>(procedural_itd_samples(direction.azimuth_deg, sample_rate));
        const bool near_is_left = direction.azimuth_deg <= 0.0f;
        for (int ear = 0; ear < 2; ++ear) {
            const bool near = (ear == 0) == near_is_left;
            const usize lag = near ? kProceduralLag : kProceduralLag + itd;
            const f32 gain = near ? 1.0f : kProceduralShadow;
            f32* row = position.hrirs.data() + static_cast<usize>(ear) * taps;
            AddTap(row, taps, lag, gain);
            AddTap(row, taps, lag + kProceduralReflection, kProceduralReflectionGain * gain);
        }
        set.positions.push_back(std::move(position));
    }
    return set;
}

}  // namespace os
