// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once

#include <array>
#include <string>
#include <vector>

#include "os/convolution.h"
#include "os/layout.h"
#include "os/oshr.h"
#include "os/types.h"

namespace os {

inline constexpr usize kEarCount = 2;

// A HRIR set that has no measurement within this angle of a speaker direction cannot
// render that direction honestly; prepare() refuses instead of guessing.
inline constexpr f32 kMaxDirectionErrorDeg = 45.0f;

struct SpeakerDirection {
    f32 azimuth_deg;
    f32 elevation_deg;
};

// Bed channels the renderer treats specially (ascending mask order, os/upmix.h).
inline constexpr usize kCentreChannel = 2;
inline constexpr usize kLfeChannel = 3;

// 7.1 speaker angles, ITU-R BS.775 style: +/-30 front, +/-90 side, +/-135 back.
// LFE has no direction of its own: its entry is never searched for; the renderer feeds
// it to both ears through the centre pair at unity gain.
inline constexpr std::array<SpeakerDirection, kVirtualChannels> kSpeakerDirections{{
    {-30.0f, 0.0f},    // FL
    {30.0f, 0.0f},     // FR
    {0.0f, 0.0f},      // FC
    {0.0f, -90.0f},    // LFE
    {-135.0f, 0.0f},   // BL
    {135.0f, 0.0f},    // BR
    {-90.0f, 0.0f},    // SL
    {90.0f, 0.0f},     // SR
}};

// 7.1 virtual channels -> 2 ears through partitioned overlap-save convolution.
//
// Onsets are lag-aligned per direction: the common leading delay of a direction's two
// ears (measurement lag) is removed, keeping the interaural time difference intact, so
// the renderer adds no latency of its own. Everything is sized in prepare(); process()
// allocates nothing, takes no lock, throws nothing and touches no file.
class BinauralRenderer {
public:
    bool prepare(u32 sample_rate, const OshrSet& set, usize block, std::string* error);

    bool ready() const { return convolver_.ready(); }
    usize taps() const { return taps_; }
    usize block() const { return convolver_.block(); }
    usize latency_frames() const { return 0; }
    usize working_set_bytes() const;

    void reset();
    void process(const f32* const* in, f32* const* out);

    // Diagnostics for tests and for the ledger: which measurement each direction uses.
    usize source_index(usize channel) const { return position_index_[channel]; }
    f32 source_distance_deg(usize channel) const { return distance_deg_[channel]; }
    f32 onset_lag(usize channel) const { return onset_lag_[channel]; }

private:
    ConvolverMatrix convolver_;
    std::vector<f32> ir_;
    std::array<usize, kVirtualChannels> position_index_{};
    std::array<f32, kVirtualChannels> distance_deg_{};
    std::array<f32, kVirtualChannels> onset_lag_{};
    usize taps_ = 0;
};

}  // namespace os
