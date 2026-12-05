// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// WP13: the M2 chain inside the APO, without audiodg. Three things this test owns that the
// chain host does not:
//
//  1. Re-blocking and latency. The engine's period is not 128 frames; the stage adapts any block
//     size behind a fixed one-block delay and reports 192 frames (128 adapter + 64 limiter) as
//     its latency (owner decision D10).
//  2. The failure ladder. Channel counts the chain refuses (4 and 6) and a failed prepare fall
//     back to the identity stage, with exactly one non-RT log line, and a failed relock leaves
//     the running configuration untouched (docs/ARCHITECTURE.md section 3, rungs 1 and 3).
//  3. The RT rules with numbers: zero heap allocations inside APOProcess, bit-exact bypass, and
//     a resume that starts from silence (R4).
//
// usage: os_chain_spatial <osapo_test.dll> <MockChildApo.dll> <child-clsid> <marker> <log-dir>
//        <mode>   mode: engaged (mock child) | fallback (no child) | file (a set file at the stream
//                 rate, written into a private product root)
#include <windows.h>

#include <audioenginebaseapo.h>
#include <objbase.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fake_media_type.h"
#include "os/oshr.h"
#include "os/procedural.h"

namespace {

using test_support::FakeMediaType;
using test_support::kSubtypePcm;

constexpr CLSID kProductClsid = {
    0x7f3c1a52, 0x9b21, 0x4a11, {0x8e, 0x5e, 0x2c, 0x44, 0x91, 0x1d, 0x6a, 0xe0}};
constexpr UINT32 kBufferValid = 0;
constexpr UINT32 kBufferSilent = 1;
constexpr HNSTIME kStageLatency = 40000;  // 192 frames at 48 kHz: 128 adapter + 64 limiter
constexpr HNSTIME kMockLatency = 12345;
constexpr LONG kMask7_1 = 0x63F;

int g_failures = 0;

void Check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

std::wstring Widen(const char* text) {
    if (text == nullptr) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), needed);
    if (!out.empty() && out.back() == L'\0') out.pop_back();
    return out;
}

