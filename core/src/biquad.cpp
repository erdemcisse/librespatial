// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#include "os/biquad.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace os {
namespace {
constexpr double kPi = 3.14159265358979323846;

struct Raw {
    double b0, b1, b2, a0, a1, a2;
};

BiquadCoeffs normalise(const Raw& r) {
    BiquadCoeffs c;
    c.b0 = static_cast<f32>(r.b0 / r.a0);
    c.b1 = static_cast<f32>(r.b1 / r.a0);
    c.b2 = static_cast<f32>(r.b2 / r.a0);
    c.a1 = static_cast<f32>(r.a1 / r.a0);
    c.a2 = static_cast<f32>(r.a2 / r.a0);
    return c;
}

double alpha_for(double sample_rate, double f0, double q) {
    const double w0 = 2.0 * kPi * f0 / sample_rate;
    return std::sin(w0) / (2.0 * std::max(q, 1e-6));
}
}  // namespace

double magnitude_db(const BiquadCoeffs& c, double sample_rate, double freq_hz) {
    const double w = 2.0 * kPi * freq_hz / sample_rate;
    const std::complex<double> z1 = std::polar(1.0, -w);
    const std::complex<double> z2 = z1 * z1;
    const std::complex<double> num = double(c.b0) + double(c.b1) * z1 + double(c.b2) * z2;
    const std::complex<double> den = 1.0 + double(c.a1) * z1 + double(c.a2) * z2;
    const double mag = std::abs(num) / std::max(std::abs(den), 1e-30);
    return 20.0 * std::log10(std::max(mag, 1e-30));
}

BiquadCoeffs peaking(double sample_rate, double f0, double gain_db, double q) {
    const double A = std::pow(10.0, gain_db / 40.0);
    const double w0 = 2.0 * kPi * f0 / sample_rate;
    const double alpha = alpha_for(sample_rate, f0, q);
    const double cw = std::cos(w0);
    Raw r;
    r.b0 = 1.0 + alpha * A;
    r.b1 = -2.0 * cw;
    r.b2 = 1.0 - alpha * A;
    r.a0 = 1.0 + alpha / A;
    r.a1 = -2.0 * cw;
    r.a2 = 1.0 - alpha / A;
    return normalise(r);
}

BiquadCoeffs low_shelf(double sample_rate, double f0, double gain_db, double s) {
    const double A = std::pow(10.0, gain_db / 40.0);
    const double w0 = 2.0 * kPi * f0 / sample_rate;
    const double cw = std::cos(w0);
    const double alpha = std::sin(w0) / 2.0 * std::sqrt((A + 1.0 / A) * (1.0 / s - 1.0) + 2.0);
    const double two_sqrt_a_alpha = 2.0 * std::sqrt(A) * alpha;
    Raw r;
    r.b0 = A * ((A + 1.0) - (A - 1.0) * cw + two_sqrt_a_alpha);
    r.b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cw);
    r.b2 = A * ((A + 1.0) - (A - 1.0) * cw - two_sqrt_a_alpha);
    r.a0 = (A + 1.0) + (A - 1.0) * cw + two_sqrt_a_alpha;
    r.a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cw);
    r.a2 = (A + 1.0) + (A - 1.0) * cw - two_sqrt_a_alpha;
    return normalise(r);
}

BiquadCoeffs high_shelf(double sample_rate, double f0, double gain_db, double s) {
    const double A = std::pow(10.0, gain_db / 40.0);
    const double w0 = 2.0 * kPi * f0 / sample_rate;
    const double cw = std::cos(w0);
    const double alpha = std::sin(w0) / 2.0 * std::sqrt((A + 1.0 / A) * (1.0 / s - 1.0) + 2.0);
    const double two_sqrt_a_alpha = 2.0 * std::sqrt(A) * alpha;
    Raw r;
    r.b0 = A * ((A + 1.0) + (A - 1.0) * cw + two_sqrt_a_alpha);
    r.b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw);
    r.b2 = A * ((A + 1.0) + (A - 1.0) * cw - two_sqrt_a_alpha);
    r.a0 = (A + 1.0) - (A - 1.0) * cw + two_sqrt_a_alpha;
    r.a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw);
    r.a2 = (A + 1.0) - (A - 1.0) * cw - two_sqrt_a_alpha;
    return normalise(r);
}

BiquadCoeffs low_pass(double sample_rate, double f0, double q) {
    const double w0 = 2.0 * kPi * f0 / sample_rate;
    const double cw = std::cos(w0);
    const double alpha = alpha_for(sample_rate, f0, q);
    Raw r;
    r.b0 = (1.0 - cw) / 2.0;
    r.b1 = 1.0 - cw;
    r.b2 = (1.0 - cw) / 2.0;
    r.a0 = 1.0 + alpha;
    r.a1 = -2.0 * cw;
    r.a2 = 1.0 - alpha;
    return normalise(r);
}

BiquadCoeffs high_pass(double sample_rate, double f0, double q) {
    const double w0 = 2.0 * kPi * f0 / sample_rate;
    const double cw = std::cos(w0);
    const double alpha = alpha_for(sample_rate, f0, q);
    Raw r;
    r.b0 = (1.0 + cw) / 2.0;
    r.b1 = -(1.0 + cw);
    r.b2 = (1.0 + cw) / 2.0;
    r.a0 = 1.0 + alpha;
    r.a1 = -2.0 * cw;
    r.a2 = 1.0 - alpha;
    return normalise(r);
}

void BiquadCascade::set_coeffs(std::vector<BiquadCoeffs> coeffs) {
    coeffs_ = std::move(coeffs);
    state_.clear();
    state_.resize(kMaxChannels);
    for (auto& ch : state_) ch.assign(coeffs_.size(), BiquadState{});
}

void BiquadCascade::reset() {
    for (auto& ch : state_) {
        for (auto& s : ch) s.reset();
    }
}

void BiquadCascade::process(f32* const* channels, usize channel_count, usize frames) {
    if (channels == nullptr) return;
    const usize chans = std::min(channel_count, state_.size());
    for (usize c = 0; c < chans; ++c) {
        if (channels[c] == nullptr) continue;
        auto& st = state_[c];
        for (usize n = 0; n < frames; ++n) {
            f32 x = channels[c][n];
            for (usize b = 0; b < coeffs_.size(); ++b) x = biquad_step(coeffs_[b], st[b], x);
            channels[c][n] = x;
        }
    }
}

double BiquadCascade::max_abs_gain_db(double sample_rate) const {
    double worst = 0.0;
    constexpr int kPoints = 512;
    for (int i = 0; i <= kPoints; ++i) {
        const double f = sample_rate * 0.5 * static_cast<double>(i) / kPoints;
        double sum = 0.0;
        for (const auto& c : coeffs_) sum += magnitude_db(c, sample_rate, std::max(f, 1.0));
        worst = std::max(worst, std::abs(sum));
    }
    return worst;
}

}  // namespace os
