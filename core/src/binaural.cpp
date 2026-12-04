// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#include "os/binaural.h"

#include <cmath>

namespace os {

namespace {

constexpr f32 kPi = 3.14159265358979323846f;

f32 dot_product(const SpeakerDirection& a, const SpeakerDirection& b) {
    const f32 ar = a.azimuth_deg * kPi / 180.0f;
    const f32 ae = a.elevation_deg * kPi / 180.0f;
    const f32 br = b.azimuth_deg * kPi / 180.0f;
    const f32 be = b.elevation_deg * kPi / 180.0f;
    return std::cos(ae) * std::cos(be) * std::cos(ar - br) + std::sin(ae) * std::sin(be);
}

f32 angular_distance_deg(const SpeakerDirection& a, const SpeakerDirection& b) {
    const f32 d = dot_product(a, b);
    return std::acos(d > 1.0f ? 1.0f : (d < -1.0f ? -1.0f : d)) * 180.0f / kPi;
}

}  // namespace

bool BinauralRenderer::prepare(u32 sample_rate, const OshrSet& set, usize block,
                               std::string* error) {
    taps_ = 0;
    if (sample_rate == 0) {
        if (error) *error = "binaural: sample rate is 0";
        return false;
    }
    if (set.sample_rate != sample_rate) {
        if (error) {
            *error = "binaural: hrir set is " + std::to_string(set.sample_rate) +
                     " Hz, the stream is " + std::to_string(sample_rate) + " Hz";
        }
        return false;
    }
    if (set.channels != kEarCount || set.ir_len == 0 || set.positions.empty()) {
        if (error) *error = "binaural: hrir set is empty or not stereo";
        return false;
    }
    if (set.ir_len > kMaxTaps) {
        if (error) *error = "binaural: hrir set is longer than kMaxTaps";
        return false;
    }

    const usize taps = set.ir_len;
    ir_.assign(kEarCount * kVirtualChannels * taps, 0.0f);
    for (usize ch = 0; ch < kVirtualChannels; ++ch) {
        // LFE has no direction: it is fed to both ears through the centre pair (channel 2,
        // prepared just before it), so native 7.1 bass is kept and no set needs a
        // measurement below the head.
        if (ch == kLfeChannel) {
            position_index_[ch] = position_index_[kCentreChannel];
            distance_deg_[ch] = distance_deg_[kCentreChannel];
            onset_lag_[ch] = onset_lag_[kCentreChannel];
            for (usize ear = 0; ear < kEarCount; ++ear) {
                const f32* src = ir_.data() + (ear * kVirtualChannels + kCentreChannel) * taps;
                f32* dst = ir_.data() + (ear * kVirtualChannels + ch) * taps;
                for (usize t = 0; t < taps; ++t) dst[t] = src[t];
            }
            continue;
        }
        usize best = 0;
        f32 best_distance = 360.0f;
        for (usize p = 0; p < set.positions.size(); ++p) {
            const SpeakerDirection candidate{set.positions[p].azimuth_deg,
                                             set.positions[p].elevation_deg};
            const f32 d = angular_distance_deg(kSpeakerDirections[ch], candidate);
            if (d < best_distance) {
                best_distance = d;
                best = p;
            }
        }
        if (best_distance > kMaxDirectionErrorDeg) {
            if (error) {
                *error = "binaural: no measurement within " +
                         std::to_string(static_cast<int>(kMaxDirectionErrorDeg)) +
                         " deg of a speaker direction";
            }
            return false;
        }
        position_index_[ch] = best;
        distance_deg_[ch] = best_distance;

        // Remove the common leading delay of this direction (measurement lag), keeping the
        // interaural time difference: both ears are shifted by the earlier onset, found
        // over the pair with one threshold (5 % of the pair's peak) for both ears.
        const std::vector<f32>& src = set.positions[best].hrirs;
        const usize lag = find_onset(src.data(), kEarCount, taps);
        onset_lag_[ch] = static_cast<f32>(lag);
        std::vector<f32> pair(src.begin(), src.end());
        if (lag > 0) align_onset(&pair, kEarCount, taps, lag);
        for (usize ear = 0; ear < kEarCount; ++ear) {
            f32* dst = ir_.data() + (ear * kVirtualChannels + ch) * taps;
            for (usize t = 0; t < taps; ++t) dst[t] = pair[ear * taps + t];
        }
    }

    if (!convolver_.prepare(kVirtualChannels, kEarCount, taps, ir_.data(), block)) {
        if (error) *error = "binaural: convolver refused the hrir set";
        return false;
    }
    taps_ = taps;
    reset();
    return true;
}

void BinauralRenderer::reset() { convolver_.reset(); }

void BinauralRenderer::process(const f32* const* in, f32* const* out) {
    if (!ready()) return;
    convolver_.process(in, out);
}

usize BinauralRenderer::working_set_bytes() const {
    return ir_.capacity() * sizeof(f32) + convolver_.working_set_bytes();
}

}  // namespace os
