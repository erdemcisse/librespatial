// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// The engine's period is not the chain's block. The engine sends u32ValidFrameCount frames per
// call - 480 on a typical endpoint, 1..N in a glitch, 2048 after a device reset - while the
// processing chain renders exactly 128 planar frames per call. This is the fixed-latency bridge
// between the two: it deinterleaves, buffers, runs the chain once per complete 128-frame group
// and reinterleaves, delayed by exactly one block.
//
// The delay is a property of the construction, not a guess: out[n] == chain[n - 128] for the
// same 128-frame segmentation of the stream, and the first 128 frames of a stream are silence
// (the limiter's look-ahead would have produced silence there anyway). The APO reports this
// number; tests/m2_adapter.cpp proves the identity at every block size.
//
// Allocation happens in prepare() only. process() allocates nothing, takes no lock, never
// throws, and is bounded by the capacity given in prepare().
#pragma once

#include <cstddef>
#include <cstring>
#include <vector>

#include "os/types.h"

namespace librespatial {

class Reblocker final {
public:
    static constexpr std::size_t kBlock = os::kBlockFrames;  // 128, the chain's block
    static constexpr std::size_t kLatencyFrames = kBlock;    // fixed added latency
    static constexpr std::size_t kMaxChannels = 8;

    // One call of the chain: planar in, planar out, exactly kBlock frames each.
    using BlockFn = void (*)(void* context, const float* const* in, float* const* out) noexcept;

    // Sizes every buffer here; returns false (leaving the object unusable) when it cannot.
    bool prepare(std::size_t channels, std::size_t max_frames);

    // Drops everything buffered: the next output is silence for one block. RT-safe.
    void reset() noexcept;

    // Interleaved frames in, the same count out, in place. frames <= capacity_frames().
    void process(float* interleaved, std::size_t frames, BlockFn fn, void* context) noexcept;

    std::size_t channels() const noexcept { return channels_; }
    std::size_t capacity_frames() const noexcept { return capacity_; }
    std::size_t added_latency_frames() const noexcept { return kLatencyFrames; }
    bool ready() const noexcept { return channels_ != 0 && capacity_ != 0 && !in_queue_.empty(); }
    std::size_t working_set_bytes() const noexcept {
        return (in_queue_.size() + out_queue_.size() + in_block_.size() + out_block_.size()) *
               sizeof(float);
    }

private:
    std::size_t channels_ = 0;
    std::size_t capacity_ = 0;
    std::vector<float> in_queue_;   // (capacity + kBlock) frames, interleaved
    std::vector<float> out_queue_;  // (capacity + 4 * kBlock) frames, interleaved
    std::vector<float> in_block_;   // channels * kBlock, planar
    std::vector<float> out_block_;  // channels * kBlock, planar
    float* in_ptrs_[kMaxChannels] = {};
    float* out_ptrs_[kMaxChannels] = {};
    std::size_t in_count_ = 0;   // frames waiting to be rendered
    std::size_t out_count_ = 0;  // frames rendered and waiting to be emitted
};

inline bool Reblocker::prepare(std::size_t channels, std::size_t max_frames) {
    channels_ = 0;
    capacity_ = 0;
    in_count_ = 0;
    out_count_ = 0;
    if (channels == 0 || channels > kMaxChannels || max_frames == 0) return false;
    try {
        in_queue_.assign((max_frames + kBlock) * channels, 0.0f);
        out_queue_.assign((max_frames + 4 * kBlock) * channels, 0.0f);
        in_block_.assign(kBlock * channels, 0.0f);
        out_block_.assign(kBlock * channels, 0.0f);
    } catch (...) {
        in_queue_.clear();
        out_queue_.clear();
        in_block_.clear();
        out_block_.clear();
        return false;
    }
    for (std::size_t ch = 0; ch < channels; ++ch) {
        in_ptrs_[ch] = in_block_.data() + ch * kBlock;
        out_ptrs_[ch] = out_block_.data() + ch * kBlock;
    }
    channels_ = channels;
    capacity_ = max_frames;
    // One block of silence is the delay itself: the first 128 frames of a stream are the
    // silence that precedes chain[0], and every later frame is chain[n - 128].
    out_count_ = kBlock;
    return true;
}

inline void Reblocker::reset() noexcept {
    in_count_ = 0;
    out_count_ = kBlock;  // the delay itself: the next output starts with one block of silence
    for (float& sample : in_queue_) sample = 0.0f;
    for (float& sample : out_queue_) sample = 0.0f;
}

inline void Reblocker::process(float* interleaved, std::size_t frames, BlockFn fn,
                               void* context) noexcept {
    if (interleaved == nullptr || fn == nullptr || !ready() || frames == 0) return;
    // The APO sizes the capacity from the largest descriptor it has seen; a larger block would
    // otherwise write past the queue. Clamping keeps the stream intact (silence for the excess
    // would be worse than a short block).
    if (frames > capacity_) frames = capacity_;

    // 1. Take the input, interleaved as it arrives.
    float* const tail = in_queue_.data() + in_count_ * channels_;
    std::memcpy(tail, interleaved, frames * channels_ * sizeof(float));
    in_count_ += frames;

    // 2. Render every complete block through the chain.
    std::size_t rendered = 0;
    while (in_count_ - rendered >= kBlock) {
        const float* const block = in_queue_.data() + rendered * channels_;
        for (std::size_t ch = 0; ch < channels_; ++ch) {
            float* const dst = in_ptrs_[ch];
            const float* const src = block + ch;
            for (std::size_t n = 0; n < kBlock; ++n) dst[n] = src[n * channels_];
        }
        fn(context, in_ptrs_, out_ptrs_);
        float* const out_tail = out_queue_.data() + out_count_ * channels_;
        for (std::size_t ch = 0; ch < channels_; ++ch) {
            const float* const src = out_ptrs_[ch];
            float* const dst = out_tail + ch;
            for (std::size_t n = 0; n < kBlock; ++n) dst[n * channels_] = src[n];
        }
        out_count_ += kBlock;
        rendered += kBlock;
    }

    // 3. Keep the unconsumed input at the front.
    if (rendered != 0) {
        in_count_ -= rendered;
        if (in_count_ != 0) {
            std::memmove(in_queue_.data(), in_queue_.data() + rendered * channels_,
                         in_count_ * channels_ * sizeof(float));
        }
    }

    // 4. Emit what is due, silence where the delay has not filled yet.
    const std::size_t emit = out_count_ < frames ? out_count_ : frames;
    if (emit != 0) {
        std::memcpy(interleaved, out_queue_.data(), emit * channels_ * sizeof(float));
        out_count_ -= emit;
        if (out_count_ != 0) {
            std::memmove(out_queue_.data(), out_queue_.data() + emit * channels_,
                         out_count_ * channels_ * sizeof(float));
        }
    }
    if (emit < frames) {
        std::memset(interleaved + emit * channels_, 0, (frames - emit) * channels_ * sizeof(float));
    }
}

}  // namespace librespatial