std::string ReadText(const std::wstring& path) {
    std::ifstream file(path);
    if (!file.is_open()) return {};
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

int CountOccurrences(const std::string& text, const char* needle) {
    int count = 0;
    std::size_t at = 0;
    const std::size_t width = std::strlen(needle);
    while (width != 0 && (at = text.find(needle, at)) != std::string::npos) {
        ++count;
        at += width;
    }
    return count;
}

using SetBypassFn = int(__cdecl*)(void*, int);
using ResetAllocsFn = void(__cdecl*)();
using AllocCountFn = long long(__cdecl*)();

struct Host {
    HMODULE module = nullptr;
    IClassFactory* factory = nullptr;
    IAudioProcessingObject* apo = nullptr;
    IAudioProcessingObjectConfiguration* config = nullptr;
    IAudioProcessingObjectRT* rt = nullptr;
    SetBypassFn set_bypass = nullptr;
    ResetAllocsFn reset_allocs = nullptr;
    AllocCountFn alloc_count = nullptr;

    ~Host() {
        if (rt != nullptr) rt->Release();
        if (config != nullptr) config->Release();
        if (apo != nullptr) apo->Release();
        if (factory != nullptr) factory->Release();
        if (module != nullptr) FreeLibrary(module);
    }

    bool Open(const std::wstring& dll) {
        module = LoadLibraryW(dll.c_str());
        if (module == nullptr) {
            std::printf("FAIL LoadLibrary 0x%08lX\n", static_cast<unsigned long>(GetLastError()));
            return false;
        }
        using GetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
        auto get_class_object =
            reinterpret_cast<GetClassObjectFn>(GetProcAddress(module, "DllGetClassObject"));
        if (get_class_object == nullptr) {
            std::printf("FAIL DllGetClassObject not exported\n");
            return false;
        }
        if (FAILED(get_class_object(kProductClsid, IID_IClassFactory,
                                    reinterpret_cast<void**>(&factory))) ||
            factory == nullptr) {
            std::printf("FAIL factory for the product CLSID\n");
            return false;
        }
        if (FAILED(factory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject),
                                           reinterpret_cast<void**>(&apo))) ||
            apo == nullptr) {
            std::printf("FAIL APO instantiated\n");
            return false;
        }
        if (FAILED(apo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration),
                                       reinterpret_cast<void**>(&config))) ||
            config == nullptr) {
            std::printf("FAIL configuration interface\n");
            return false;
        }
        if (FAILED(apo->QueryInterface(__uuidof(IAudioProcessingObjectRT),
                                       reinterpret_cast<void**>(&rt))) ||
            rt == nullptr) {
            std::printf("FAIL RT interface\n");
            return false;
        }
        // The test build's instruments. A shipped DLL has none of these, which is the point.
        set_bypass = reinterpret_cast<SetBypassFn>(GetProcAddress(module, "OsTestSetBypass"));
        reset_allocs = reinterpret_cast<ResetAllocsFn>(GetProcAddress(module, "OsTestResetAllocs"));
        alloc_count = reinterpret_cast<AllocCountFn>(GetProcAddress(module, "OsTestAllocCount"));
        if (set_bypass == nullptr || reset_allocs == nullptr || alloc_count == nullptr) {
            std::printf("FAIL the test DLL exports the OsTest instruments\n");
            return false;
        }
        return true;
    }

    bool Initialize() {
        APOInitSystemEffects2 init{};
        init.APOInit.cbSize = sizeof(init);
        if (FAILED(apo->Initialize(sizeof(init), reinterpret_cast<BYTE*>(&init)))) {
            std::printf("FAIL Initialize\n");
            return false;
        }
        return true;
    }

    bool Lock(FakeMediaType& in_type, FakeMediaType& out_type, UINT32 max_frames) {
        APO_CONNECTION_DESCRIPTOR in_desc{};
        in_desc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
        in_desc.pBuffer = 0;
        in_desc.u32MaxFrameCount = max_frames;
        in_desc.pFormat = &in_type;
        APO_CONNECTION_DESCRIPTOR out_desc = in_desc;
        out_desc.pFormat = &out_type;
        APO_CONNECTION_DESCRIPTOR* inputs[1] = {&in_desc};
        APO_CONNECTION_DESCRIPTOR* outputs[1] = {&out_desc};
        if (FAILED(config->LockForProcess(1, inputs, 1, outputs))) {
            std::printf("FAIL LockForProcess\n");
            return false;
        }
        return true;
    }

    HNSTIME Latency() {
        HNSTIME ns = -1;
        if (apo == nullptr || FAILED(apo->GetLatency(&ns))) return -1;
        return ns;
    }

    void Bypass(bool on) {
        if (set_bypass != nullptr) set_bypass(apo, on ? 1 : 0);
    }

    void Unlock() {
        if (config != nullptr) config->UnlockForProcess();
    }
};

struct RunResult {
    bool frames_ok = false;
    bool all_zero = true;
    bool all_half = true;
    bool bit_exact = true;
    bool finite = true;
    float peak = 0.0f;
    std::vector<float> out;
};

// One APOProcess call. The output frame count and flags start at values the call must overwrite,
// so an early return that leaves them behind cannot pass.
RunResult Run(IAudioProcessingObjectRT* rt, const std::vector<float>& in, std::size_t channels) {
    RunResult result;
    const UINT32 frames = static_cast<UINT32>(in.size() / channels);
    std::vector<float> out(in.size(), -1.0f);
    APO_CONNECTION_PROPERTY in_prop{};
    in_prop.pBuffer = reinterpret_cast<UINT_PTR>(const_cast<float*>(in.data()));
    in_prop.u32ValidFrameCount = frames;
    in_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(kBufferValid);
    APO_CONNECTION_PROPERTY out_prop{};
    out_prop.pBuffer = reinterpret_cast<UINT_PTR>(out.data());
    out_prop.u32ValidFrameCount = 0;
    out_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(kBufferSilent);
    APO_CONNECTION_PROPERTY* inputs[1] = {&in_prop};
    APO_CONNECTION_PROPERTY* outputs[1] = {&out_prop};
    rt->APOProcess(1, inputs, 1, outputs);

    result.frames_ok = out_prop.u32ValidFrameCount == frames;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const float v = out[i];
        if (!std::isfinite(v)) result.finite = false;
        if (v != 0.0f) result.all_zero = false;
        if (v != 0.125f) result.all_half = false;
        if (v != in[i]) result.bit_exact = false;
        const float magnitude = std::fabs(v);
        if (magnitude > result.peak) result.peak = magnitude;
    }
    result.out = out;
    return result;
}

