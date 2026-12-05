// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Limiter checks against fixed reference numbers: the -0.3 dBTP ceiling as a linear value,
// a 64-frame look-ahead, a true peak that only a 4x oversampled detector sees, and a linked
// stereo gain. No expected value here is recomputed from the limiter.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "m2_check.h"
#include "os/limiter.h"

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr os::u32 kRate = 48000;
constexpr os::usize kBlock = 128;
constexpr double kCeiling = 0.9660508821;  // 10^(-0.3/20)

using Tracks = std::vector<std::vector<float>>;

Tracks make_tracks(os::usize channels, os::usize frames) {
    return Tracks(channels, std::vector<float>(frames, 0.0f));
}

void run_blocks(os::TruePeakLimiter& lim, Tracks& t) {
    const os::usize frames = t.empty() ? 0 : t[0].size();
    float* ptr[os::kMaxChannels];
    for (os::usize off = 0; off + kBlock <= frames; off += kBlock) {
        for (os::usize c = 0; c < t.size(); ++c) ptr[c] = t[c].data() + off;
        lim.process(ptr, t.size());
    }
}

double rms_between(const std::vector<float>& x, os::usize from, os::usize to) {
    double sum = 0.0;
    for (os::usize i = from; i < to; ++i) sum += static_cast<double>(x[i]) * x[i];
    return std::sqrt(sum / static_cast<double>(to - from));
}

float peak_between(const std::vector<float>& x, os::usize from, os::usize to) {
    float p = 0.0f;
    for (os::usize i = from; i < to; ++i) p = std::fmax(p, std::fabs(x[i]));
    return p;
}

os::usize peak_index(const std::vector<float>& x) {
    os::usize best = 0;
    for (os::usize i = 0; i < x.size(); ++i) {
        if (std::fabs(x[i]) > std::fabs(x[best])) best = i;
    }
    return best;
}

void fill_sine(std::vector<float>& x, float amplitude, float frequency_hz, double phase) {
    // Phase in double and pi in double: a float phase accumulates enough error over one
    // second at 48 kHz to move the reference sample peak by a few thousandths.
    constexpr double kPiD = 3.14159265358979323846;
    const double w0 = 2.0 * kPiD * frequency_hz / static_cast<double>(kRate);
    for (os::usize n = 0; n < x.size(); ++n) {
        x[n] = static_cast<float>(amplitude * std::sin(w0 * static_cast<double>(n) + phase));
    }
}

void test_ceiling() {
    os::TruePeakLimiter lim;
    const bool ok = lim.prepare(kRate, kBlock, 2);
    m2test::check(ok, "limiter prepared", 0.0, 0.0);
    m2test::check(std::fabs(static_cast<double>(lim.ceiling_linear()) - kCeiling) < 1e-6,
                  "ceiling is -0.3 dBTP in linear terms",
                  static_cast<double>(lim.ceiling_linear()), kCeiling);
    m2test::check(lim.latency_frames() == 64, "look-ahead is 64 frames",
                  static_cast<double>(lim.latency_frames()), 64.0);
    m2test::check(lim.channels() == 2 && lim.block() == kBlock, "prepared shape is 2 x 128",
                  static_cast<double>(lim.channels() * lim.block()), 256.0);
    m2test::check(std::fabs(static_cast<double>(lim.gain_reduction_db())) < 1e-6,
                  "a fresh limiter applies no gain reduction",
                  static_cast<double>(lim.gain_reduction_db()), 0.0);
}

void test_latency() {
    os::TruePeakLimiter lim;
    if (!lim.prepare(kRate, kBlock, 2)) {
        m2test::check(false, "limiter prepared for the latency check", 0.0, 0.0);
        return;
    }
    Tracks t = make_tracks(2, 512);
    t[0][0] = 1.0f;
    t[1][0] = 1.0f;
    run_blocks(lim, t);
    const float before = peak_between(t[0], 0, 64);
    m2test::check(before == 0.0f, "nothing leaves the limiter inside the look-ahead",
                  static_cast<double>(before), 0.0);
    m2test::check(peak_index(t[0]) == 64, "the impulse leaves at frame 64",
                  static_cast<double>(peak_index(t[0])), 64.0);
    m2test::check(std::fabs(static_cast<double>(t[0][64]) - kCeiling) < 1e-5,
                  "the impulse is limited to the ceiling",
                  static_cast<double>(t[0][64]), kCeiling);
}
void test_true_peak() {
    os::TruePeakLimiter lim;
    if (!lim.prepare(kRate, kBlock, 2)) {
        m2test::check(false, "limiter prepared for the true-peak check", 0.0, 0.0);
        return;
    }
    // A quarter-rate sine at 45 degrees: every sample is 0.7071 * 2.0, so a sample-peak
    // limiter stops at a sample peak of 1.414 and leaves a true peak of 1.366.
    Tracks t = make_tracks(2, 48000);
    fill_sine(t[0], 2.0f, static_cast<float>(kRate) / 4.0f, kPi / 4.0f);
    fill_sine(t[1], 2.0f, static_cast<float>(kRate) / 4.0f, kPi / 4.0f);
    const float sample_peak_in = peak_between(t[0], 0, t[0].size());
    run_blocks(lim, t);
    const double amplitude = rms_between(t[0], 24000, 48000) * std::sqrt(2.0);
    m2test::check(std::fabs(static_cast<double>(sample_peak_in) - 1.4142135) < 1e-4,
                  "reference sample peak of the test signal",
                  static_cast<double>(sample_peak_in), 1.4142135);
    m2test::check(amplitude <= kCeiling + 0.005, "true peak of the limited sine", amplitude, kCeiling);
    m2test::check(amplitude >= kCeiling - 0.02, "limiter works close to the ceiling", amplitude, kCeiling);
    m2test::check(static_cast<double>(peak_between(t[0], 24000, 48000)) <= kCeiling + 1e-3,
                  "sample peak stays under the ceiling",
                  static_cast<double>(peak_between(t[0], 24000, 48000)), kCeiling);

    // A quiet sine at a kilohertz: sample peak already close to the true peak.
    os::TruePeakLimiter second;
    second.prepare(kRate, kBlock, 2);
    Tracks q = make_tracks(2, 48000);
    fill_sine(q[0], 2.0f, 1000.0f, 0.0f);
    fill_sine(q[1], 2.0f, 1000.0f, 0.0f);
    run_blocks(second, q);
    const double amp1k = rms_between(q[0], 24000, 48000) * std::sqrt(2.0);
    m2test::check(amp1k <= kCeiling + 0.005, "true peak of a 1 kHz sine", amp1k, kCeiling);
}

