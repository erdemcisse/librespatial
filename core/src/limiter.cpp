// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#include "os/limiter.h"

#include <cmath>

namespace os {

namespace {
constexpr f32 kPi = 3.14159265358979323846f;

f32 sinc(f32 x) {
    if (std::fabs(x) < 1e-9f) return 1.0f;
    return std::sin(kPi * x) / (kPi * x);
}
}  // namespace

bool TruePeakLimiter::prepare(u32 sample_rate, usize block, usize channels, f32 ceiling_db) {
    ready_ = false;
    if (sample_rate == 0 || block == 0 || channels == 0 || channels > kMaxChannels) return false;
    rate_ = sample_rate;
    block_ = block;
    channels_ = channels;
    lookahead_ = kLimiterLookahead;
    ceiling_ = std::pow(10.0f, ceiling_db / 20.0f);
    release_coeff_ = std::exp(-1.0f / (kLimiterReleaseMs * 0.001f * static_cast<f32>(sample_rate)));
    build_interpolator();
    for (usize c = 0; c < kMaxChannels; ++c) {
        delay_[c].assign(lookahead_, 0.0f);
        hist_[c].assign(kLimiterInterpTaps, 0.0f);
    }
    need_.assign(lookahead_ + 1, 1.0f);
    ramp_ = lookahead_ > kLimiterDetectorLag ? lookahead_ - kLimiterDetectorLag : 1;
    reset();
    ready_ = true;
    return true;
}

// Four phases of a Hann-windowed sinc, normalised to unity DC gain. The kernel is centred
// on sample n - taps/2, so a phase p estimates the waveform at n - taps/2 - p/4; the
// magnitude is what the detector needs, and the 64-frame window more than covers the shift.
void TruePeakLimiter::build_interpolator() {
    const usize n = kLimiterInterpTaps;
    for (usize p = 0; p < kLimiterOversample; ++p) {
        const f32 centre = static_cast<f32>(n) / 2.0f + static_cast<f32>(p) / static_cast<f32>(kLimiterOversample);
        f32 sum = 0.0f;
        for (usize k = 0; k < n; ++k) {
            const f32 window = 0.5f - 0.5f * std::cos(2.0f * kPi * static_cast<f32>(k) / static_cast<f32>(n - 1));
            const f32 v = sinc(static_cast<f32>(k) - centre) * window;
            interp_[p][k] = v;
            sum += v;
        }
        if (sum != 0.0f) {
            for (usize k = 0; k < n; ++k) interp_[p][k] /= sum;
        }
    }
}

f32 TruePeakLimiter::gain_reduction_db() const {
    return 20.0f * std::log10(gain_ > 1e-6f ? gain_ : 1e-6f);
}

void TruePeakLimiter::reset() {
    gain_ = 1.0f;
    ring_pos_ = 0;
    need_pos_ = 0;
    hist_pos_ = 0;
    for (auto& d : delay_) {
        for (auto& v : d) v = 0.0f;
    }
    for (auto& h : hist_) {
        for (auto& v : h) v = 0.0f;
    }
    for (auto& v : need_) v = 1.0f;
}

f32 TruePeakLimiter::true_peak_at(usize channel, usize) const {
    const std::vector<f32>& h = hist_[channel];
    f32 worst = 0.0f;
    for (usize p = 0; p < kLimiterOversample; ++p) {
        f32 acc = 0.0f;
        for (usize k = 0; k < kLimiterInterpTaps; ++k) {
            const usize idx = (hist_pos_ + kLimiterInterpTaps - k) % kLimiterInterpTaps;
            acc += interp_[p][k] * h[idx];
        }
        const f32 v = std::fabs(acc);
        if (v > worst) worst = v;
    }
    return worst;
}

void TruePeakLimiter::process(f32* const* io, usize channels) {
    if (!ready_ || channels == 0 || channels > channels_) return;
    for (usize n = 0; n < block_; ++n) {
        f32 peak = 0.0f;
        for (usize c = 0; c < channels; ++c) {
            hist_[c][hist_pos_] = io[c][n];
            const f32 p = true_peak_at(c, n);
            if (p > peak) peak = p;
        }
        hist_pos_ = hist_pos_ + 1 == kLimiterInterpTaps ? 0 : hist_pos_ + 1;
        const f32 need = peak > ceiling_ ? ceiling_ / peak : 1.0f;
        need_[need_pos_] = need;
        // Every entry carries the frame it is measured for, and the detector sees a peak
        // kLimiterDetectorLag frames after the sample that caused it, so an entry is fully
        // reduced ramp_ = lookahead_ - kLimiterDetectorLag frames after it is written - before
        // the sample it protects leaves the delay line, never after. An entry a frames into
        // that ramp is allowed (1 - a/ramp_) of the distance from unity to its need, so a burst
        // descends along one straight line. Dropping to the window minimum in one sample moved
        // the whole reduction to the frame the peak was seen, 64 frames before the sample it
        // protects, which is a step in the middle of the audio.
        f32 target = 1.0f;
        for (usize a = 0; a <= lookahead_; ++a) {
            const f32 kept = need_[(need_pos_ + lookahead_ + 1 - a) % (lookahead_ + 1)];
            const f32 w = a < ramp_ ? static_cast<f32>(ramp_ - a) / static_cast<f32>(ramp_) : 0.0f;
            const f32 allowed = kept + w * (1.0f - kept);
            if (allowed < target) target = allowed;
        }
        need_pos_ = need_pos_ + 1 == lookahead_ + 1 ? 0 : need_pos_ + 1;
        if (target < gain_) {
            gain_ = target;
        } else {
            gain_ += (target - gain_) * (1.0f - release_coeff_);
        }
        for (usize c = 0; c < channels; ++c) {
            const f32 delayed = delay_[c][ring_pos_];
            delay_[c][ring_pos_] = io[c][n];
            io[c][n] = delayed * gain_;
        }
        ring_pos_ = ring_pos_ + 1 == lookahead_ ? 0 : ring_pos_ + 1;
    }
}

usize TruePeakLimiter::working_set_bytes() const {
    usize bytes = need_.capacity() * sizeof(f32);
    for (usize c = 0; c < kMaxChannels; ++c) {
        bytes += delay_[c].capacity() * sizeof(f32) + hist_[c].capacity() * sizeof(f32);
    }
    return bytes;
}

}  // namespace os