std::vector<float> Dc(std::size_t frames, std::size_t channels, float value) {
    return std::vector<float>(frames * channels, value);
}

bool FirstSamplesZero(const RunResult& run, std::size_t frames, std::size_t channels) {
    for (std::size_t i = 0; i < frames * channels && i < run.out.size(); ++i) {
        if (run.out[i] != 0.0f) return false;
    }
    return true;
}

bool AnyNonZero(const RunResult& run) {
    for (const float v : run.out) {
        if (v != 0.0f) return true;
    }
    return false;
}

// Small deterministic generator: the bypass check needs content that is not a constant, or
// "bit-exact" would be trivially true for a value the stage also produces.
std::vector<float> PseudoRandom(std::size_t samples) {
    std::vector<float> out(samples, 0.0f);
    unsigned int state = 0x1234567u;
    for (std::size_t i = 0; i < samples; ++i) {
        state = state * 1664525u + 1013904223u;
        const int centered = static_cast<int>((state >> 8) & 0xFFFFu) - 32768;
        out[i] = static_cast<float>(centered) / 131072.0f;  // -0.25 .. 0.25
    }
    return out;
}

bool RunEngaged(const std::wstring& apo_path) {
    Host host;
    if (!host.Open(apo_path)) return false;
    if (!host.Initialize()) return false;
    FakeMediaType in_type(2, 48000, true);
    FakeMediaType out_type(2, 48000, true);
    if (!host.Lock(in_type, out_type, 480)) return false;

    Check(host.Latency() == kStageLatency + kMockLatency,
          "engaged: reported latency is the stage (192 frames) plus the child");

    // The first block of a stream is the adapter's own delay: silence, then audio. This has to
    // come before the allocation loop, which leaves the stream far past its first block.
    const RunResult first = Run(host.rt, Dc(128, 2, 0.25f), 2);
    Check(first.frames_ok && first.all_zero, "engaged: the first 128-frame block is the delay itself");
    const RunResult second = Run(host.rt, Dc(128, 2, 0.25f), 2);
    Check(second.frames_ok, "engaged: the second block completes");
    Check(FirstSamplesZero(second, 64, 2), "engaged: the limiter look-ahead is silent after the delay");
    Check(AnyNonZero(second), "engaged: audio reaches the buffer once the chain has run");
    Check(second.finite && second.peak <= 1.0f, "engaged: the rendered block stays inside full scale");

    // RT rule 1: no heap allocation inside APOProcess. Counted in the DLL's own operator new.
    host.reset_allocs();
    RunResult run;
    for (int call = 0; call < 100; ++call) {
        run = Run(host.rt, Dc(128, 2, 0.25f), 2);
        if (!run.frames_ok) break;
    }
    Check(run.frames_ok, "engaged: 100 APOProcess calls complete");
    Check(host.alloc_count() == 0, "engaged: zero allocations inside APOProcess");

    // Bypass: our stage is skipped, the child still runs (0.25 in, 0.125 out).
    host.Bypass(true);
    Check(host.Latency() == kMockLatency, "bypass: only the child's latency is reported");
    const RunResult bypassed = Run(host.rt, Dc(128, 2, 0.25f), 2);
    Check(bypassed.frames_ok && bypassed.all_half, "bypass: the child still runs and its output lands");

    // R4: coming back from bypass starts from silence, not from a stale block.
    host.Bypass(false);
    Check(host.Latency() == kStageLatency + kMockLatency, "resume: the stage latency is back");
    const RunResult resumed = Run(host.rt, Dc(128, 2, 0.25f), 2);
    Check(resumed.frames_ok && resumed.all_zero, "resume: the first block after the toggle is silence");
    const RunResult after = Run(host.rt, Dc(128, 2, 0.25f), 2);
    Check(AnyNonZero(after), "resume: the chain runs again on the next block");

    // Block sizes the engine really produces, all above and below the chain's block.
    const std::size_t sizes[] = {1, 127, 128, 129, 480, 481, 2048};
    bool all_ok = true;
    bool all_bounded = true;
    for (const std::size_t frames : sizes) {
        const RunResult r = Run(host.rt, Dc(frames, 2, 0.25f), 2);
        if (!r.frames_ok) all_ok = false;
        if (!r.finite || r.peak > 1.0f) all_bounded = false;
    }
    Check(all_ok, "engaged: every engine block size (1..2048) completes");
    Check(all_bounded, "engaged: every block size stays inside full scale");

    host.Unlock();
    return true;
}

