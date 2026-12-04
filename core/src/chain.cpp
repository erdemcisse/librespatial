// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#include "os/chain.h"

#include <algorithm>
#include <cstring>

namespace os {

namespace {
void set_error(std::string* error, const char* message) {
    if (error) *error = message;
}
}  // namespace

bool ProcessingChain::prepare(const ChainConfig& cfg, const OshrSet& set, std::string* error) {
    ready_.store(false, std::memory_order_release);
    prepared_ = false;
    if (cfg.sample_rate == 0) {
        set_error(error, "chain: sample rate must be greater than zero");
        return false;
    }
    if (cfg.block != kBlockFrames) {
        set_error(error, "chain: the block must be 128 frames");
        return false;
    }
    if (cfg.channels == 0 || cfg.channels > kMaxChannels) {
        set_error(error, "chain: channel count out of range");
        return false;
    }
    const LayoutInfo info = detect_layout(cfg.channel_mask, static_cast<u32>(cfg.channels));
    if (info.layout != Layout::Mono && info.layout != Layout::Stereo &&
        info.layout != Layout::SevenOne) {
        set_error(error, "chain: M2 renders mono, stereo and 7.1 only");
        return false;
    }
    cfg_ = cfg;
    layout_ = info;
    if (!upmix_.prepare(cfg.sample_rate, cfg.block)) {
        set_error(error, "chain: the upmixer refused the format");
        return false;
    }
    if (!binaural_.prepare(cfg.sample_rate, set, cfg.block, error)) return false;
    if (!limiter_.prepare(cfg.sample_rate, cfg.block, kEarCount, cfg.limiter_ceiling_db)) {
        set_error(error, "chain: the limiter refused the format");
        return false;
    }
    for (usize c = 0; c < kVirtualChannels; ++c) {
        virtual_[c].assign(cfg.block, 0.0f);
        virtual_out_[c] = virtual_[c].data();
    }
    for (usize e = 0; e < kEarCount; ++e) {
        ears_[e].assign(cfg.block, 0.0f);
        ears_out_[e] = ears_[e].data();
    }
    was_bypassed_ = false;
    prepared_ = true;
    ready_.store(true, std::memory_order_release);
    return true;
}

bool ProcessingChain::prepare_from_file(const ChainConfig& cfg, const std::string& path,
                                        std::string* error) {
    OshrSet set;
    if (!read_oshr(path, &set, error)) return false;
    return prepare(cfg, set, error);
}

void ProcessingChain::reset() noexcept {
    upmix_.reset();
    binaural_.reset();
    limiter_.reset();
}

void ProcessingChain::process(const f32* const* in, f32* const* out) noexcept {
    if (!prepared_) return;
    // Bypass is the bit-exact path SPEC section 8 asks for: one relaxed load, then a copy
    // that is skipped when the host already runs in place.
    if (bypass_.load(std::memory_order_relaxed)) {
        for (usize c = 0; c < cfg_.channels; ++c) {
            if (out[c] != in[c]) std::memcpy(out[c], in[c], cfg_.block * sizeof(f32));
        }
        was_bypassed_ = true;
        return;
    }
    if (was_bypassed_) {
        reset();  // fills only: no allocation, no lock
        was_bypassed_ = false;
    }
    const f32* bed[kVirtualChannels];
    if (layout_.layout == Layout::SevenOne) {
        for (usize c = 0; c < kVirtualChannels; ++c) bed[c] = in[c];
    } else {
        upmix_.process(in, cfg_.channels, virtual_out_);
        for (usize c = 0; c < kVirtualChannels; ++c) bed[c] = virtual_[c].data();
    }
    binaural_.process(bed, ears_out_);
    limiter_.process(ears_out_, kEarCount);
    const usize written = cfg_.channels < kEarCount ? cfg_.channels : kEarCount;
    if (cfg_.channels == 1) {
        // A mono endpoint is a fold-down of the binaural render: the mean of the two ears.
        // Taking one ear would throw away half the energy of the other and pull the image
        // to that side; the mean keeps the direction at a level 6 dB below either ear.
        const f32* left = ears_[0].data();
        const f32* right = ears_[1].data();
        f32* o = out[0];
        for (usize n = 0; n < cfg_.block; ++n) o[n] = 0.5f * (left[n] + right[n]);
    } else {
        for (usize e = 0; e < written; ++e) {
            std::memcpy(out[e], ears_[e].data(), cfg_.block * sizeof(f32));
        }
    }
    for (usize c = written; c < cfg_.channels; ++c) {
        std::memset(out[c], 0, cfg_.block * sizeof(f32));
    }
}

usize ProcessingChain::latency_frames() const {
    return limiter_.latency_frames();
}

usize ProcessingChain::working_set_bytes() const {
    usize bytes = 0;
    for (usize c = 0; c < kVirtualChannels; ++c) bytes += virtual_[c].capacity() * sizeof(f32);
    for (usize e = 0; e < kEarCount; ++e) bytes += ears_[e].capacity() * sizeof(f32);
    return bytes + upmix_.working_set_bytes() + binaural_.working_set_bytes() +
           limiter_.working_set_bytes();
}

}  // namespace os
