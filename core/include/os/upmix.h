// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
#include <vector>

#include "os/layout.h"
#include "os/types.h"

namespace os {

// Channel order of the virtual bed is the ascending bit order of the WAVE mask in
// os/layout.h: 0 FL, 1 FR, 2 FC, 3 LFE, 4 BL, 5 BR, 6 SL, 7 SR.

// SPEC section 4: mid/side for the centre, all-pass plus a 12-18 ms delay for the
// surrounds. 15 and 17 ms sit inside that window and are far enough apart that the
// two surrounds do not correlate.
inline constexpr f32 kSideDelayMsLeft = 15.0f;
inline constexpr f32 kSideDelayMsRight = 17.0f;
inline constexpr f32 kSideAllPassLeft = 0.6f;
inline constexpr f32 kSideAllPassRight = -0.6f;
inline constexpr f32 kBackGain = 0.70710678f;  // -3 dB to the virtual back pair

// 2.0 (or mono) -> virtual 7.1. The front pair is copied bit-exactly, so a stereo
// stream that is already binaural-safe keeps its samples; everything else is built
// from the mid and side signals. Everything is sized in prepare(); process() does
// not allocate, lock, throw or touch a file.
class Upmixer {
public:
    bool prepare(u32 sample_rate, usize block);
    bool ready() const { return block_ > 0 && rate_ > 0; }

    // in: 1 or 2 planar blocks, out: kVirtualChannels planar blocks of block() frames.
    void process(const f32* const* in, usize in_channels, f32* const* out);
    void reset();

    usize delay_samples_left() const { return delay_left_; }
    usize delay_samples_right() const { return delay_right_; }
    usize working_set_bytes() const;

private:
    f32 all_pass(f32 x, usize side);
    f32 delay_push_pop(usize side, f32 x);

    u32 rate_ = 0;
    usize block_ = 0;
    usize delay_left_ = 0;
    usize delay_right_ = 0;
    f32 ap_x_[2] = {0.0f, 0.0f};
    f32 ap_y_[2] = {0.0f, 0.0f};
    usize ring_pos_[2] = {0, 0};
    usize ring_len_[2] = {0, 0};
    std::vector<f32> ring_[2];
};

}  // namespace os
