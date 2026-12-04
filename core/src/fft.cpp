// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#include "os/fft.h"

#include <cmath>
#include <utility>

namespace os {
namespace {
constexpr double kPi = 3.14159265358979323846;

bool is_pow2(usize n) { return n >= 2 && (n & (n - 1)) == 0; }
}  // namespace

Fft::Fft(usize n) {
    if (!is_pow2(n)) return;
    n_ = n;

    usize lg = 0;
    while ((usize{1} << lg) < n) ++lg;

    rev_.resize(n);
    for (usize i = 0; i < n; ++i) {
        usize r = 0;
        for (usize b = 0; b < lg; ++b) {
            if ((i >> b) & 1u) r |= usize{1} << (lg - 1 - b);
        }
        rev_[i] = r;
    }

    twiddle_.resize(n / 2);
    for (usize i = 0; i < n / 2; ++i) {
        const double a = -2.0 * kPi * static_cast<double>(i) / static_cast<double>(n);
        twiddle_[i] = {static_cast<f32>(std::cos(a)), static_cast<f32>(std::sin(a))};
    }
}

void Fft::forward(std::complex<f32>* data) const {
    if (!valid() || data == nullptr) return;
    for (usize i = 0; i < n_; ++i) {
        if (i < rev_[i]) std::swap(data[i], data[rev_[i]]);
    }
    for (usize len = 2; len <= n_; len <<= 1) {
        const usize half = len >> 1;
        const usize step = n_ / len;
        for (usize base = 0; base < n_; base += len) {
            for (usize k = 0; k < half; ++k) {
                const std::complex<f32> w = twiddle_[k * step];
                const std::complex<f32> u = data[base + k];
                const std::complex<f32> v = data[base + k + half] * w;
                data[base + k] = u + v;
                data[base + k + half] = u - v;
            }
        }
    }
}

void Fft::inverse(std::complex<f32>* data) const {
    if (!valid() || data == nullptr) return;
    for (usize i = 0; i < n_; ++i) data[i] = std::conj(data[i]);
    forward(data);
    const f32 scale = 1.0f / static_cast<f32>(n_);
    for (usize i = 0; i < n_; ++i) data[i] = std::conj(data[i]) * scale;
}

}  // namespace os
