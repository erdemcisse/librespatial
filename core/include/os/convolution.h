// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
#include <complex>
#include <vector>

#include "os/fft.h"
#include "os/types.h"

namespace os {

// Uniform-partitioned overlap-save convolution, zero added latency inside a block.
//
// The IR is a matrix: ir[(out * n_in + in) * taps + t]. That is exactly the shape a
// binaural renderer needs (each speaker direction contributes an L/R HRIR pair), and it
// lets the engine share one input spectrum across every output channel.
class ConvolverMatrix {
public:
    ConvolverMatrix() = default;

    // All allocation happens here; process() is allocation- and lock-free.
    bool prepare(usize n_in, usize n_out, usize taps, const f32* ir, usize block);

    bool ready() const { return fft_.valid() && n_in_ > 0 && n_out_ > 0; }
    usize block() const { return block_; }
    usize partitions() const { return partitions_; }
    usize taps() const { return taps_; }

    // in: n_in planar blocks, out: n_out planar blocks, each block() frames.
    void process(const f32* const* in, f32* const* out);

    void reset();
    // Bytes of working memory, reported by the harness and the installer's sizing check.
    usize working_set_bytes() const;

private:
    Fft fft_;
    usize block_ = 0;
    usize fft_size_ = 0;
    usize n_in_ = 0;
    usize n_out_ = 0;
    usize taps_ = 0;
    usize partitions_ = 0;
    usize slot_ = 0;

    std::vector<std::complex<f32>> ir_spec_;  // [out][in][partition][fft_size]
    std::vector<std::complex<f32>> in_ring_;  // [in][partition][fft_size]
    std::vector<std::complex<f32>> accum_;    // [out][fft_size]
    std::vector<std::complex<f32>> scratch_;  // [fft_size]
    std::vector<f32> prev_;                   // [in][block]
};

}  // namespace os
