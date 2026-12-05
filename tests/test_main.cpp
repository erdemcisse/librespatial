// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
// Unit checks for the M0 DSP core. No test framework: one binary, printed measurements,
// non-zero exit on any failure. Every numeric reference here is computed with code that is
// independent of the implementation under test (naive DFT / direct time-domain convolution).
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "os/biquad.h"
#include "os/convolution.h"
#include "os/fft.h"
#include "os/layout.h"
#include "os/oshr.h"

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool ok, const char* name, double measured, double limit, const char* unit) {
    ++g_checks;
    if (!ok) ++g_failures;
    std::printf("%-4s %-46s measured %12.6f %-7s limit %10.6f\n", ok ? "PASS" : "FAIL", name,
                measured, unit, limit);
    std::fflush(stdout);
}

void check_true(bool ok, const char* name, const char* detail) {
    ++g_checks;
    if (!ok) ++g_failures;
    std::printf("%-4s %-46s %s\n", ok ? "PASS" : "FAIL", name, detail);
    std::fflush(stdout);
}

double dtft_abs_db(const std::vector<float>& h, double sample_rate, double freq) {
    const double w = 2.0 * 3.14159265358979323846 * freq / sample_rate;
    std::complex<double> acc(0.0, 0.0);
    for (size_t n = 0; n < h.size(); ++n) acc += double(h[n]) * std::polar(1.0, -w * double(n));
    return 20.0 * std::log10(std::max(std::abs(acc), 1e-30));
}

void test_layout() {
    check_true(os::layout_from_channels(8) == os::Layout::SevenOne, "layout: 8ch -> 7.1", "");
    check_true(os::layout_from_channels(3) == os::Layout::Unknown, "layout: 3ch -> unknown", "");
    check_true(os::is_renderable(os::Layout::FiveOne), "layout: 5.1 renderable", "");
    check_true(!os::is_renderable(os::Layout::Unknown), "layout: unknown not renderable", "");
}

void test_fft() {
    constexpr size_t n = 256;
    os::Fft fft(n);
    std::vector<std::complex<float>> data(n);
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    for (auto& v : data) v = {dist(rng), dist(rng)};
    const auto original = data;
    fft.forward(data.data());
    fft.inverse(data.data());
    double worst = 0.0;
    for (size_t i = 0; i < n; ++i) worst = std::max(worst, double(std::abs(data[i] - original[i])));
    check(worst <= 1e-6, "fft: round-trip error", worst, 1e-6, "abs");

    // a single complex exponential must land in exactly one bin
    std::vector<std::complex<float>> tone(n, {0.0f, 0.0f});
    for (size_t i = 0; i < n; ++i) tone[i] = std::polar(1.0f, float(2.0 * 3.14159265358979323846 * 5.0 * double(i) / double(n)));
    fft.forward(tone.data());
    double peak_bin = 0.0, other = 0.0;
    for (size_t i = 0; i < n; ++i) {
        if (i == 5) peak_bin = std::abs(tone[i]);
        else other = std::max(other, double(std::abs(tone[i])));
    }
    check(peak_bin / std::max(other, 1e-12) >= 1e5, "fft: tone isolation", peak_bin / std::max(other, 1e-12), 1e5, "ratio");
}