void test_bypass() {
    os::TruePeakLimiter lim;
    if (!lim.prepare(kRate, kBlock, 2)) {
        m2test::check(false, "limiter prepared for the quiet check", 0.0, 0.0);
        return;
    }
    Tracks t = make_tracks(2, 1024);
    fill_sine(t[0], 0.4f, 500.0f, 0.1f);
    fill_sine(t[1], 0.35f, 700.0f, 0.9f);
    const Tracks before = t;
    run_blocks(lim, t);
    // A look-ahead limiter delays by its look-ahead, so "unchanged" means out[n] == in[n - 64]
    // bit for bit; the first 64 frames are the look-ahead and stay silent.
    os::usize mismatches = 0;
    for (os::usize n = 0; n < 64; ++n) {
        if (t[0][n] != 0.0f || t[1][n] != 0.0f) ++mismatches;
    }
    for (os::usize n = 64; n < t[0].size(); ++n) {
        if (std::memcmp(&t[0][n], &before[0][n - 64], sizeof(float)) != 0) ++mismatches;
        if (std::memcmp(&t[1][n], &before[1][n - 64], sizeof(float)) != 0) ++mismatches;
    }
    m2test::check(mismatches == 0, "a signal under the ceiling passes bit-exact after 64 frames",
                  static_cast<double>(mismatches), 0.0);
}

void test_linked() {
    os::TruePeakLimiter lim;
    if (!lim.prepare(kRate, kBlock, 2)) {
        m2test::check(false, "limiter prepared for the stereo link check", 0.0, 0.0);
        return;
    }
    Tracks t = make_tracks(2, 48000);
    fill_sine(t[0], 2.0f, 1000.0f, 0.0f);
    fill_sine(t[1], 0.2f, 1000.0f, 0.0f);
    run_blocks(lim, t);
    const double ratio = rms_between(t[0], 24000, 48000) / rms_between(t[1], 24000, 48000);
    m2test::check(std::fabs(ratio - 10.0) < 0.01, "both channels share one gain (ratio 10)", ratio, 10.0);
}

void test_release() {
    os::TruePeakLimiter lim;
    if (!lim.prepare(kRate, kBlock, 2)) {
        m2test::check(false, "limiter prepared for the release check", 0.0, 0.0);
        return;
    }
    // 200 ms release: five time constants need about a second, so run 65536 frames.
    Tracks t = make_tracks(2, 65536);
    for (os::usize n = 0; n < 128; ++n) {
        t[0][n] = 4.0f;
        t[1][n] = 4.0f;
    }
    run_blocks(lim, t);
    m2test::check(std::fabs(static_cast<double>(lim.gain_reduction_db())) <= 0.05,
                  "gain returns to unity after a burst (200 ms release)",
                  static_cast<double>(lim.gain_reduction_db()), 0.0);
}

void test_smooth_gain() {
    // Review R7: the gain must reach the look-ahead minimum along a ramp, not in one sample.
    // A 0.5 pre-roll keeps the limiter out of limit, so the delayed signal under the change is
    // a constant 0.5; the 0 dBFS burst enters at frame 512 and the output step there is the
    // gain step alone (the signal itself does not change until frame 576, one look-ahead on).
    os::TruePeakLimiter lim;
    if (!lim.prepare(kRate, kBlock, 2)) {
        m2test::check(false, "limiter prepared for the gain-ramp check", 0.0, 0.0);
        return;
    }
    Tracks t = make_tracks(2, 4608);
    for (os::usize n = 0; n < 512; ++n) {
        t[0][n] = 0.5f;
        t[1][n] = 0.5f;
    }
    for (os::usize n = 512; n < t[0].size(); ++n) {
        t[0][n] = 1.0f;
        t[1][n] = 1.0f;
    }
    run_blocks(lim, t);
    double worst_step = 0.0;
    for (os::usize n = 448; n < 576; ++n) {
        const double step = std::fabs(static_cast<double>(t[0][n]) - static_cast<double>(t[0][n - 1]));
        if (step > worst_step) worst_step = step;
    }
    m2test::check(worst_step <= 0.002, "the gain moves along the look-ahead, not in one sample",
                  worst_step, 0.002);
    m2test::check(static_cast<double>(peak_between(t[0], 576, 4600)) <= kCeiling + 1e-5,
                  "the burst still lands on the ceiling",
                  static_cast<double>(peak_between(t[0], 576, 4600)), kCeiling);
}

}  // namespace

int main() {
    test_ceiling();
    test_latency();
    test_true_peak();
    test_bypass();
    test_smooth_gain();
    test_linked();
    test_release();
    return m2test::finish("m2_limiter");
}
