// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
#include <array>
#include <vector>

#include "os/types.h"

namespace os {

// RBJ audio-EQ-cookbook biquad (public-domain formulas), transposed direct form II.
struct BiquadCoeffs {
    f32 b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
};

struct BiquadState {
    f32 z1 = 0.0f, z2 = 0.0f;
    void reset() { z1 = z2 = 0.0f; }
};

inline f32 biquad_step(const BiquadCoeffs& c, BiquadState& s, f32 x) {
    const f32 y = c.b0 * x + s.z1;
    s.z1 = c.b1 * x - c.a1 * y + s.z2;
    s.z2 = c.b2 * x - c.a2 * y;
    return y;
}

// Analyser: |H(e^{jw})| in dB straight from the coefficients. Used by tests and by the
// UI curve display; deliberately independent of the filtering code above.
double magnitude_db(const BiquadCoeffs& c, double sample_rate, double freq_hz);

BiquadCoeffs peaking(double sample_rate, double f0, double gain_db, double q);
BiquadCoeffs low_shelf(double sample_rate, double f0, double gain_db, double s = 0.7);
BiquadCoeffs high_shelf(double sample_rate, double f0, double gain_db, double s = 0.7);
BiquadCoeffs low_pass(double sample_rate, double f0, double q);
BiquadCoeffs high_pass(double sample_rate, double f0, double q);

// A correction profile = ordered cascade of biquads, one state set per channel.
class BiquadCascade {
public:
    void set_coeffs(std::vector<BiquadCoeffs> coeffs);
    void reset();
    usize band_count() const { return coeffs_.size(); }
    // Processes `frames` samples in place. `channels` holds `channel_count` planar
    // buffers; passing a channel count larger than the array is a caller bug we cannot
    // detect, so it is an explicit argument rather than a guess.
    void process(f32* const* channels, usize channel_count, usize frames);
    double max_abs_gain_db(double sample_rate) const;  // for limiter headroom

private:
    std::vector<BiquadCoeffs> coeffs_;
    std::vector<std::vector<BiquadState>> state_;  // [channel][band]
};

}  // namespace os