void test_biquad() {
    constexpr double fs = 48000.0;
    const double f0 = 1000.0, gain_db = 6.0, q = 1.0;
    const auto c = os::peaking(fs, f0, gain_db, q);

    // (a) time-domain filtering vs the design target |H(f0)| = 10^(G/20) = A^2
    std::vector<float> impulse(4096, 0.0f);
    impulse[0] = 1.0f;
    os::BiquadState st;
    std::vector<float> ir(impulse.size());
    for (size_t i = 0; i < impulse.size(); ++i) ir[i] = os::biquad_step(c, st, impulse[i]);
    const double measured_gain = dtft_abs_db(ir, fs, f0);
    check(std::fabs(measured_gain - gain_db) <= 0.05, "biquad: peaking gain at f0", std::fabs(measured_gain - gain_db), 0.05, "dB");
    const double dc = dtft_abs_db(ir, fs, 1.0);
    check(std::fabs(dc) <= 0.05, "biquad: peaking unity at DC", std::fabs(dc), 0.05, "dB");
    const double nyq = dtft_abs_db(ir, fs, fs / 2.0 - 1.0);
    check(std::fabs(nyq) <= 0.10, "biquad: peaking unity at Nyquist", std::fabs(nyq), 0.10, "dB");

    // (b) magnitude_db() agrees with the time-domain path at 24 probe frequencies
    double worst = 0.0;
    for (int i = 1; i < 24; ++i) {
        const double f = fs * 0.5 * double(i) / 24.0;
        worst = std::max(worst, std::fabs(dtft_abs_db(ir, fs, f) - os::magnitude_db(c, fs, f)));
    }
    check(worst <= 0.01, "biquad: analyser vs impulse response", worst, 0.01, "dB");

    // (c) a 0 dB cascade must be transparent
    os::BiquadCascade cascade;
    cascade.set_coeffs({os::peaking(fs, 250.0, 0.0, 0.7), os::high_shelf(fs, 6000.0, 0.0)});
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> dist(-0.5f, 0.5f);
    std::vector<float> a(512), b(512);
    for (size_t i = 0; i < a.size(); ++i) a[i] = b[i] = dist(rng);
    float* chans[2] = {a.data(), b.data()};
    cascade.process(chans, 2, a.size());
    double err = 0.0;
    for (size_t i = 0; i < a.size(); ++i) err = std::max(err, double(std::fabs(a[i] - b[i])));
    check(err <= 1e-9, "biquad: 0 dB cascade is transparent", err, 1e-9, "abs");
}

std::vector<float> naive_convolve(const std::vector<float>& x, const std::vector<float>& h) {
    std::vector<float> y(x.size(), 0.0f);
    for (size_t n = 0; n < x.size(); ++n) {
        double acc = 0.0;
        for (size_t t = 0; t < h.size() && t <= n; ++t) acc += double(h[t]) * double(x[n - t]);
        y[n] = static_cast<float>(acc);
    }
    return y;
}

void test_convolution() {
    constexpr size_t kBlock = 128;
    constexpr size_t kTaps = 300;
    constexpr size_t kIn = 2, kOut = 2;
    constexpr size_t kFrames = 2048;

    std::mt19937 rng(99);
    std::uniform_real_distribution<float> dist(-0.3f, 0.3f);

    std::vector<float> ir(kOut * kIn * kTaps);
    for (auto& v : ir) v = dist(rng);

    std::vector<float> x(kIn * kFrames);
    for (auto& v : x) v = dist(rng);

    os::ConvolverMatrix conv;
    const bool prepared = conv.prepare(kIn, kOut, kTaps, ir.data(), kBlock);
    check_true(prepared, "convolver: prepare", prepared ? "ok" : "failed");
    if (!prepared) return;
    check_true(conv.partitions() == 3, "convolver: 300 taps / 128 -> 3 partitions",
               std::to_string(conv.partitions()).c_str());

    std::vector<float> out(kOut * kFrames, 0.0f);
    std::vector<float> in_block(kIn * kBlock), out_block(kOut * kBlock);
    std::vector<const float*> in_ptrs(kIn);
    std::vector<float*> out_ptrs(kOut);
    for (size_t c = 0; c < kIn; ++c) in_ptrs[c] = in_block.data() + c * kBlock;
    for (size_t c = 0; c < kOut; ++c) out_ptrs[c] = out_block.data() + c * kBlock;

    for (size_t base = 0; base < kFrames; base += kBlock) {
        for (size_t c = 0; c < kIn; ++c)
            for (size_t n = 0; n < kBlock; ++n) in_block[c * kBlock + n] = x[c * kFrames + base + n];
        conv.process(in_ptrs.data(), out_ptrs.data());
        for (size_t c = 0; c < kOut; ++c)
            for (size_t n = 0; n < kBlock; ++n) out[c * kFrames + base + n] = out_block[c * kBlock + n];
    }

    double worst = 0.0;
    for (size_t o = 0; o < kOut; ++o) {
        for (size_t i = 0; i < kIn; ++i) {
            std::vector<float> xs(x.begin() + i * kFrames, x.begin() + (i + 1) * kFrames);
            std::vector<float> hs(ir.begin() + (o * kIn + i) * kTaps, ir.begin() + (o * kIn + i + 1) * kTaps);
            const auto ref = naive_convolve(xs, hs);
            for (size_t n = 0; n < kFrames; ++n) worst = std::max(worst, double(std::fabs(ref[n])));
            for (size_t n = 0; n < kFrames; ++n)
                worst = std::max(worst, double(std::fabs(out[o * kFrames + n] - 0.0)));
        }
    }
    // compare per output channel: out[o] is the sum over inputs of the naive results
    double err = 0.0, scale = 0.0;
    for (size_t o = 0; o < kOut; ++o) {
        std::vector<double> acc(kFrames, 0.0);
        for (size_t i = 0; i < kIn; ++i) {
            std::vector<float> xs(x.begin() + i * kFrames, x.begin() + (i + 1) * kFrames);
            std::vector<float> hs(ir.begin() + (o * kIn + i) * kTaps, ir.begin() + (o * kIn + i + 1) * kTaps);
            const auto ref = naive_convolve(xs, hs);
            for (size_t n = 0; n < kFrames; ++n) acc[n] += double(ref[n]);
        }
        for (size_t n = 0; n < kFrames; ++n) {
            err = std::max(err, std::fabs(acc[n] - double(out[o * kFrames + n])));
            scale = std::max(scale, std::fabs(acc[n]));
        }
    }
    const double rel_db = 20.0 * std::log10(std::max(err / std::max(scale, 1e-12), 1e-12));
    check(rel_db <= -100.0, "convolver: vs naive direct convolution", rel_db, -100.0, "dBFS rel");
    (void)worst;
}

