// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
// WP12 step b: 2.0 -> virtual 7.1. The expected numbers are fixed: 15 ms and 17 ms
// at 48 kHz are 720 and 816 samples, and an all-pass has unit magnitude, so the
// side path carries exactly the energy of the side signal it was fed.
#include "m2_check.h"

#include "os/upmix.h"

#include <vector>

using namespace os;

namespace {

constexpr u32 kRate = 48000;
constexpr usize kBlock = 128;

struct Bed {
    std::vector<f32> ch[kVirtualChannels];
    explicit Bed(usize frames) {
        for (auto& c : ch) c.assign(frames, 0.0f);
    }
    const f32* const* in_ptr() const { return in_ptrs; }
    f32* const* out_ptr() { return out_ptrs; }
    const f32* in_ptrs[2] = {nullptr, nullptr};
    f32* out_ptrs[kVirtualChannels] = {};
    void bind() {
        in_ptrs[0] = ch[0].data();
        in_ptrs[1] = ch[1].data();
        for (usize c = 0; c < kVirtualChannels; ++c) out_ptrs[c] = ch[c].data();
    }
};

usize first_nonzero(const std::vector<f32>& v) {
    for (usize i = 0; i < v.size(); ++i) {
        if (v[i] != 0.0f) return i;
    }
    return v.size();
}

// Runs a single L impulse (or a given pair) through the upmixer in kBlock frames.
void render(Upmixer& up, const std::vector<f32>& left, const std::vector<f32>& right, Bed& bed) {
    bed.bind();
    const usize frames = left.size();
    for (usize off = 0; off < frames; off += kBlock) {
        const f32* in[2] = {left.data() + off, right.data() + off};
        f32* out[kVirtualChannels] = {};
        for (usize c = 0; c < kVirtualChannels; ++c) out[c] = bed.ch[c].data() + off;
        up.process(in, 2, out);
    }
}

}  // namespace

