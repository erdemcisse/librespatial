// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Binaural renderer checks. The HRIR set is synthesised here from fixed numbers (a common
// measurement lag on both ears plus a propagation delay on the far ear), so every expected
// onset and energy below is a reference value, never something the renderer computed.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "m2_check.h"
#include "os/binaural.h"
#include "os/oshr.h"

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kBaseLag = 30.0f;     // leading measurement lag of every ear, samples
constexpr float kItdSamples = 20.0f;  // full lateral delay of the synthetic set
constexpr os::u32 kRate = 48000;
constexpr os::usize kIrLen = 64;
constexpr float kPeak = 0.5f;
constexpr float kSecondTap = 0.25f;
constexpr double kEarEnergy = 0.25 + 0.0625;  // 0.5^2 + 0.25^2, one direction, one ear

os::OshrPosition make_position(float az, float el, float lag_l, float lag_r) {
    os::OshrPosition p;
    p.azimuth_deg = az;
    p.elevation_deg = el;
    p.hrirs.assign(2 * kIrLen, 0.0f);
    const os::usize li = static_cast<os::usize>(std::lround(lag_l));
    const os::usize ri = static_cast<os::usize>(std::lround(lag_r));
    p.hrirs[li] = kPeak;
    p.hrirs[li + 1] = kSecondTap;
    p.hrirs[kIrLen + ri] = kPeak;
    p.hrirs[kIrLen + ri + 1] = kSecondTap;
    return p;
}

float far_delay(float azimuth_deg) {
    return static_cast<float>(std::lround(kItdSamples * std::fabs(std::sin(azimuth_deg * kPi / 180.0f))));
}

os::OshrSet make_set() {
    os::OshrSet s;
    s.sample_rate = kRate;
    s.channels = 2;
    s.ir_len = kIrLen;
    for (const auto& d : os::kSpeakerDirections) {
        const float far = far_delay(d.azimuth_deg);
        const float lag_l = kBaseLag + (d.azimuth_deg > 0.0f ? far : 0.0f);
        const float lag_r = kBaseLag + (d.azimuth_deg < 0.0f ? far : 0.0f);
        s.positions.push_back(make_position(d.azimuth_deg, d.elevation_deg, lag_l, lag_r));
    }
    return s;
}

struct Rendered {
    std::vector<float> left;
    std::vector<float> right;
};

Rendered render_impulse(os::BinauralRenderer& rend, os::usize channel, os::u32 blocks) {
    const os::usize block = rend.block();
    std::vector<std::vector<float>> in(os::kVirtualChannels, std::vector<float>(block, 0.0f));
    std::vector<float> outl(block, 0.0f);
    std::vector<float> outr(block, 0.0f);
    const float* in_ptr[os::kVirtualChannels];
    float* out_ptr[2] = {outl.data(), outr.data()};
    Rendered res;
    for (os::u32 b = 0; b < blocks; ++b) {
        for (auto& c : in) std::fill(c.begin(), c.end(), 0.0f);
        if (b == 0) in[channel][0] = 1.0f;
        for (os::usize c = 0; c < os::kVirtualChannels; ++c) in_ptr[c] = in[c].data();
        rend.process(in_ptr, out_ptr);
        res.left.insert(res.left.end(), outl.begin(), outl.end());
        res.right.insert(res.right.end(), outr.begin(), outr.end());
    }
    return res;
}

float peak_of(const std::vector<float>& x) {
    float p = 0.0f;
    for (float v : x) p = std::max(p, std::fabs(v));
    return p;
}

// Same rule as os::find_onset, applied to a rendered ear signal.
os::usize onset_of(const std::vector<float>& x) {
    const float p = peak_of(x);
    if (p <= 0.0f) return x.size();
    for (os::usize i = 0; i < x.size(); ++i) {
        if (std::fabs(x[i]) >= p * 0.05f) return i;
    }
    return x.size();
}

double energy_of(const std::vector<float>& x) {
    double e = 0.0;
    for (float v : x) e += static_cast<double>(v) * v;
    return e;
}