bool RunFallback(const std::wstring& apo_path, const std::wstring& log_path) {
    Host host;
    if (!host.Open(apo_path)) return false;
    if (!host.Initialize()) return false;

    // Four and six channels: the chain refuses both, the ladder keeps the stream on the identity
    // stage. The output is exactly the input and the reported latency is zero.
    for (const unsigned int channels : {4u, 6u}) {
        const WORD count = static_cast<WORD>(channels);
        const std::size_t width = static_cast<std::size_t>(channels);
        FakeMediaType in_type(count, 48000, true);
        FakeMediaType out_type(count, 48000, true);
        if (!host.Lock(in_type, out_type, 480)) return false;
        Check(host.Latency() == 0, "fallback: a refused channel count reports no added latency");
        const RunResult r = Run(host.rt, Dc(128, width, 0.25f), width);
        Check(r.frames_ok && r.bit_exact, "fallback: the stream passes through unchanged");
        host.Unlock();
    }
    const int inactive = CountOccurrences(ReadText(log_path), "stage inactive");
    Check(inactive == 2, "fallback: one non-RT log line per refused configuration");

    // The stage adds 192 frames at every rate, so its latency in 100 ns units follows the rate:
    // 192 / 44100 s = 43537 and 192 / 96000 s = 20000 (owner decision D10, rounded to nearest).
    struct RateCase {
        DWORD rate;
        HNSTIME expected;
        const char* what;
    };
    const RateCase rate_cases[] = {
        {44100, 43537, "rate: 192 frames at 44.1 kHz report 43537"},
        {96000, 20000, "rate: 192 frames at 96 kHz report 20000"},
    };
    for (const RateCase& rc : rate_cases) {
        FakeMediaType in_type(2, rc.rate, true);
        FakeMediaType out_type(2, rc.rate, true);
        if (!host.Lock(in_type, out_type, 480)) return false;
        Check(host.Latency() == rc.expected, rc.what);
        host.Unlock();
    }
    // The log names the set the stage runs on, so a live log tells a loaded file from the
    // built-in fallback (the test tree has no .oshr, so it must be the built-in one).
    Check(CountOccurrences(ReadText(log_path), "set built-in") >= 2,
          "log: the stage-active line names the HRIR set it runs on");
    // A set file that is not installed is a normal state, not a read error: the line has to say
    // so, or a live trace reads like a broken file when nothing was ever written.
    Check(CountOccurrences(ReadText(log_path), "no set file installed for 44100 Hz") >= 1,
          "log: a missing set file is named as an absent file, not as a read error");

    // Seven channels with the real 7.1 mask: the chain runs. The delay shows up as one silent
    // block, then the rendered audio.
    FakeMediaType seven_in(8, 48000, true);
    FakeMediaType seven_out(8, 48000, true);
    seven_in.SetChannelMask(static_cast<DWORD>(kMask7_1));
    seven_out.SetChannelMask(static_cast<DWORD>(kMask7_1));
    if (!host.Lock(seven_in, seven_out, 480)) return false;
    Check(host.Latency() == kStageLatency, "fallback: 7.1 engages the stage and reports 192 frames");
    Check(CountOccurrences(ReadText(log_path), "no set file installed for 48000 Hz") >= 1,
          "log: the 48 kHz line names the absent file too");
    const RunResult first = Run(host.rt, Dc(128, 8, 0.25f), 8);
    Check(first.all_zero, "fallback: 7.1 starts with the delay block");
    const RunResult second = Run(host.rt, Dc(128, 8, 0.25f), 8);
    Check(AnyNonZero(second) && second.peak <= 1.0f, "fallback: 7.1 renders after the delay");

    // A relock that fails must not disturb the running configuration: the engine can hand in a
    // format we refuse while the stream is live, and the next call still has to be processed.
    FakeMediaType pcm_out(8, 48000, true);
    pcm_out.SetChannelMask(static_cast<DWORD>(kMask7_1));
    pcm_out.SetSubFormat(kSubtypePcm);
    {
        APO_CONNECTION_DESCRIPTOR in_desc{};
        in_desc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
        in_desc.pBuffer = 0;
        in_desc.u32MaxFrameCount = 480;
        in_desc.pFormat = &seven_in;
        APO_CONNECTION_DESCRIPTOR out_desc = in_desc;
        out_desc.pFormat = &pcm_out;
        APO_CONNECTION_DESCRIPTOR* inputs[1] = {&in_desc};
        APO_CONNECTION_DESCRIPTOR* outputs[1] = {&out_desc};
        Check(FAILED(host.config->LockForProcess(1, inputs, 1, outputs)),
              "relock: a PCM subformat is refused");
    }
    Check(host.Latency() == kStageLatency, "relock: the refused lock leaves the latency in place");
    const RunResult after_failed = Run(host.rt, Dc(128, 8, 0.25f), 8);
    Check(after_failed.frames_ok && AnyNonZero(after_failed),
          "relock: the refused lock leaves the running configuration working");

    // R4 through the other door: a block larger than the capacity sized at lock time makes the
    // stage step out (the memmove still runs, so the samples pass through untouched), and the
    // block that follows must start from silence rather than replay what the chain held.
    const RunResult oversized = Run(host.rt, PseudoRandom(2049 * 8), 8);
    Check(oversized.frames_ok, "oversized: a 2049-frame block keeps its frame count");
    Check(oversized.bit_exact, "oversized: the local stage is skipped and the block passes through");
    const RunResult after_oversized = Run(host.rt, Dc(128, 8, 0.25f), 8);
    Check(after_oversized.frames_ok && after_oversized.all_zero,
          "oversized: the first block after it is silence (R4)");
    const RunResult after_silence = Run(host.rt, Dc(128, 8, 0.25f), 8);
    Check(AnyNonZero(after_silence), "oversized: the stage runs again on the following block");

    // Bypass: bit-exact pass-through on content that is not a constant, at a block size that is
    // not the chain's block.
    host.Bypass(true);
    Check(host.Latency() == 0, "bypass: a no-child session reports no added latency");
    const std::vector<float> noise = PseudoRandom(200 * 8);
    const RunResult bypassed = Run(host.rt, noise, 8);
    Check(bypassed.frames_ok && bypassed.bit_exact, "bypass: the samples are bit-exact through the APO");

    // R4: the resume starts from silence.
    host.Bypass(false);
    const RunResult resumed = Run(host.rt, Dc(128, 8, 0.25f), 8);
    Check(resumed.frames_ok && resumed.all_zero, "resume: the first block after the toggle is silence");

    host.Unlock();
    return true;
}

