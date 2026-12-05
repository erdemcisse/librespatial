// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// The built-in procedural HRIR set feeds the failure ladder's first rung: with no readable
// .oshr the chain still has to render something we checked. The Python tool emits the same
// set, so this test runs the tool, reads the container and compares it tap for tap with the
// C++ set at 48 kHz - a divergence there means the two implementations drifted.
//
// usage: os_m2_procedural <python-exe> <path-to-hrtf-convert.py> <scratch-file.oshr>

#ifdef _WIN32
#include <process.h>
#else
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "m2_check.h"
#include "os/oshr.h"
#include "os/procedural.h"

namespace {

// Runs argv[0] with argv and waits; returns its exit code, or -1 when it could not be started
// or did not exit normally. No shell is involved on either platform, so paths need no quoting.
int RunAndWait(const char* const* argv) {
#ifdef _WIN32
    return static_cast<int>(_spawnv(_P_WAIT, argv[0], argv));
#else
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, const_cast<char* const*>(argv), environ) != 0) {
        return -1;
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

}  // namespace

namespace {

// Woodworth + head shadow, the numbers the Python selftest pins as well.
constexpr os::u32 kRate = 48000;

bool SameTaps(const os::OshrPosition& a, const os::OshrPosition& b) {
    if (a.hrirs.size() != b.hrirs.size()) return false;
    if (a.hrirs.empty()) return false;
    return std::memcmp(a.hrirs.data(), b.hrirs.data(), a.hrirs.size() * sizeof(os::f32)) == 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::printf("usage: os_m2_procedural <python> <hrtf-convert.py> <scratch.oshr>\n");
        return 2;
    }
    const std::string python = argv[1];
    const std::string tool = argv[2];
    const std::string scratch = argv[3];

    // Spawn the interpreter directly, not through cmd: a command that starts with a quoted path
    // goes through cmd's own quote-stripping, which turns the first argument into garbage.
    const char* arguments[] = {python.c_str(), tool.c_str(), "--emit",    scratch.c_str(),
                               "--layout",    "7.1",        "--rate",    "48000",
                               nullptr};
    const int rc = RunAndWait(arguments);
    m2test::check(rc == 0, "the python tool emits a 7.1 set", static_cast<double>(rc), 0.0);
    if (rc != 0) return m2test::finish("m2_procedural");

    os::OshrSet emitted;
    std::string error;
    const bool read_ok = os::read_oshr(scratch, &emitted, &error);
    m2test::check_true(read_ok, "the emitted container reads back", read_ok ? "ok" : error.c_str());
    if (!read_ok) return m2test::finish("m2_procedural");

    const os::OshrSet builtin = os::make_procedural_set(kRate);

    m2test::check(emitted.sample_rate == kRate, "emitted rate is the stream rate",
                  emitted.sample_rate, kRate);
    m2test::check(builtin.sample_rate == kRate, "built-in rate is the stream rate",
                  builtin.sample_rate, kRate);
    m2test::check(emitted.ir_len == os::kProceduralTaps, "emitted tap count is 128",
                  emitted.ir_len, os::kProceduralTaps);
    m2test::check(builtin.ir_len == os::kProceduralTaps, "built-in tap count is 128",
                  builtin.ir_len, os::kProceduralTaps);
    m2test::check(emitted.frames() == 7, "emitted set has the seven 7.1 directions",
                  static_cast<double>(emitted.frames()), 7.0);
    m2test::check(builtin.frames() == emitted.frames(), "built-in set has the same directions",
                  static_cast<double>(builtin.frames()), static_cast<double>(emitted.frames()));

    int mismatched_azimuth = -1;
    int mismatched_taps = -1;
    int unbounded = -1;
    const os::usize pairs = emitted.frames() < builtin.frames() ? emitted.frames() : builtin.frames();
    for (os::usize p = 0; p < pairs; ++p) {
        const os::OshrPosition& e = emitted.positions[p];
        const os::OshrPosition& b = builtin.positions[p];
        if (e.azimuth_deg != b.azimuth_deg || e.elevation_deg != b.elevation_deg) {
            if (mismatched_azimuth < 0) mismatched_azimuth = static_cast<int>(p);
        }
        if (!SameTaps(e, b) && mismatched_taps < 0) mismatched_taps = static_cast<int>(p);
        if (b.hrirs.size() != 2 * builtin.ir_len && unbounded < 0) unbounded = static_cast<int>(p);
    }
    m2test::check(mismatched_azimuth < 0, "azimuths and elevations match the tool",
                  mismatched_azimuth, -1.0);
    m2test::check(mismatched_taps < 0, "every tap matches the tool bit for bit", mismatched_taps,
                  -1.0);
    m2test::check(unbounded < 0, "every pair fills exactly two bounded ears", unbounded, -1.0);

    // The maths the set promises, as numbers a reader can check by hand.
    m2test::check(os::procedural_itd_samples(90.0f, kRate) == 31, "woodworth: 90 deg is 31 samples",
                  os::procedural_itd_samples(90.0f, kRate), 31.0);
    m2test::check(os::procedural_itd_samples(30.0f, kRate) == 13, "woodworth: 30 deg is 13 samples",
                  os::procedural_itd_samples(30.0f, kRate), 13.0);
    m2test::check(os::procedural_itd_samples(0.0f, kRate) == 0, "woodworth: front has no delay",
                  os::procedural_itd_samples(0.0f, kRate), 0.0);
    m2test::check(os::procedural_itd_samples(-135.0f, kRate) == 31,
                  "woodworth: behind the head is clamped to 90 deg",
                  os::procedural_itd_samples(-135.0f, kRate), 31.0);

    // Slot 5 of the emitted set is the left side (+/-90): near ear at 30, far ear 31 later.
    if (emitted.frames() >= 6) {
        const os::OshrPosition& sl = emitted.positions[5];
        const os::f32* left = sl.hrirs.data();
        const os::f32* right = sl.hrirs.data() + emitted.ir_len;
        const os::usize near_lag = os::find_onset(left, 1, emitted.ir_len);
        const os::usize far_lag = os::find_onset(right, 1, emitted.ir_len);
        m2test::check(near_lag == os::kProceduralLag, "the set carries the 30-sample measurement lag",
                      static_cast<double>(near_lag), static_cast<double>(os::kProceduralLag));
        m2test::check(static_cast<long>(far_lag) - static_cast<long>(near_lag) == 31,
                      "the ITD is in the set", static_cast<double>(far_lag - near_lag), 31.0);
    }

    // Above 96 kHz the 128-tap budget cannot hold a 90-degree ITD, so the set grows instead of
    // writing past the end of an ear: the bug the m2_chain fixture just had.
    const os::OshrSet high = os::make_procedural_set(192000);
    const os::usize want_taps =
        os::kProceduralLag + os::procedural_itd_samples(90.0f, 192000) + os::kProceduralReflection + 1;
    m2test::check(high.ir_len >= want_taps, "192 kHz grows the tap count",
                  static_cast<double>(high.ir_len), static_cast<double>(want_taps));
    bool high_bounded = high.frames() == 7;
    for (os::usize p = 0; p < high.frames(); ++p) {
        if (high.positions[p].hrirs.size() != 2 * high.ir_len) high_bounded = false;
    }
    m2test::check_true(high_bounded, "192 kHz keeps every write inside its ears", "bounded");

    const os::OshrSet empty = os::make_procedural_set(0);
    m2test::check(empty.frames() == 0, "a zero rate yields no positions",
                  static_cast<double>(empty.frames()), 0.0);

    std::remove(scratch.c_str());
    return m2test::finish("m2_procedural");
}