bool prepare_ok(os::BinauralRenderer& rend, const os::OshrSet& set) {
    std::string error;
    const bool ok = rend.prepare(kRate, set, 128, &error);
    if (!ok) m2test::check_true(false, "renderer prepared", error.c_str());
    return ok;
}
void test_prepare(const os::OshrSet& set) {
    os::BinauralRenderer rend;
    std::string error;
    const bool ok = rend.prepare(kRate, set, 128, &error);
    m2test::check_true(ok, "prepare accepts the synthetic 7.1 set", error.c_str());
    m2test::check(rend.taps() == kIrLen, "taps equal the hrir length",
                  static_cast<double>(rend.taps()), static_cast<double>(kIrLen));
    m2test::check(rend.block() == 128, "block is 128 frames", static_cast<double>(rend.block()), 128.0);
    m2test::check(rend.latency_frames() == 0, "renderer adds no latency",
                  static_cast<double>(rend.latency_frames()), 0.0);

    float worst_distance = 0.0f;
    float lag_sum = 0.0f;
    for (os::usize ch = 0; ch < os::kVirtualChannels; ++ch) {
        worst_distance = std::max(worst_distance, rend.source_distance_deg(ch));
        lag_sum += rend.onset_lag(ch);
    }
    m2test::check(worst_distance == 0.0f, "every direction hits its measurement exactly",
                  static_cast<double>(worst_distance), 0.0);
    // Seven directions plus LFE, which reuses the centre pair and so its lag (review R2).
    m2test::check(lag_sum == 8.0f * kBaseLag, "measured lag found on all eight bed channels",
                  static_cast<double>(lag_sum), 8.0 * kBaseLag);

    os::OshrSet slow = set;
    slow.sample_rate = 44100;
    std::string rate_error;
    os::BinauralRenderer other;
    const bool rate_ok = other.prepare(kRate, slow, 128, &rate_error);
    m2test::check_true(!rate_ok, "a set at another rate is refused", rate_error.c_str());

    os::OshrSet sparse = set;
    sparse.positions.clear();
    sparse.positions.push_back(make_position(0.0f, 0.0f, kBaseLag, kBaseLag));
    std::string sparse_error;
    os::BinauralRenderer third;
    const bool sparse_ok = third.prepare(kRate, sparse, 128, &sparse_error);
    m2test::check_true(!sparse_ok, "a set with no rear measurement is refused", sparse_error.c_str());
}

void test_onsets(const os::OshrSet& set) {
    os::BinauralRenderer rend;
    if (!prepare_ok(rend, set)) return;
    // Fixed expectation: after the common lag is removed the near ear starts at 0 and the far
    // ear starts at far_delay(azimuth). The 30-sample base lag must be gone from both ears.
    struct Expect {
        os::usize channel;
        const char* name;
        double left;
        double right;
    };
    const Expect expects[] = {
        {0, "FL -30 deg left onset", 0.0, static_cast<double>(far_delay(-30.0f))},
        {1, "FR +30 deg left onset", static_cast<double>(far_delay(30.0f)), 0.0},
        {2, "FC 0 deg left onset", 0.0, 0.0},
        {4, "BL -135 deg left onset", 0.0, static_cast<double>(far_delay(-135.0f))},
        {5, "BR +135 deg left onset", static_cast<double>(far_delay(135.0f)), 0.0},
        {6, "SL -90 deg left onset", 0.0, static_cast<double>(far_delay(-90.0f))},
        {7, "SR +90 deg left onset", static_cast<double>(far_delay(90.0f)), 0.0},
    };
    for (const auto& e : expects) {
        const Rendered r = render_impulse(rend, e.channel, 2);
        const double left = static_cast<double>(onset_of(r.left));
        const double right = static_cast<double>(onset_of(r.right));
        const std::string left_name = std::string(e.name) + " left ear";
        const std::string right_name = std::string(e.name) + " right ear";
        m2test::check(left == e.left, left_name.c_str(), left, e.left);
        m2test::check(right == e.right, right_name.c_str(), right, e.right);
    }
}