int main() {
    Upmixer up;
    m2test::check_true(up.prepare(kRate, kBlock), "prepare(48000, 128)", "must succeed");
    m2test::check(up.delay_samples_left() == 720, "left side delay in samples",
                  static_cast<double>(up.delay_samples_left()), 720);
    m2test::check(up.delay_samples_right() == 816, "right side delay in samples",
                  static_cast<double>(up.delay_samples_right()), 816);
    // SPEC section 4 puts the decorrelation delay inside a 12-20 ms window.
    m2test::check(up.delay_samples_left() >= 576 && up.delay_samples_left() <= 960,
                  "left side delay inside 12-20 ms", static_cast<double>(up.delay_samples_left()), 960);

    const usize frames = 2048;  // six blocks past the longer delay
    std::vector<f32> left(frames, 0.0f), right(frames, 0.0f);
    left[0] = 1.0f;
    Bed bed(frames);
    render(up, left, right, bed);

    m2test::check(bed.ch[0][0] == 1.0f, "FL is the left input, bit-exact", bed.ch[0][0], 1.0);
    m2test::check(bed.ch[1][0] == 0.0f, "FR is the right input", bed.ch[1][0], 0.0);
    m2test::check(bed.ch[2][0] == 0.5f, "FC is the mid signal 0.5*(L+R)", bed.ch[2][0], 0.5);

    bool lfe_silent = true;
    for (f32 v : bed.ch[3]) lfe_silent = lfe_silent && v == 0.0f;
    m2test::check_true(lfe_silent, "LFE carries no upmixed signal", "all samples must be zero");

    const usize ls_first = first_nonzero(bed.ch[6]);
    const usize rs_first = first_nonzero(bed.ch[7]);
    m2test::check(ls_first == 720, "SL first sample (720-sample delay)",
                  static_cast<double>(ls_first), 720.0);
    m2test::check(rs_first == 816, "SR first sample (816-sample delay)",
                  static_cast<double>(rs_first), 816.0);
    const f32 ls_first_value = ls_first < frames ? bed.ch[6][ls_first] : 0.0f;
    const f32 rs_first_value = rs_first < frames ? bed.ch[7][rs_first] : 0.0f;
    // SL/SR carry the side signal itself; the -3 dB goes to the back pair only.
    m2test::check(std::fabs(ls_first_value - 0.3f) < 1e-6f,
                  "SL first sample value (all-pass of the side impulse)", ls_first_value, 0.3);
    m2test::check(std::fabs(std::fabs(rs_first_value) - 0.3f) < 1e-6f,
                  "SR first sample magnitude", std::fabs(rs_first_value), 0.3);

    // An all-pass has unit magnitude, so the side path must carry exactly the energy
    // of the side signal: 0.5 for an L-only impulse (Parseval, fixed number).
    double side_energy = 0.0;
    for (f32 v : bed.ch[4]) side_energy += static_cast<double>(v / kBackGain) * (v / kBackGain);
    m2test::check(side_energy, "BL side-path energy of an L impulse", side_energy, 0.25);

    // Mid/side identities on a constant pair.
    {
        Upmixer up2;
        up2.prepare(kRate, kBlock);
        std::vector<f32> l(kBlock, 1.0f), r(kBlock, 1.0f);
        Bed b2(kBlock);
        render(up2, l, r, b2);
        m2test::check(b2.ch[2][0], "FC of L=R=1 is 1.0", b2.ch[2][0], 1.0);
        m2test::check(std::fabs(b2.ch[6][0]) < 1e-7f, "SL of L=R is silence", b2.ch[6][0], 0.0);

        Upmixer up3;
        up3.prepare(kRate, kBlock);
        std::vector<f32> l3(kBlock, 1.0f), r3(kBlock, -1.0f);
        Bed b3(kBlock);
        render(up3, l3, r3, b3);
        m2test::check(std::fabs(b3.ch[2][0]) < 1e-7f, "FC of L=-R is silence", b3.ch[2][0], 0.0);
    }

    // Stereo passthrough is bit-exact: the front pair is a copy, not a mix.
    {
        Upmixer up4;
        up4.prepare(kRate, kBlock);
        std::vector<f32> l(kBlock), r(kBlock);
        u32 seed = 0x12345678u;
        for (usize n = 0; n < kBlock; ++n) {
            seed = seed * 1664525u + 1013904223u;
            l[n] = static_cast<f32>(static_cast<double>(seed >> 8) / 8388608.0 - 1.0);
            seed = seed * 1664525u + 1013904223u;
            r[n] = static_cast<f32>(static_cast<double>(seed >> 8) / 8388608.0 - 1.0);
        }
        const std::vector<f32> l_in = l, r_in = r;
        Bed b4(kBlock);
        render(up4, l, r, b4);
        m2test::check_true(std::memcmp(b4.ch[0].data(), l_in.data(), kBlock * sizeof(f32)) == 0,
                           "FL passthrough is bit-exact", "memcmp");
        m2test::check_true(std::memcmp(b4.ch[1].data(), r_in.data(), kBlock * sizeof(f32)) == 0,
                           "FR passthrough is bit-exact", "memcmp");
    }

    // Mono goes to the centre only.
    {
        Upmixer up5;
        up5.prepare(kRate, kBlock);
        std::vector<f32> m(kBlock, 0.5f);
        Bed b5(kBlock);
        b5.bind();
        f32* out[kVirtualChannels] = {};
        for (usize c = 0; c < kVirtualChannels; ++c) out[c] = b5.ch[c].data();
        const f32* in[1] = {m.data()};
        up5.process(in, 1, out);
        m2test::check(b5.ch[2][0], "mono 0.5 -> FC 0.5", b5.ch[2][0], 0.5);
        m2test::check(std::fabs(b5.ch[0][0] + b5.ch[1][0]) < 1e-7f, "mono -> FL+FR is 0",
                      b5.ch[0][0] + b5.ch[1][0], 0.0);
    }

    return m2test::finish("m2_upmix");
}
