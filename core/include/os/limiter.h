// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once

#include <string>
#include <vector>

#include "os/types.h"

namespace os {

inline constexpr f32 kLimiterCeilingDb = -0.3f;    // SPEC section 4, limiter row
inline constexpr usize kLimiterLookahead = 64;    // ARCHITECTURE section 5
inline constexpr u32 kLimiterOversample = 4;      // true peak, 4x
inline constexpr f32 kLimiterReleaseMs = 200.0f;
inline constexpr usize kLimiterInterpTaps = 16;
inline constexpr usize kLimiterDetectorLag = kLimiterInterpTaps / 2;  // the kernel looks back this far

// Look-ahead true-peak limiter: a 4x oversampled detector, a gain ramp that spends the whole
// look-ahead window on the way down and a release smoother. Everything is sized in prepare(); process()
// allocates nothing, takes no lock, throws nothing and touches no file.
class TruePeakLimiter {
public:
    bool prepare(u32 sample_rate, usize block, usize channels, f32 ceiling_db = kLimiterCeilingDb);

    bool ready() const { return ready_; }
    usize latency_frames() const { return lookahead_; }
    f32 ceiling_linear() const { return ceiling_; }
    f32 gain_reduction_db() const;
    usize channels() const { return channels_; }
    usize block() const { return block_; }

    void reset();
    void process(f32* const* io, usize channels);

    usize working_set_bytes() const;

private:
    void build_interpolator();
    f32 true_peak_at(usize channel, usize n) const;

    bool ready_ = false;
    u32 rate_ = 0;
    usize block_ = 0;
    usize channels_ = 0;
    usize lookahead_ = 0;
    f32 ceiling_ = 1.0f;
    f32 release_coeff_ = 0.0f;
    f32 gain_ = 1.0f;
    usize ring_pos_ = 0;
    std::vector<f32> delay_[kMaxChannels];
    std::vector<f32> need_;  // lookahead_ + 1 entries: the frames in flight
    usize need_pos_ = 0;
    usize ramp_ = 0;  // frames the gain spends on the way down, look-ahead minus detector lag
    f32 interp_[kLimiterOversample][kLimiterInterpTaps] = {};
    std::vector<f32> hist_[kMaxChannels];
    usize hist_pos_ = 0;
};

}  // namespace os