void test_convolution_latency() {
    constexpr size_t kBlock = 128;
    constexpr size_t kFrames = 1024;
    const float ir[4] = {1.0f, 0.0f, 0.0f, 1.0f};  // identity matrix, 1 tap
    os::ConvolverMatrix conv;
    if (!conv.prepare(2, 2, 1, ir, kBlock)) {
        check_true(false, "convolver: delta prepare", "failed");
        return;
    }
    std::vector<float> in(2 * kFrames, 0.0f), out(2 * kFrames, 0.0f);
    in[0] = 1.0f;
    in[kFrames + 5] = 0.5f;
    std::vector<float> ib(2 * kBlock), ob(2 * kBlock);
    const float* ip[2] = {ib.data(), ib.data() + kBlock};
    float* op[2] = {ob.data(), ob.data() + kBlock};
    for (size_t base = 0; base < kFrames; base += kBlock) {
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) ib[c * kBlock + n] = in[c * kFrames + base + n];
        conv.process(ip, op);
        for (size_t c = 0; c < 2; ++c)
            for (size_t n = 0; n < kBlock; ++n) out[c * kFrames + base + n] = ob[c * kBlock + n];
    }
    double err = 0.0;
    for (size_t i = 0; i < in.size(); ++i) err = std::max(err, double(std::fabs(in[i] - out[i])));
    check(err <= 1e-6, "convolver: identity IR adds no latency/shift", err, 1e-6, "abs");
}