// A readable, valid set at the stream's rate: the stage has to load it and the log line has to
// say the set came from a file rather than from the built-in fallback.
bool RunFileSet(const std::wstring& apo_path, const std::wstring& log_path, bool wrote_set) {
    Host host;
    if (!host.Open(apo_path)) return false;
    if (!host.Initialize()) return false;

    Check(wrote_set, "file set: the fixture wrote a readable set at the stream rate");
    FakeMediaType in_type(2, 48000, true);
    FakeMediaType out_type(2, 48000, true);
    if (!host.Lock(in_type, out_type, 480)) return false;
    Check(host.Latency() == kStageLatency, "file set: the stage engages at the stream rate");
    const RunResult delay = Run(host.rt, Dc(128, 2, 0.25f), 2);
    Check(delay.frames_ok && delay.all_zero, "file set: the delay block is silence");
    const RunResult rendered = Run(host.rt, Dc(128, 2, 0.25f), 2);
    Check(rendered.frames_ok && AnyNonZero(rendered), "file set: the loaded set renders");
    host.Unlock();

    const std::string log = ReadText(log_path);
    Check(CountOccurrences(log, "set file") >= 1,
          "file set: the stage-active line says the set came from a file");
    Check(CountOccurrences(log, "set built-in") == 0,
          "file set: the built-in set is not used when a readable set exists");
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 7) {
        std::printf(
            "usage: os_chain_spatial <osapo.dll> <mock.dll> <clsid> <marker> <log-dir> <mode>\n");
        return 2;
    }
    const std::wstring apo_path = Widen(argv[1]);
    const std::wstring mock_path = Widen(argv[2]);
    const std::wstring child_clsid = Widen(argv[3]);
    const std::wstring marker_path = Widen(argv[4]);
    const std::wstring log_dir = Widen(argv[5]);
    const std::string mode = argv[6];

    DeleteFileW(marker_path.c_str());
    CreateDirectoryW(log_dir.c_str(), nullptr);
    const std::wstring log_path = log_dir + L"\\apo.log";
    DeleteFileW(log_path.c_str());
    DeleteFileW((log_dir + L"\\apo.1.log").c_str());

    // Read once by the DLL on its first log line: set before the module loads.
    SetEnvironmentVariableW(L"LIBRESPATIAL_LOG_DIR", log_dir.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_MOCK_MARKER", marker_path.c_str());
    bool wrote_set = false;
    if (mode == "file") {
        // The product root is read from ProgramData, so aim it at this test's own tree and put a
        // valid set there. Nothing under the real product root is touched.
        const std::wstring program_data = log_dir + L"\\programdata";
        const std::wstring product_root = program_data + L"\\LibreSpatial";
        const std::wstring hrtf_dir = product_root + L"\\hrtf";
        CreateDirectoryW(program_data.c_str(), nullptr);
        CreateDirectoryW(product_root.c_str(), nullptr);
        CreateDirectoryW(hrtf_dir.c_str(), nullptr);
        SetEnvironmentVariableW(L"ProgramData", program_data.c_str());
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID",
                                L"{00000000-0000-0000-0000-000000000000}");
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", L"C:\\librespatial-test-no-such.dll");
        const std::string set_path =
            std::string(argv[5]) + "\\programdata\\LibreSpatial\\hrtf\\procedural-48000.oshr";
        std::string write_error;
        wrote_set = os::write_oshr(set_path, os::make_procedural_set(48000), &write_error);
        if (!wrote_set) std::printf("FAIL set fixture: %s\n", write_error.c_str());
    } else if (mode == "fallback") {
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID",
                                L"{00000000-0000-0000-0000-000000000000}");
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", L"C:\\librespatial-test-no-such.dll");
    } else if (mode == "engaged") {
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID", child_clsid.c_str());
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", mock_path.c_str());
    } else {
        std::printf("FAIL unknown mode %s\n", mode.c_str());
        return 2;
    }

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        std::printf("FAIL CoInitializeEx 0x%08lX\n", static_cast<unsigned long>(com));
        return 1;
    }

    bool ok = false;
    if (mode == "engaged") {
        ok = RunEngaged(apo_path);
    } else if (mode == "file") {
        ok = RunFileSet(apo_path, log_path, wrote_set);
    } else {
        ok = RunFallback(apo_path, log_path);
    }

    CoUninitialize();
    if (!ok) return 1;
    if (g_failures != 0) {
        std::printf("chain spatial: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("chain spatial: all checks passed\n");
    return 0;
}
