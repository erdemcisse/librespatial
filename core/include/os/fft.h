// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
#include <complex>
#include <vector>

#include "os/types.h"

namespace os {

// Minimal in-place radix-2 complex FFT. M0 uses this so the core has no third-party
// dependency; the production backend swaps in KissFFT (BSD-3) behind the same interface.
class Fft {
public:
    Fft() = default;
    explicit Fft(usize n);

    usize size() const { return n_; }
    bool valid() const { return n_ > 0; }

    void forward(std::complex<f32>* data) const;
    void inverse(std::complex<f32>* data) const;  // includes the 1/n scaling

private:
    usize n_ = 0;
    std::vector<usize> rev_;
    std::vector<std::complex<f32>> twiddle_;
};

}  // namespace os