void test_oshr() {
    os::OshrSet set;
    set.sample_rate = 48000;
    set.ir_len = 64;
    set.metadata_json = R"({"name":"synthetic","licence":"Apache-2.0","author":"test"})";
    for (int p = 0; p < 3; ++p) {
        os::OshrPosition pos;
        pos.azimuth_deg = float(p * 30 - 30);
        pos.elevation_deg = 0.0f;
        pos.hrirs.resize(2 * 64);
        for (size_t i = 0; i < pos.hrirs.size(); ++i) pos.hrirs[i] = float(std::sin(0.1 * double(i + p)));
        set.positions.push_back(std::move(pos));
    }
    const std::string path = "oshr_roundtrip_test.oshr";
    std::string err;
    const bool wrote = os::write_oshr(path, set, &err);
    check_true(wrote, "oshr: write", wrote ? "ok" : err.c_str());
    if (!wrote) return;

    os::OshrSet read_back;
    const bool read = os::read_oshr(path, &read_back, &err);
    check_true(read, "oshr: read", read ? "ok" : err.c_str());
    if (!read) return;

    check_true(read_back.sample_rate == 48000 && read_back.ir_len == 64 && read_back.positions.size() == 3,
               "oshr: header fields restored", "");
    check_true(read_back.metadata_json == set.metadata_json, "oshr: metadata restored", "");

    double worst = 0.0;
    for (size_t p = 0; p < set.positions.size(); ++p)
        for (size_t i = 0; i < set.positions[p].hrirs.size(); ++i)
            worst = std::max(worst, double(std::fabs(set.positions[p].hrirs[i] - read_back.positions[p].hrirs[i])));
    check(worst == 0.0, "oshr: payload is bit-exact", worst, 0.0, "abs");

    // corrupt one payload byte -> checksum must reject it
    std::FILE* f = std::fopen(path.c_str(), "r+b");
    if (f != nullptr) {
        std::fseek(f, 200, SEEK_SET);
        const int byte = 0x7f;
        std::fwrite(&byte, 1, 1, f);
        std::fclose(f);
    }
    os::OshrSet corrupt;
    const bool rejected = !os::read_oshr(path, &corrupt, &err);
    check_true(rejected, "oshr: corrupted payload rejected", rejected ? err.c_str() : "ACCEPTED (bug)");
    std::remove(path.c_str());
}

// Windows reads a narrow path passed to std::fopen in the ANSI code page, so a UTF-8 path only
// reaches the intended file when the implementation widens it first. The directory below holds
// two characters that the ANSI code page cannot represent.
#if defined(_WIN32)
std::wstring WideFromUtf8Test(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(),
                                          static_cast<int>(text.size()), nullptr, 0);
    if (chars <= 0) return std::wstring();
    std::wstring wide(static_cast<size_t>(chars), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), static_cast<int>(text.size()),
                        wide.data(), chars);
    return wide;
}
#endif

void test_oshr_utf8_path() {
    // U+4E2D U+6587, UTF-8 E4 B8 AD E6 96 87.
    const std::string dir_name = "oshr-utf8-\xE4\xB8\xAD\xE6\x96\x87";
    const std::string path_utf8 = dir_name + "/roundtrip.oshr";
#if defined(_WIN32)
    const std::filesystem::path dir_path(WideFromUtf8Test(dir_name));
#else
    const std::filesystem::path dir_path(dir_name);
#endif
    std::error_code ec;
    std::filesystem::remove_all(dir_path, ec);
    ec.clear();
    const bool made = std::filesystem::create_directories(dir_path, ec);
    check_true(made, "oshr utf8: create the non-ASCII directory", ec ? ec.message().c_str() : "");

    os::OshrSet set;
    set.sample_rate = 48000;
    set.ir_len = 64;
    set.metadata_json = R"({"name":"synthetic","licence":"Apache-2.0","author":"test"})";
    for (int p = 0; p < 3; ++p) {
        os::OshrPosition pos;
        pos.azimuth_deg = float(p * 30 - 30);
        pos.elevation_deg = 0.0f;
        pos.hrirs.resize(2 * 64);
        for (size_t i = 0; i < pos.hrirs.size(); ++i) pos.hrirs[i] = float(std::sin(0.1 * double(i + p)));
        set.positions.push_back(std::move(pos));
    }

    std::string err;
    const bool wrote = os::write_oshr(path_utf8, set, &err);
    check_true(wrote, "oshr utf8: write under a non-ASCII directory", wrote ? "ok" : err.c_str());

    os::OshrSet read_back;
    const bool read = os::read_oshr(path_utf8, &read_back, &err);
    check_true(read, "oshr utf8: read it back", read ? "ok" : err.c_str());

    if (read) {
        check_true(read_back.sample_rate == 48000 && read_back.ir_len == 64 &&
                       read_back.positions.size() == 3,
                   "oshr utf8: header fields restored", "");
        check_true(read_back.metadata_json == set.metadata_json, "oshr utf8: metadata restored", "");
        bool same = read_back.positions.size() == set.positions.size();
        for (size_t p = 0; p < set.positions.size() && same; ++p) {
            same = read_back.positions[p].hrirs.size() == set.positions[p].hrirs.size();
            for (size_t i = 0; i < set.positions[p].hrirs.size() && same; ++i) {
                same = read_back.positions[p].hrirs[i] == set.positions[p].hrirs[i];
            }
        }
        check_true(same, "oshr utf8: payload is bit-exact", "");
    }

    std::filesystem::remove_all(dir_path, ec);
    check_true(!std::filesystem::exists(dir_path), "oshr utf8: cleanup", ec ? ec.message().c_str() : "");
}

