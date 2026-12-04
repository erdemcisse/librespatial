// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#include "os/convolution.h"

#include <algorithm>
#include <cstring>

namespace os {
namespace {
bool is_pow2(usize n) { return n >= 2 && (n & (n - 1)) == 0; }
}  // namespace

bool ConvolverMatrix::prepare(usize n_in, usize n_out, usize taps, const f32* ir, usize block) {
    if (ir == nullptr || taps == 0 || ir == nullptr) return false;
    if (n_in == 0 || n_out == 0) return false;
    if (n_in > kMaxChannels || n_out > kMaxChannels) return false;
    if (taps > kMaxTaps) return false;
    if (!is_pow2(block) || block < 32) return false;

    n_in_ = n_in;
    n_out_ = n_out;
    taps_ = taps;
    block_ = block;
    fft_size_ = block * 2;
    partitions_ = (taps + block - 1) / block;
    slot_ = 0;
    fft_ = Fft(fft_size_);
    if (!fft_.valid()) return false;

    ir_spec_.assign(n_out * n_in * partitions_ * fft_size_, std::complex<f32>(0.0f, 0.0f));
    in_ring_.assign(n_in * partitions_ * fft_size_, std::complex<f32>(0.0f, 0.0f));
    accum_.assign(n_out * fft_size_, std::complex<f32>(0.0f, 0.0f));
    scratch_.assign(fft_size_, std::complex<f32>(0.0f, 0.0f));
    prev_.assign(n_in * block, 0.0f);

    for (usize o = 0; o < n_out; ++o) {
        for (usize i = 0; i < n_in; ++i) {
            const f32* h = ir + (o * n_in + i) * taps;
            for (usize p = 0; p < partitions_; ++p) {
                std::fill(scratch_.begin(), scratch_.end(), std::complex<f32>(0.0f, 0.0f));
                const usize offset = p * block;
                const usize count = std::min(block, taps - std::min(offset, taps));
                for (usize t = 0; t < count; ++t) scratch_[t] = std::complex<f32>(h[offset + t], 0.0f);
                fft_.forward(scratch_.data());
                std::copy(scratch_.begin(), scratch_.end(),
                          ir_spec_.begin() + static_cast<std::ptrdiff_t>(((o * n_in + i) * partitions_ + p) * fft_size_));
            }
        }
    }
    return true;
}

void ConvolverMatrix::process(const f32* const* in, f32* const* out) {
    if (!ready() || in == nullptr || out == nullptr) return;

    // 1) one spectrum per input channel, over [previous block, current block]
    for (usize c = 0; c < n_in_; ++c) {
        if (in[c] == nullptr) continue;
        f32* prev = prev_.data() + c * block_;
        for (usize n = 0; n < block_; ++n) scratch_[n] = std::complex<f32>(prev[n], 0.0f);
        for (usize n = 0; n < block_; ++n) scratch_[block_ + n] = std::complex<f32>(in[c][n], 0.0f);
        fft_.forward(scratch_.data());
        std::copy(scratch_.begin(), scratch_.end(),
                  in_ring_.begin() + static_cast<std::ptrdiff_t>((c * partitions_ + slot_) * fft_size_));
        std::memcpy(prev, in[c], block_ * sizeof(f32));
    }

    for (usize o = 0; o < n_out_; ++o) {
        std::fill(accum_.begin(), accum_.end(), std::complex<f32>(0.0f, 0.0f));
        for (usize c = 0; c < n_in_; ++c) {
            for (usize p = 0; p < partitions_; ++p) {
                const usize past = (slot_ + partitions_ - p) % partitions_;
                const std::complex<f32>* x = in_ring_.data() + (c * partitions_ + past) * fft_size_;
                const std::complex<f32>* h =
                    ir_spec_.data() + ((o * n_in_ + c) * partitions_ + p) * fft_size_;
                for (usize k = 0; k < fft_size_; ++k) accum_[k] += x[k] * h[k];
            }
        }
        fft_.inverse(accum_.data());
        if (out[o] != nullptr) {
            for (usize n = 0; n < block_; ++n) out[o][n] = accum_[block_ + n].real();
        }
    }
    slot_ = (slot_ + 1) % partitions_;
}

void ConvolverMatrix::reset() {
    std::fill(in_ring_.begin(), in_ring_.end(), std::complex<f32>(0.0f, 0.0f));
    std::fill(prev_.begin(), prev_.end(), 0.0f);
    slot_ = 0;
}

usize ConvolverMatrix::working_set_bytes() const {
    return ir_spec_.size() * sizeof(std::complex<f32>) + in_ring_.size() * sizeof(std::complex<f32>) +
           accum_.size() * sizeof(std::complex<f32>) + scratch_.size() * sizeof(std::complex<f32>) +
           prev_.size() * sizeof(f32);
}

}  // namespace os