void test_levels(const os::OshrSet& set) {
    os::BinauralRenderer rend;
    if (!prepare_ok(rend, set)) return;

    double left_sum = 0.0;
    double right_sum = 0.0;
    for (os::usize ch = 0; ch < os::kVirtualChannels; ++ch) {
        const Rendered r = render_impulse(rend, ch, 2);
        left_sum += energy_of(r.left);
        right_sum += energy_of(r.right);
        if (ch == os::kLfeChannel) {
            m2test::check(peak_of(r.left) == kPeak && peak_of(r.right) == kPeak,
                          "LFE renders through the centre pair into both ears",
                          static_cast<double>(peak_of(r.left)), static_cast<double>(kPeak));
        }
    }
    // Eight audible bed channels (LFE through the centre pair, review R2), each with
    // 0.5^2 + 0.25^2 per ear.
    m2test::check(std::fabs(left_sum - 8.0 * kEarEnergy) < 1e-6, "left ear energy of all directions",
                  left_sum, 8.0 * kEarEnergy);
    m2test::check(std::fabs(right_sum - 8.0 * kEarEnergy) < 1e-6, "right ear energy of all directions",
                  right_sum, 8.0 * kEarEnergy);

    const Rendered fl = render_impulse(rend, 0, 2);
    const Rendered fr = render_impulse(rend, 1, 2);
    const double ild = std::fabs(10.0 * std::log10(energy_of(fl.left) / energy_of(fr.right)));
    m2test::check(ild <= 0.5, "interaural level symmetry (dB)", ild, 0.5);
    const double itd = std::fabs(static_cast<double>(onset_of(fl.left)) -
                                 static_cast<double>(onset_of(fr.right)));
    m2test::check(itd <= 1.0, "interaural time symmetry (samples)", itd, 1.0);
    m2test::check(std::fabs(peak_of(fl.left) - kPeak) < 1e-6, "peak level of a rendered direction",
                  static_cast<double>(peak_of(fl.left)), static_cast<double>(kPeak));
}

// Review of WP12 (2026-12-04): three defects the original checks could not see.
void test_review(const os::OshrSet& set) {
    // R1: no measured set has a position straight below the head, and LFE carries no
    // direction, so a set holding only the seven speaker directions must still prepare.
    os::OshrSet seven = set;
    seven.positions.erase(seven.positions.begin() + 3);  // drop the (0, -90) entry
    os::BinauralRenderer r7;
    std::string e7;
    const bool ok7 = r7.prepare(kRate, seven, 128, &e7);
    m2test::check_true(ok7, "R1 a set without a (0,-90) position prepares", e7.c_str());

    // R2: native 7.1 LFE content is rendered, not dropped: an impulse on channel 3 reaches
    // both ears at the centre pair's level (kPeak) once the lag is aligned out.
    os::BinauralRenderer rl;
    if (prepare_ok(rl, set)) {
        const Rendered lfe = render_impulse(rl, 3, 2);
        m2test::check(std::fabs(peak_of(lfe.left) - kPeak) < 1e-5, "R2 LFE reaches the left ear",
                      static_cast<double>(peak_of(lfe.left)), static_cast<double>(kPeak));
        m2test::check(std::fabs(peak_of(lfe.right) - kPeak) < 1e-5, "R2 LFE reaches the right ear",
                      static_cast<double>(peak_of(lfe.right)), static_cast<double>(kPeak));
    }

    // R3: the common lag is found over the pair (one threshold for both ears), not as the
    // minimum of a pair search and a right-ear search with its own, lower threshold. A
    // far-ear pre-echo at sample 10 of 0.02 is below 5 % of the pair peak (0.025) but above
    // 5 % of the far ear's own peak (0.1 -> 0.005); the lag stays at the near ear's 30.
    os::OshrSet pre = set;
    std::vector<float>& h = pre.positions[0].hrirs;  // FL: left is the near ear
    for (os::usize t = 0; t < kIrLen; ++t) h[kIrLen + t] = 0.0f;
    h[kIrLen + 10] = 0.02f;
    h[kIrLen + 50] = 0.1f;
    os::BinauralRenderer rp;
    if (prepare_ok(rp, pre)) {
        m2test::check(rp.onset_lag(0) == 30.0f, "R3 FL lag uses one threshold for both ears",
                      static_cast<double>(rp.onset_lag(0)), 30.0);
    }
}

}  // namespace

int main() {
    const os::OshrSet set = make_set();
    test_prepare(set);
    test_onsets(set);
    test_levels(set);
    test_review(set);
    return m2test::finish("m2_binaural");
}
