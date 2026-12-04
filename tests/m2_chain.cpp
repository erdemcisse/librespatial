// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// WP12 step e: the M2 processing chain as one object. Everything here is checked against
// numbers from SPEC section 4 / ARCHITECTURE section 5 and against fixed literals, never
// against a value the chain itself computed.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#include "m2_check.h"
#include "os/chain.h"

// Count every heap allocation the process makes, so "process() does not allocate" is a
// measurement and not a comment. The harness allocates before the measured region only.
namespace {
std::atomic<long long> g_allocs{0};
}

void* operator new(std::size_t n) {
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void* operator new[](std::size_t n) {
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {

constexpr os::u32 kRate = 48000;
constexpr os::usize kBlock = 128;
constexpr double kPiD = 3.14159265358979323846;
constexpr float kCeiling = 0.9660509f;   // 10^(-0.3/20), SPEC section 4 limiter row
constexpr float kHrirGain = 0.5f;        // fixed synthetic HRIR level
constexpr os::u32 kHrirLag = 30;         // the measurement lag both ears share
constexpr os::u32 kReflectionLag = 48;  // 1 ms at 48 kHz after the direct arrival
constexpr os::u32 kHrirTaps = 128;
// Each ear owns kHrirTaps floats: the reflection must land inside its own ear, not in the
// next ear's slot or past the end of the buffer.
static_assert(kHrirLag + kReflectionLag < kHrirTaps, "the reflection must fit in one ear");

using Tracks = std::vector<std::vector<float>>;

// Procedural HRIR set at the eight speaker directions: a direct arrival at kHrirLag and
// one reflection 1 ms later, both ears identical so the chain cannot inherit an ITD it
// did not create.
os::OshrSet build_set() {
    os::OshrSet set;
    set.sample_rate = kRate;
    set.channels = 2;
    set.ir_len = kHrirTaps;
    set.metadata_json = R"({"name":"wp12-synthetic","licence":"Apache-2.0"})";
    for (os::usize i = 0; i < os::kVirtualChannels; ++i) {
        os::OshrPosition pos;
        pos.azimuth_deg = os::kSpeakerDirections[i].azimuth_deg;
        pos.elevation_deg = os::kSpeakerDirections[i].elevation_deg;
        pos.hrirs.assign(2 * kHrirTaps, 0.0f);
        for (os::usize ear = 0; ear < 2; ++ear) {
            float* h = pos.hrirs.data() + ear * kHrirTaps;
            h[kHrirLag] += kHrirGain;
            h[kHrirLag + kReflectionLag] += 0.25f * kHrirGain;
        }
        set.positions.push_back(pos);
    }
    return set;
}

// The same bed with the centre pair chosen by the caller and nothing else changed: one
// direction whose two ears differ is all a fold-down check needs.
os::OshrSet build_set_pair(float left_tap, float right_tap) {
    os::OshrSet set = build_set();
    os::OshrPosition& centre = set.positions[os::kCentreChannel];
    for (os::usize ear = 0; ear < 2; ++ear) {
        float* h = centre.hrirs.data() + ear * kHrirTaps;
        h[kHrirLag] = 0.0f;
        h[kHrirLag + kReflectionLag] = 0.0f;
    }
    centre.hrirs[kHrirLag] = left_tap;
    centre.hrirs[kHrirTaps + kHrirLag] = right_tap;
    return set;
}

// A block-aligned buffer set: t holds what goes in, y collects what comes out.
struct Blocks {
    Tracks t;
    Tracks y;
    std::vector<std::vector<const float*>> in;
    std::vector<std::vector<float*>> out;
};

Blocks make_blocks(os::usize channels, os::usize frames) {
    Blocks b;
    b.t.assign(channels, std::vector<float>(frames, 0.0f));
    b.y.assign(channels, std::vector<float>(frames, 0.0f));
    for (os::usize off = 0; off + kBlock <= frames; off += kBlock) {
        std::vector<const float*> pi;
        std::vector<float*> po;
        for (os::usize c = 0; c < channels; ++c) {
            pi.push_back(b.t[c].data() + off);
            po.push_back(b.y[c].data() + off);
        }
        b.in.push_back(pi);
        b.out.push_back(po);
    }
    return b;
}

void run_all(os::ProcessingChain& chain, Blocks& b) {
    for (os::usize i = 0; i < b.in.size(); ++i) chain.process(b.in[i].data(), b.out[i].data());
}

void fill_sine(std::vector<float>& x, double amplitude, double frequency_hz) {
    const double w0 = 2.0 * kPiD * frequency_hz / static_cast<double>(kRate);
    for (os::usize n = 0; n < x.size(); ++n) {
        x[n] = static_cast<float>(amplitude * std::sin(w0 * static_cast<double>(n)));
    }
}

double peak_of(const std::vector<float>& x, os::usize from = 0) {
    double p = 0.0;
    for (os::usize n = from; n < x.size(); ++n) {
        const double v = std::fabs(static_cast<double>(x[n]));
        if (v > p) p = v;
    }
    return p;
}

long long mismatched_bytes(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return static_cast<long long>(a.size() + b.size());
    long long n = 0;
    for (os::usize i = 0; i < a.size(); ++i) {
        if (std::memcmp(&a[i], &b[i], sizeof(float)) != 0) ++n;
    }
    return n;
}

}  // namespace

int main() {
    const os::OshrSet set = build_set();
    std::string err;

    // --- stereo stream -------------------------------------------------------------
    os::ChainConfig stereo;
    stereo.sample_rate = kRate;
    stereo.channels = 2;
    stereo.channel_mask = os::kMaskStereo;
    stereo.block = kBlock;
    os::ProcessingChain chain;
    const bool prepared = chain.prepare(stereo, set, &err);
    m2test::check_true(prepared, "chain prepares for a stereo stream", err.c_str());
    m2test::check(chain.layout() == os::Layout::Stereo, "stereo mask gives the stereo layout",
                  static_cast<double>(chain.layout()), 2.0);
    m2test::check_text(chain.layout_reason(), "mask", "the mask decided the layout");
    m2test::check(chain.latency_frames() == 64, "latency is the 64-frame look-ahead",
                  static_cast<double>(chain.latency_frames()), 64.0);

    Blocks loud = make_blocks(2, 4096);
    fill_sine(loud.t[0], 1.0, 1000.0);
    fill_sine(loud.t[1], 1.0, 1000.0);
    const long long allocs_after_prepare = g_allocs.load();
    long long before = g_allocs.load();
    run_all(chain, loud);
    const long long allocs_stereo = g_allocs.load() - before;
    m2test::check(allocs_after_prepare > 0, "prepare is where buffers are sized",
                  static_cast<double>(allocs_after_prepare), 0.0);
    m2test::check(allocs_stereo == 0, "process allocates nothing (stereo)",
                  static_cast<double>(allocs_stereo), 0.0);
    const double left_peak = peak_of(loud.y[0], 1024);
    const double right_peak = peak_of(loud.y[1], 1024);
    m2test::check(left_peak > 0.1, "the left ear carries the render", left_peak, 0.1);
    m2test::check(right_peak > 0.1, "the right ear carries the render", right_peak, 0.1);
    const double stereo_peak = left_peak > right_peak ? left_peak : right_peak;
    m2test::check(stereo_peak <= static_cast<double>(kCeiling) + 0.001,
                  "true peak stays at or under -0.3 dBTP", stereo_peak, static_cast<double>(kCeiling));
    m2test::check(stereo_peak >= static_cast<double>(kCeiling) - 0.05,
                  "the limiter does act on a loud stream", stereo_peak,
                  static_cast<double>(kCeiling) - 0.05);

    // --- bypass --------------------------------------------------------------------
    os::ProcessingChain bypass_chain;
    std::string berr;
    const bool bprep = bypass_chain.prepare(stereo, set, &berr);
    bypass_chain.set_bypass(true);
    Blocks quiet = make_blocks(2, 2048);
    fill_sine(quiet.t[0], 0.3, 440.0);
    fill_sine(quiet.t[1], -0.3, 440.0);
    before = g_allocs.load();
    run_all(bypass_chain, quiet);
    const long long allocs_bypass = g_allocs.load() - before;
    const long long bypass_diff = mismatched_bytes(quiet.y[0], quiet.t[0]) +
                                  mismatched_bytes(quiet.y[1], quiet.t[1]);
    m2test::check_true(bprep && bypass_chain.bypass(), "the bypass flag is on", berr.c_str());
    m2test::check(bypass_diff == 0, "bypass is a bit-exact copy",
                  static_cast<double>(bypass_diff), 0.0);
    m2test::check(allocs_bypass == 0, "bypass allocates nothing",
                  static_cast<double>(allocs_bypass), 0.0);

    // --- 7.1 stream ----------------------------------------------------------------
    os::ChainConfig seven;
    seven.sample_rate = kRate;
    seven.channels = 8;
    seven.channel_mask = os::kMask7_1;
    seven.block = kBlock;
    os::ProcessingChain bed;
    std::string serr;
    const bool sprep = bed.prepare(seven, set, &serr);
    m2test::check_true(sprep, "chain prepares for a 7.1 stream", serr.c_str());
    m2test::check(bed.layout() == os::Layout::SevenOne, "the 7.1 mask gives the 7.1 layout",
                  static_cast<double>(bed.layout()), 8.0);
    Blocks surround = make_blocks(8, 4096);
    fill_sine(surround.t[0], 1.0, 1000.0);
    fill_sine(surround.t[1], 1.0, 1000.0);
    before = g_allocs.load();
    run_all(bed, surround);
    const long long allocs_seven = g_allocs.load() - before;
    m2test::check(allocs_seven == 0, "process allocates nothing (7.1)",
                  static_cast<double>(allocs_seven), 0.0);
    double rest = 0.0;
    for (os::usize c = 2; c < 8; ++c) rest += peak_of(surround.y[c]);
    m2test::check(rest == 0.0, "channels 2 to 7 are zeroed, the count never changes", rest, 0.0);
    const double seven_left = peak_of(surround.y[0], 1024);
    const double seven_right = peak_of(surround.y[1], 1024);
    m2test::check(seven_left > 0.1, "the 7.1 bed reaches the left ear", seven_left, 0.1);
    const double seven_peak = seven_left > seven_right ? seven_left : seven_right;
    m2test::check(seven_peak <= static_cast<double>(kCeiling) + 0.001,
                  "7.1 true peak stays at or under -0.3 dBTP", seven_peak, static_cast<double>(kCeiling));

    // --- refusals ------------------------------------------------------------------
    os::ChainConfig five = seven;
    five.channels = 6;
    five.channel_mask = os::kMask5_1;
    os::ProcessingChain r51;
    std::string e51;
    const bool p51 = r51.prepare(five, set, &e51);
    m2test::check_true(!p51 && !e51.empty(), "5.1 is refused with a reason", e51.c_str());
    os::ChainConfig quad = five;
    quad.channels = 4;
    quad.channel_mask = os::kMaskQuad;
    os::ProcessingChain rq;
    std::string eq;
    const bool pq = rq.prepare(quad, set, &eq);
    m2test::check_true(!pq && !eq.empty(), "quad is refused", eq.c_str());
    os::ChainConfig wrong_rate = stereo;
    wrong_rate.sample_rate = 44100;
    os::ProcessingChain rr;
    std::string er;
    const bool pr = rr.prepare(wrong_rate, set, &er);
    m2test::check_true(!pr && !er.empty(), "a 44.1 kHz stream against a 48 kHz set is refused", er.c_str());
    os::ProcessingChain rf;
    std::string ef;
    const bool pf = rf.prepare_from_file(stereo, "m2_chain_missing.oshr", &ef);
    m2test::check_true(!pf && !ef.empty(), "a missing .oshr is refused", ef.c_str());

    // --- .oshr file path -----------------------------------------------------------
    const char* fixture = "m2_chain_fixture.oshr";
    std::string werr;
    const bool wrote = os::write_oshr(fixture, set, &werr);
    os::ProcessingChain from_file;
    std::string ferr;
    const bool fprep = from_file.prepare_from_file(stereo, fixture, &ferr);
    m2test::check_true(wrote && fprep, "an .oshr written by the library prepares the chain",
                       (werr + ferr).c_str());
    std::remove(fixture);

    // --- determinism, reset, in-place ----------------------------------------------
    os::ProcessingChain a;
    os::ProcessingChain b;
    std::string da;
    std::string db;
    const bool pa = a.prepare(stereo, set, &da);
    const bool pb = b.prepare(stereo, set, &db);
    m2test::check_true(pa && pb, "both chains prepared", (da + db).c_str());
    Blocks x1 = make_blocks(2, 2048);
    Blocks x2 = make_blocks(2, 2048);
    fill_sine(x1.t[0], 0.5, 700.0);
    fill_sine(x1.t[1], 0.25, 1100.0);
    x2.t = x1.t;
    run_all(a, x1);
    run_all(b, x2);
    const long long det_diff = mismatched_bytes(x1.y[0], x2.y[0]) +
                               mismatched_bytes(x1.y[1], x2.y[1]);
    m2test::check(det_diff == 0, "two chains on the same input give the same bits",
                  static_cast<double>(det_diff), 0.0);
    a.reset();
    Blocks x3 = make_blocks(2, 2048);
    x3.t = x1.t;
    run_all(a, x3);
    const long long reset_diff = mismatched_bytes(x3.y[0], x2.y[0]) +
                                 mismatched_bytes(x3.y[1], x2.y[1]);
    m2test::check(reset_diff == 0, "reset() returns the chain to its starting state",
                  static_cast<double>(reset_diff), 0.0);

    Blocks inplace = make_blocks(2, 2048);
    inplace.t = x1.t;
    inplace.y = x1.t;
    os::ProcessingChain ip;
    std::string ie;
    const bool ipp = ip.prepare(stereo, set, &ie);
    for (os::usize i = 0; i < inplace.out.size(); ++i) {
        ip.process(inplace.out[i].data(), inplace.out[i].data());
    }
    const long long ip_diff = mismatched_bytes(inplace.y[0], x2.y[0]) +
                              mismatched_bytes(inplace.y[1], x2.y[1]);
    m2test::check(ip_diff == 0, "in-place processing matches out-of-place",
                  static_cast<double>(ip_diff), 0.0);
    m2test::check_true(ipp, "the in-place chain prepared", ie.c_str());

    const os::usize ws_before = a.working_set_bytes();
    Blocks wsb = make_blocks(2, 1024);
    fill_sine(wsb.t[0], 0.2, 330.0);
    run_all(a, wsb);
    m2test::check(a.working_set_bytes() == ws_before, "the working set does not grow while processing",
                  static_cast<double>(a.working_set_bytes()), static_cast<double>(ws_before));
    m2test::check(ws_before > 0, "the working set is sized at prepare time",
                  static_cast<double>(ws_before), 0.0);

    // --- mono ----------------------------------------------------------------------
    os::ChainConfig mono;
    mono.sample_rate = kRate;
    mono.channels = 1;
    mono.channel_mask = os::kMaskMono;
    mono.block = kBlock;
    os::ProcessingChain m;
    std::string me;
    const bool mp = m.prepare(mono, set, &me);
    Blocks monob = make_blocks(1, 2048);
    fill_sine(monob.t[0], 0.5, 500.0);
    run_all(m, monob);
    m2test::check_true(mp, "chain prepares for a mono stream", me.c_str());
    m2test::check(m.layout() == os::Layout::Mono, "the mono mask gives the mono layout",
                  static_cast<double>(m.layout()), 1.0);
    const double mono_peak = peak_of(monob.y[0], 512);
    m2test::check(mono_peak > 0.1, "mono is upmixed and rendered through the centre pair", mono_peak, 0.1);

    // --- review R9: a mono endpoint carries the mean of the two ears -----------------
    // The two ears of one direction differ, so a mono stream cannot quietly keep one of them.
    // Two sets whose centre pair differs only in the right ear pin the rule to a fixed
    // ratio: mean -> (0.5 + 0.25) / (0.5 + 0.0) = 1.5, one ear only -> 1.0.
    const os::OshrSet asym = build_set_pair(0.5f, 0.25f);
    const os::OshrSet half = build_set_pair(0.5f, 0.0f);
    os::ProcessingChain ma;
    os::ProcessingChain mb;
    std::string mae;
    std::string mbe;
    const bool map = ma.prepare(mono, asym, &mae);
    const bool mbp = mb.prepare(mono, half, &mbe);
    Blocks ab = make_blocks(1, 2048);
    Blocks bb = make_blocks(1, 2048);
    fill_sine(ab.t[0], 0.2, 500.0);
    bb.t = ab.t;
    bool mr = map && mbp;
    std::string mre = map ? mbe : mae;
    if (mr) {
        run_all(ma, ab);
        run_all(mb, bb);
    }
    m2test::check_true(mr, "R9 mono chains prepared", mre.c_str());
    const double asym_peak = peak_of(ab.y[0], 512);
    const double half_peak = peak_of(bb.y[0], 512);
    const double ear_ratio = half_peak > 1e-9 ? asym_peak / half_peak : 0.0;
    m2test::check(std::fabs(ear_ratio - 1.5) < 0.01,
                  "R9 a mono endpoint is the mean of the two ears", ear_ratio, 1.5);

    // --- review R4: leaving bypass starts from silence -------------------------------
    // While bypassed the stages do not run, so their delay lines still hold the audio from
    // before the switch. Silence in after the switch back must give exact silence out,
    // not 15-17 ms of stale surround, a convolution tail and 64 old limiter frames.
    os::ProcessingChain s;
    std::string se;
    const bool sp = s.prepare(stereo, set, &se);
    Blocks pre_bypass = make_blocks(2, 2048);
    fill_sine(pre_bypass.t[0], 0.8, 440.0);
    run_all(s, pre_bypass);
    s.set_bypass(true);
    Blocks during = make_blocks(2, 512);
    run_all(s, during);
    s.set_bypass(false);
    Blocks after = make_blocks(2, 2048);
    run_all(s, after);
    m2test::check_true(sp, "R4 chain prepared", se.c_str());
    const double stale = std::max(peak_of(after.y[0]), peak_of(after.y[1]));
    m2test::check(stale == 0.0, "R4 silence after leaving bypass is exact silence", stale, 0.0);

    return m2test::finish("m2_chain");
}