// Part 2 of the live-run follow-up: the reader has to say which failure it hit, because the APO
// log carries that string into the live trace (docs/ARCHITECTURE.md section 7).
void test_oshr_read_errors() {
    std::string err;
    os::OshrSet set;
    os::OshrReadError detail;

    const std::string missing = "oshr-errors-missing.oshr";
    std::remove(missing.c_str());
    err.clear();
    const bool absent = !os::read_oshr(missing, &set, &err, &detail);
    check_true(absent, "oshr errors: a missing file is refused", absent ? "refused" : "ACCEPTED (bug)");
    check_true(detail.status == os::OshrReadStatus::NotFound,
               "oshr errors: a missing file reports NotFound", err.c_str());
    check_true(err == "oshr: set file not found",
               "oshr errors: the missing-file message says so", err.c_str());

#if defined(_WIN32)
    // An existing name the reader cannot open for reading: Win32 reports access denied (5). A
    // directory without FILE_FLAG_BACKUP_SEMANTICS does exactly that, no DACL edits needed.
    const std::string dir_path = "oshr-errors-directory";
    std::error_code dir_ec;
    std::filesystem::create_directory(dir_path, dir_ec);
    err.clear();
    const bool denied = !os::read_oshr(dir_path, &set, &err, &detail);
    check_true(denied, "oshr errors: an unreadable target is refused", denied ? "refused" : "ACCEPTED (bug)");
    check_true(detail.status == os::OshrReadStatus::AccessDenied,
               "oshr errors: it reports AccessDenied", err.c_str());
    check_true(detail.win32 == 5u, "oshr errors: AccessDenied carries the Win32 code", err.c_str());
    check_true(err == "oshr: set file access denied (win32 5)",
               "oshr errors: the denied message names the code", err.c_str());
    std::filesystem::remove(dir_path, dir_ec);

    // A live holder with no sharing: the open fails with a sharing violation (32), which is
    // neither "not found" nor "denied" - it is an I/O failure and has to say so.
    const std::string held_path = "oshr-errors-held.oshr";
    HANDLE held = CreateFileW(L"oshr-errors-held.oshr", GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    check_true(held != INVALID_HANDLE_VALUE, "oshr errors: the exclusive holder opens", "");
    if (held != INVALID_HANDLE_VALUE) {
        err.clear();
        const bool io_failed = !os::read_oshr(held_path, &set, &err, &detail);
        check_true(io_failed, "oshr errors: a sharing violation is refused",
                   io_failed ? "refused" : "ACCEPTED (bug)");
        check_true(detail.status == os::OshrReadStatus::IoError,
                   "oshr errors: it reports IoError", err.c_str());
        check_true(detail.win32 == 32u, "oshr errors: IoError carries the Win32 code", err.c_str());
        check_true(err == "oshr: set file unreadable (win32 32)",
                   "oshr errors: the I/O message names the code", err.c_str());
        CloseHandle(held);
    }
    std::remove(held_path.c_str());
#endif

    const std::string header_path = "oshr-errors-header.oshr";
    // Longer than a header on purpose: this case is about the magic, not about truncation.
    const char not_a_set[] = "NOPE0123456789abcdefghijklmnopqrstuvwxyz";
    if (std::FILE* bad = std::fopen(header_path.c_str(), "wb")) {
        std::fwrite(not_a_set, 1, sizeof(not_a_set) - 1, bad);
        std::fclose(bad);
    }
    err.clear();
    const bool bad_header = !os::read_oshr(header_path, &set, &err, &detail);
    check_true(bad_header, "oshr errors: a file that is not a set is refused",
               bad_header ? "refused" : "ACCEPTED (bug)");
    check_true(detail.status == os::OshrReadStatus::BadHeader,
               "oshr errors: it reports BadHeader", err.c_str());
    check_true(err == "oshr: bad magic",
               "oshr errors: the header message says what is wrong", err.c_str());
    std::remove(header_path.c_str());

    os::OshrSet source;
    source.sample_rate = 48000;
    source.ir_len = 64;
    source.metadata_json = R"({"name":"synthetic","licence":"Apache-2.0","author":"test"})";
    for (int p = 0; p < 2; ++p) {
        os::OshrPosition pos;
        pos.azimuth_deg = float(p * 30);
        pos.hrirs.resize(2 * 64);
        for (std::size_t i = 0; i < pos.hrirs.size(); ++i) pos.hrirs[i] = float(std::sin(0.1 * double(i + p)));
        source.positions.push_back(std::move(pos));
    }
    const std::string payload_path = "oshr-errors-payload.oshr";
    std::string write_error;
    const bool wrote = os::write_oshr(payload_path, source, &write_error);
    check_true(wrote, "oshr errors: the payload fixture writes", write_error.c_str());
    if (wrote) {
        if (std::FILE* f = std::fopen(payload_path.c_str(), "r+b")) {
            std::fseek(f, 200, SEEK_SET);
            const int byte = 0x7f;
            std::fwrite(&byte, 1, 1, f);
            std::fclose(f);
        }
        err.clear();
        const bool corrupt = !os::read_oshr(payload_path, &set, &err, &detail);
        check_true(corrupt, "oshr errors: a corrupted payload is refused",
                   corrupt ? "refused" : "ACCEPTED (bug)");
        check_true(detail.status == os::OshrReadStatus::BadPayload,
                   "oshr errors: it reports BadPayload", err.c_str());
        check_true(err == "oshr: checksum mismatch",
                   "oshr errors: the payload message says what is wrong", err.c_str());
        std::remove(payload_path.c_str());
    }

    // A real short read needs an I/O fault an offline test cannot provoke, so that branch is
    // covered through the formatter it shares with the reader: status and both byte counts.
    os::OshrReadError short_read;
    short_read.status = os::OshrReadStatus::ShortRead;
    short_read.bytes_read = 10;
    short_read.bytes_expected = 64;
    check_true(os::OshrReadMessage(short_read) == "oshr: short read (10 of 64 bytes)",
               "oshr errors: the short-read message names both byte counts",
               os::OshrReadMessage(short_read).c_str());
}

void test_onset() {
    constexpr size_t kCh = 2, kLen = 128;
    std::vector<float> ir(kCh * kLen, 0.0f);
    // main arrival at lag 30, a pre-echo-free tail
    for (size_t n = 0; n < 40; ++n) {
        const float v = float(std::exp(-0.08 * double(n)) * std::cos(0.4 * double(n)));
        ir[30 + n] += v;
        ir[kLen + 30 + n] += 0.8f * v;
    }
    const size_t onset = os::find_onset(ir.data(), kCh, kLen);
    check(onset == 30, "oshr: onset of delayed IR", double(onset), 30.0, "samples");

    const bool aligned = os::align_onset(&ir, kCh, kLen, onset);
    check_true(aligned, "oshr: align_onset", aligned ? "ok" : "failed");
    check(os::find_onset(ir.data(), kCh, kLen) == 0, "oshr: onset zero after alignment",
          double(os::find_onset(ir.data(), kCh, kLen)), 0.0, "samples");
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("== LibreSpatial core unit checks ==\n");
    if (argc > 1) {
        // Interop check: read a container produced by tools/hrtf-convert.py, proving the
        // two independent implementations of the format agree.
        os::OshrSet set;
        std::string err;
        const bool ok = os::read_oshr(argv[1], &set, &err);
        check_true(ok, "interop: python-written .oshr readable by C++", ok ? err.c_str() : err.c_str());
        if (ok) {
            std::printf("       rate=%u ir_len=%u positions=%zu metadata=%s\n", set.sample_rate,
                        set.ir_len, set.positions.size(), set.metadata_json.c_str());
        }
        std::printf("== %d checks, %d failed ==\n", g_checks, g_failures);
        return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    test_layout();
    test_fft();
    test_biquad();
    test_convolution();
    test_convolution_latency();
    test_oshr();
    test_oshr_utf8_path();
    test_oshr_read_errors();
    test_onset();
    std::printf("== %d checks, %d failed ==\n", g_checks, g_failures);
    return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
