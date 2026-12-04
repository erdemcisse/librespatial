// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once

#include <atomic>
#include <string>
#include <vector>

#include "os/binaural.h"
#include "os/layout.h"
#include "os/limiter.h"
#include "os/oshr.h"
#include "os/types.h"
#include "os/upmix.h"

namespace os {

// What the chain is told at prepare time. Every buffer it needs is sized from this, so
// process() never asks the allocator for anything.
struct ChainConfig {
    u32 sample_rate = 48000;
    usize channels = 2;      // channels the host hands us, 1, 2 or 8 in M2
    u32 channel_mask = 0;    // WAVE speaker mask, 0 when the host has none
    usize block = kBlockFrames;
    f32 limiter_ceiling_db = kLimiterCeilingDb;
};

// One object that runs the whole M2 chain: layout detect -> upmix to the virtual 7.1 bed
// -> binaural rendering -> true-peak limiter -> channels 0/1, the rest zeroed.
//
// Bypass is a bit-exact copy of the input, decided by one relaxed atomic load, so it is
// safe to flip from another thread while the stream runs. process() allocates nothing,
// takes no lock, throws nothing and touches no file; prepare() is the only place that
// sizes buffers, and it is called from the host's lock-for-process, never from the
// audio thread.
class ProcessingChain {
public:
    bool prepare(const ChainConfig& cfg, const OshrSet& set, std::string* error);
    bool prepare_from_file(const ChainConfig& cfg, const std::string& path, std::string* error);

    bool ready() const { return ready_.load(std::memory_order_acquire); }
    void set_bypass(bool on) noexcept { bypass_.store(on, std::memory_order_relaxed); }
    bool bypass() const noexcept { return bypass_.load(std::memory_order_relaxed); }

    void reset() noexcept;
    // in and out are planar; out may alias in. Exactly block() frames per call.
    void process(const f32* const* in, f32* const* out) noexcept;

    usize latency_frames() const;
    usize block() const { return cfg_.block; }
    usize channels() const { return cfg_.channels; }
    Layout layout() const { return layout_.layout; }
    const char* layout_reason() const { return layout_.reason; }
    usize working_set_bytes() const;

private:
    ChainConfig cfg_{};
    LayoutInfo layout_{};
    Upmixer upmix_;
    BinauralRenderer binaural_;
    TruePeakLimiter limiter_;
    std::vector<f32> virtual_[kVirtualChannels];
    std::vector<f32> ears_[kEarCount];
    f32* virtual_out_[kVirtualChannels] = {};
    f32* ears_out_[kEarCount] = {};
    std::atomic<bool> bypass_{false};
    std::atomic<bool> ready_{false};
    bool prepared_ = false;
    // Audio-thread only: set while bypassed, so the first active block after a bypass
    // clears the stages' delay lines instead of playing what they held before it.
    bool was_bypassed_ = false;
};

}  // namespace os
