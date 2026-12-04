// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
// Null / throughput harness for the M0 core.
//
// What it proves, with numbers rather than claims:
//   1. null: an identity IR reproduces the input bit-for-bit inside blocks (bypass premise)
//   2. latency: the partitioned convolver does not shift the signal (0 added frames)
//   3. cost: ns/frame and real-time factor for a realistic 2-in/2-out HRIR workload
//
// It exits non-zero when a numeric gate fails, so CI can run it.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "os/convolution.h"
#include "os/layout.h"

namespace {
constexpr size_t kBlock = 128;
constexpr size_t kRate = 48000;
constexpr size_t kSeconds = 2;

int g_failures = 0;
void report(bool ok, const char* name, double measured, double limit, const char* unit) {
    if (!ok) ++g_failures;
    std::printf("%-4s %-42s %12.6f %-8s gate %10.6f\n", ok ? "PASS" : "FAIL", name, measured, unit, limit);
}
}  // namespace

int main() {
    std::printf("== LibreSpatial null harness (block %zu, %zu Hz) ==\n", kBlock, kRate);
    const size_t frames = kRate * kSeconds;

    // ---- workload: synthetic HRIR pair, 512 taps, 2 in / 2 out -----------------
    constexpr size_t kTaps = 512;
    std::vector<float> ir(2 * 2 * kTaps, 0.0f);
    for (size_t n = 0; n < kTaps; ++n) {
        const double t = double(n);
        const double env = std::exp(-t / 64.0);
        ir[(0 * 2 + 0) * kTaps + n] = float(env * std::cos(2.0 * 3.14159265358979323846 * 0.18 * t));
        ir[(1 * 2 + 1) * kTaps + n] = float(0.9 * env * std::cos(2.0 * 3.14159265358979323846 * 0.22 * t));
        ir[(0 * 2 + 1) * kTaps + n] = float(0.15 * env);
        ir[(1 * 2 + 0) * kTaps + n] = float(0.12 * env);
    }

    std::mt19937 rng(4242);
    std::uniform_real_distribution<float> dist(-0.25f, 0.25f);
    std::vector<float> in(2 * frames);
    for (auto& v : in) v = dist(rng);

    std::vector<float> out(2 * frames, 0.0f);
    std::vector<float> ib(2 * kBlock), ob(2 * kBlock);
    const float* ip[2] = {ib.data(), ib.data() + kBlock};
    float* op[2] = {ob.data(), ob.data() + kBlock};

    os::ConvolverMatrix conv;
    if (!conv.prepare(2, 2, kTaps, ir.data(), kBlock)) {
        std::printf("FAIL prepare\n");
        return EXIT_FAILURE;
    }
    std::printf("info partitions=%zu working_set=%zu bytes\n", conv.partitions(), conv.working_set_bytes());

    const auto t0 = std::chrono::steady_clock::now();
    for (size_t base = 0; base < frames; base += kBlock) {
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) ib[c * kBlock + n] = in[c * frames + base + n];
        conv.process(ip, op);
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) out[c * frames + base + n] = ob[c * kBlock + n];
    }
    const double elapsed_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double ns_per_frame = elapsed_s * 1e9 / double(frames);
    const double realtime_factor = (double(frames) / double(kRate)) / elapsed_s;

    report(realtime_factor >= 20.0, "throughput: real-time factor (>=20x)", realtime_factor, 20.0, "x");
    report(ns_per_frame <= 1000.0, "cost: ns per frame per 2ch", ns_per_frame, 1000.0, "ns");

    // ---- null: identity IR ----------------------------------------------------
    const float identity[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    os::ConvolverMatrix id;
    if (!id.prepare(2, 2, 1, identity, kBlock)) {
        std::printf("FAIL null prepare\n");
        return EXIT_FAILURE;
    }
    std::vector<float> null_out(2 * frames, 0.0f);
    for (size_t base = 0; base < frames; base += kBlock) {
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) ib[c * kBlock + n] = in[c * frames + base + n];
        id.process(ip, op);
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) null_out[c * frames + base + n] = ob[c * kBlock + n];
    }
    double null_err = 0.0;
    for (size_t i = 0; i < in.size(); ++i) null_err = std::max(null_err, double(std::fabs(in[i] - null_out[i])));
    report(null_err <= 1e-6, "null: identity IR error", null_err, 1e-6, "abs");

    // ---- latency: impulse position must not move ------------------------------
    os::ConvolverMatrix lat;
    if (!lat.prepare(2, 2, 1, identity, kBlock)) {
        std::printf("FAIL latency prepare\n");
        return EXIT_FAILURE;
    }
    std::vector<float> imp(2 * kBlock * 4, 0.0f), lat_out(2 * kBlock * 4, 0.0f);
    imp[kBlock + 37] = 1.0f;  // channel 1, sample 37 inside the block
    for (size_t base = 0; base < kBlock * 4; base += kBlock) {
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) ib[c * kBlock + n] = imp[c * kBlock * 4 + base + n];
        lat.process(ip, op);
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) lat_out[c * kBlock * 4 + base + n] = ob[c * kBlock + n];
    }
    double peak = 0.0;
    size_t peak_index = 0;
    for (size_t n = 0; n < kBlock * 4; ++n) {
        const double v = std::fabs(lat_out[n]);  // channel 0 of the output block = left ear
        if (v > peak) {
            peak = v;
            peak_index = n;
        }
    }
    report(peak_index == kBlock + 37 && std::fabs(lat_out[kBlock + 37] - 1.0f) < 1e-6,
           "latency: impulse stays at source sample", double(peak_index), double(kBlock + 37), "index");

    std::printf("== %s ==\n", g_failures == 0 ? "all gates passed" : "gates failed");
    return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
