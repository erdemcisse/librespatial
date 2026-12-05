// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// End-to-end cover for the chain without audiodg: loads the built APO through its own
// DllGetClassObject, points the documented test hook at tests/mock_child_apo.cpp and asserts
// that the child is initialised, locked, reached by APOProcess and that its latency is added.
//
// The media types here mirror what a real endpoint reports: WAVE_FORMAT_EXTENSIBLE with the
// IEEE-float subformat (audit A30), not the plain WAVE_FORMAT_IEEE_FLOAT tag the first version
// of this test used, which is why the live run never matched.
//
// usage: os_chain_host <osapo.dll> <MockChildApo.dll> <child-clsid> <marker-file>

#include <windows.h>

#include <audioenginebaseapo.h>
#include <objbase.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "fake_media_type.h"

namespace {

using test_support::FakeMediaType;
using test_support::kSubtypeIeeeFloat;
using test_support::kSubtypePcm;

constexpr CLSID kProductClsid = {
    0x7f3c1a52, 0x9b21, 0x4a11, {0x8e, 0x5e, 0x2c, 0x44, 0x91, 0x1d, 0x6a, 0xe0}};
// WP13: 192 frames at 48 kHz - the 128-frame re-blocking delay plus the 64-frame limiter
// look-ahead (owner decision D10).
constexpr HNSTIME kLocalLatency = 40000;
constexpr HNSTIME kMockLatency = 12345;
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

int MarkerCount(const std::wstring& path, const char* needle) {
    std::ifstream file(path);
    if (!file.is_open()) return 0;
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    int count = 0;
    std::size_t at = 0;
    const std::size_t width = std::strlen(needle);
    while (width != 0 && (at = text.find(needle, at)) != std::string::npos) {
        ++count;
        at += width;
    }
    return count;
}

// The instrumented APO writes one "> Name this=..." line on entry and one
// "< Name hr=0x... refs=..." line on exit for every engine-facing entry point, into the directory
// LIBRESPATIAL_LOG_DIR names (CMake points every APO test at build-apo/test-logs). Reading that
// file back is the only way a check here can prove the lines exist: the live run's last line only
// identifies the fatal call if the lines around it are known to be written.
std::string ReadOneLog(const std::wstring& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return {};
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

std::string ReadApoLog() {
    wchar_t directory[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"LIBRESPATIAL_LOG_DIR", directory, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    // The writer rotates apo.log to apo.1.log once it passes its size cap (apo/src/apo_log.cpp
    // kMaxLogBytes), and the shared test directory grows with every run. When the rotation fires
    // during this run, the lines written before it - including the entry traces checked below -
    // end up in the rotated file, so both are read. Measured 2026-12-05: a pre-filled apo.log
    // made "GetEffectsList entry line" fail with this run's early lines in apo.1.log.
    const std::wstring dir(directory);
    return ReadOneLog(dir + L"\\apo.1.log") + ReadOneLog(dir + L"\\apo.log");
}

bool LogHas(const std::string& log, const std::string& needle) {
    return log.find(needle) != std::string::npos;
}

// Every line starts with "[pid] " (apo_log.cpp prefixes it). Matching our own pid keeps the
// checks honest across runs: the file is appended to, so an older run's instrumented line must not
// satisfy this run's contract.
std::string PidTag() { return "[" + std::to_string(GetCurrentProcessId()) + "] "; }

// One APOProcess pass over a block of the given frame count. What the buffer must contain depends
// on the mode: bypassed, the child's halving is visible on every sample; engaged, a block shorter
// than the chain's 128 frames is the adapter's delay and comes out silent. The result reports
// both, so each mode asserts exactly what it means.
struct ProcessOutcome {
    bool frames_ok = false;
    bool all_half = true;
    bool all_zero = true;
    bool finite = true;
    float peak = 0.0f;
};

ProcessOutcome ProcessBlock(IAudioProcessingObjectRT* rt, UINT32 frames) {
    static float src[1024];
    static float dst[1024];
    const UINT32 samples = frames * 2;
    ProcessOutcome out;
    if (samples > 1024) return out;
    for (UINT32 i = 0; i < samples; ++i) {
        src[i] = 0.25f;
        dst[i] = -1.0f;
    }

    APO_CONNECTION_PROPERTY in_prop{};
    in_prop.pBuffer = reinterpret_cast<UINT_PTR>(src);
    in_prop.u32ValidFrameCount = frames;
    in_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(0);
    in_prop.u32Signature = 0x1234;
    APO_CONNECTION_PROPERTY out_prop = in_prop;
    out_prop.pBuffer = reinterpret_cast<UINT_PTR>(dst);

    APO_CONNECTION_PROPERTY* process_inputs[1] = {&in_prop};
    APO_CONNECTION_PROPERTY* process_outputs[1] = {&out_prop};
    rt->APOProcess(1, process_inputs, 1, process_outputs);

    out.frames_ok = out_prop.u32ValidFrameCount == frames;
    for (UINT32 i = 0; i < samples; ++i) {
        if (dst[i] != 0.125f) out.all_half = false;
        if (dst[i] != 0.0f) out.all_zero = false;
        if (!std::isfinite(dst[i])) out.finite = false;
        const float magnitude = std::fabs(dst[i]);
        if (magnitude > out.peak) out.peak = magnitude;
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // a crash must not swallow the checks already printed
    if (argc < 5) {
        std::printf("usage: os_chain_host <osapo.dll> <mock.dll> <clsid> <marker> [engaged]\n");
        return 2;
    }
    const std::wstring apo_path = Widen(argv[1]);
    const std::wstring mock_path = Widen(argv[2]);
    const std::wstring child_clsid = Widen(argv[3]);
    const std::wstring marker_path = Widen(argv[4]);
    // An extra word means "run with the local stage engaged". Without it the stage is bypassed,
    // which keeps the historical assertions (child output, child latency only) meaningful.
    const bool engaged = argc >= 6 && std::string(argv[5]) == "engaged";

    // The mock appends: a marker file left by an earlier run would make the exact counts below
    // meaningless, so start from nothing.
    DeleteFileW(marker_path.c_str());

    SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID", child_clsid.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", mock_path.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_MOCK_MARKER", marker_path.c_str());

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        std::printf("FAIL CoInitializeEx 0x%08lX\n", static_cast<unsigned long>(com));
        return 1;
    }

    HMODULE module = LoadLibraryW(apo_path.c_str());
    if (module == nullptr) {
        std::printf("FAIL LoadLibrary 0x%08lX\n", static_cast<unsigned long>(GetLastError()));
        CoUninitialize();
        return 1;
    }

    using GetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
    auto get_class_object =
        reinterpret_cast<GetClassObjectFn>(GetProcAddress(module, "DllGetClassObject"));
    Check(get_class_object != nullptr, "DllGetClassObject exported");

    IClassFactory* factory = nullptr;
    if (get_class_object != nullptr) {
        Check(SUCCEEDED(get_class_object(kProductClsid, IID_IClassFactory,
                                         reinterpret_cast<void**>(&factory))) &&
                  factory != nullptr,
              "factory created for the product CLSID");
    }

    // The test build's bypass switch, the same state the tray toggle writes.
    using SetBypassFn = int(__cdecl*)(void*, int);
    auto set_bypass = reinterpret_cast<SetBypassFn>(GetProcAddress(module, "OsTestSetBypass"));
    Check(set_bypass != nullptr, "the test DLL exports OsTestSetBypass");

    IAudioProcessingObject* apo = nullptr;
    IAudioProcessingObjectConfiguration* config = nullptr;
    IAudioProcessingObjectRT* rt = nullptr;
    if (factory != nullptr) {
        Check(SUCCEEDED(factory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject),
                                                reinterpret_cast<void**>(&apo))) &&
                  apo != nullptr,
              "APO instantiated");
        factory->Release();
    }
    if (apo != nullptr) {
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration),
                                            reinterpret_cast<void**>(&config))) &&
                  config != nullptr,
              "configuration interface");
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectRT),
                                            reinterpret_cast<void**>(&rt))) &&
                  rt != nullptr,
              "RT interface");

        // The marker interfaces are what a system-effects chain looks for (audit A1). They add
        // no behaviour, but a host that asks and gets E_NOINTERFACE treats this APO as unusable.
        IAudioSystemEffects* effects = nullptr;
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioSystemEffects),
                                            reinterpret_cast<void**>(&effects))) &&
                  effects != nullptr,
              "QueryInterface(IAudioSystemEffects)");
        IAudioSystemEffects2* effects2 = nullptr;
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioSystemEffects2),
                                            reinterpret_cast<void**>(&effects2))) &&
                  effects2 != nullptr,
              "QueryInterface(IAudioSystemEffects2)");
        if (effects2 != nullptr) {
            LPGUID list = nullptr;
            UINT count = 99;
            Check(SUCCEEDED(effects2->GetEffectsList(&list, &count, nullptr)) && list == nullptr &&
                      count == 0,
                  "GetEffectsList reports no injected effects");
            effects2->Release();
        }
        if (effects != nullptr) effects->Release();

        HNSTIME latency = 0;
        Check(SUCCEEDED(apo->GetLatency(&latency)) && latency == kLocalLatency,
              "latency before lock is the local value only");

        APOInitSystemEffects2 init{};
        init.APOInit.cbSize = sizeof(init);
        Check(SUCCEEDED(apo->Initialize(sizeof(init), reinterpret_cast<BYTE*>(&init))),
              "Initialize accepts a system-effects block");
        // Before the first lock, so the pre-lock latency check above stays the nominal value.
        if (!engaged && set_bypass != nullptr) set_bypass(apo, 1);
    }

    // The endpoint mix format as audiodg reports it: EXTENSIBLE, float subformat.
    FakeMediaType in_type(2, 48000, true);
    FakeMediaType out_type(2, 48000, true);
    FakeMediaType plain_type(2, 48000, false);
    FakeMediaType stereo_44(2, 44100, true);
    FakeMediaType four_channel(4, 48000, true);
    FakeMediaType pcm_extensible(2, 48000, true);
    pcm_extensible.SetSubFormat(kSubtypePcm);

    if (apo != nullptr) {
        // Documented contract: an accepted format is handed back through the out-parameter, so the
        // pointer is never null beside S_OK. Live audiodg run: S_OK with null there made the engine
        // fail the stream before it ever called LockForProcess.
        IAudioMediaType* closest = nullptr;
        Check(SUCCEEDED(apo->IsInputFormatSupported(nullptr, &plain_type, &closest)) &&
                  closest == static_cast<IAudioMediaType*>(&plain_type),
              "plain IEEE-float media type accepted, the requested format handed back");
        if (closest != nullptr) closest->Release();
        closest = nullptr;
        Check(SUCCEEDED(apo->IsInputFormatSupported(nullptr, &in_type, &closest)) &&
                  closest == static_cast<IAudioMediaType*>(&in_type),
              "EXTENSIBLE float media type accepted (audit A30)");
        if (closest != nullptr) closest->Release();
        closest = nullptr;
        Check(SUCCEEDED(apo->IsInputFormatSupported(nullptr, &stereo_44, &closest)) &&
                  closest == static_cast<IAudioMediaType*>(&stereo_44),
              "44.1 kHz accepted");
        if (closest != nullptr) closest->Release();
        closest = nullptr;
        Check(apo->IsInputFormatSupported(nullptr, &pcm_extensible, &closest) ==
                  APOERR_FORMAT_NOT_SUPPORTED,
              "EXTENSIBLE with a PCM subformat is refused");
        Check(apo->IsInputFormatSupported(nullptr, &four_channel, nullptr) == S_OK,
              "four channels accepted (kMaxChannels is 8)");
        FakeMediaType ten_channel(10, 48000, true);
        Check(apo->IsInputFormatSupported(nullptr, &ten_channel, nullptr) ==
                  APOERR_FORMAT_NOT_SUPPORTED,
              "ten channels refused");
        Check(apo->IsInputFormatSupported(nullptr, &in_type, nullptr) == S_OK,
              "EXTENSIBLE accepted again with a null out-pointer");
        // Negotiation must not promise a channel change it will refuse at lock time.
        Check(apo->IsInputFormatSupported(&four_channel, &in_type, &closest) ==
                  APOERR_FORMAT_NOT_SUPPORTED,
              "channel-count change refused during negotiation");
    }

    APO_CONNECTION_DESCRIPTOR in_desc{};
    in_desc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
    in_desc.pBuffer = 0;
    in_desc.u32MaxFrameCount = 128;
    in_desc.pFormat = &in_type;
    in_desc.u32Signature = 0;
    APO_CONNECTION_DESCRIPTOR out_desc = in_desc;
    out_desc.pFormat = &out_type;

    if (config != nullptr) {
        // A mismatched pair is refused before the session is replaced, and the same object still
        // locks a matching pair afterwards.
        APO_CONNECTION_DESCRIPTOR* bad_in[1] = {&in_desc};
        APO_CONNECTION_DESCRIPTOR* bad_out[1] = {&out_desc};
        bad_out[0]->pFormat = &four_channel;
        Check(FAILED(config->LockForProcess(1, bad_in, 1, bad_out)),
              "LockForProcess refuses a channel-count change");
        bad_out[0]->pFormat = &out_type;

        APO_CONNECTION_DESCRIPTOR* inputs[1] = {&in_desc};
        APO_CONNECTION_DESCRIPTOR* outputs[1] = {&out_desc};
        Check(SUCCEEDED(config->LockForProcess(1, inputs, 1, outputs)), "LockForProcess ok");

        HNSTIME latency = 0;
        const HNSTIME expected = engaged ? (kLocalLatency + kMockLatency) : kMockLatency;
        if (apo != nullptr) {
            Check(SUCCEEDED(apo->GetLatency(&latency)) && latency == expected,
                  engaged ? "stage and child latency added to the reported latency"
                          : "child latency added to the reported latency");
            UINT32 channels = 0;
            Check(SUCCEEDED(apo->GetInputChannelCount(&channels)) && channels == 2,
                  "input channel count reported after lock");
        }

        if (rt != nullptr) {
            if (engaged) {
                // Shorter than the chain's block: the adapter emits its delay, so the block is
                // silence. Longer: the chain renders through it and the child runs after.
                const ProcessOutcome short_pass = ProcessBlock(rt, 64);
                Check(short_pass.frames_ok && short_pass.all_zero,
                      "stage engaged: a 64-frame block is the adapter's delay and is silent");
                const ProcessOutcome long_pass = ProcessBlock(rt, 480);
                Check(long_pass.frames_ok && !long_pass.all_zero && long_pass.finite &&
                          long_pass.peak <= 1.0f,
                      "stage engaged: the 480-frame engine block renders inside full scale");
            } else {
                const ProcessOutcome pass = ProcessBlock(rt, 64);
                Check(pass.frames_ok && pass.all_half,
                      "child output reached the buffer (0.25 in, 0.125 out)");
                // The engine's real period is 10 ms (480 frames at 48 kHz). The displaced effect
                // must still run on such a block.
                const ProcessOutcome engine_pass = ProcessBlock(rt, 480);
                Check(engine_pass.frames_ok && engine_pass.all_half,
                      "child also runs on an engine-sized 480-frame block");
            }
        }

        config->UnlockForProcess();

        // Second cycle: the child stays created (Initialize ran once) and is locked again, which
        // is what a device change or an engine restart looks like from here.
        Check(SUCCEEDED(config->LockForProcess(1, inputs, 1, outputs)), "LockForProcess ok (second cycle)");
        if (apo != nullptr) {
            Check(SUCCEEDED(apo->GetLatency(&latency)) && latency == expected,
                  "latency reported again after relock");
        }
        if (rt != nullptr) {
            const ProcessOutcome again = ProcessBlock(rt, 64);
            Check(again.frames_ok && (engaged ? again.all_zero : again.all_half),
                  engaged ? "stage engaged: a fresh lock starts from the delay again"
                          : "child runs again after relock");
        }
        config->UnlockForProcess();
    }

    Check(MarkerCount(marker_path, "initialize") == 1,
          "child received Initialize exactly once (created in Initialize, not at lock)");
    Check(MarkerCount(marker_path, "lock") == 2, "child received LockForProcess twice");
    // Only the "process" marker is written on the first call; every call appends its own
    // "call in-flags=" and "call aliased=" line, which the edge tests read. One marker therefore
    // proves the RT path reached the child; the three passes are checked above by ProcessBlock's
    // return value.
    Check(MarkerCount(marker_path, "process") == 1, "child received APOProcess");

    // Instrumentation contract: the trace has to be in the log before the crash hunt can read the
    // live file. Missing lines here mean the next live run dies silently again.
    const std::string apo_log = ReadApoLog();
    const std::string tag = PidTag();
    Check(!apo_log.empty(), "instrumentation: the APO wrote a log under LIBRESPATIAL_LOG_DIR");
    Check(LogHas(apo_log, tag + "> Initialize this="), "instrumentation: Initialize entry line");
    Check(LogHas(apo_log, tag + "< Initialize hr=0x00000000"),
          "instrumentation: Initialize exit line");
    Check(LogHas(apo_log, tag + "> LockForProcess this="),
          "instrumentation: LockForProcess entry line");
    Check(LogHas(apo_log, tag + "< LockForProcess hr=0x00000000"),
          "instrumentation: LockForProcess exit line");
    Check(LogHas(apo_log, tag + "< UnlockForProcess hr=0x00000000"),
          "instrumentation: UnlockForProcess exit line");
    Check(LogHas(apo_log, tag + "> GetLatency this="), "instrumentation: GetLatency entry line");
    Check(LogHas(apo_log, tag + "> GetEffectsList this="),
          "instrumentation: GetEffectsList entry line");
    Check(LogHas(apo_log, tag + "> IsInputFormatSupported this="),
          "instrumentation: IsInputFormatSupported entry line");
    Check(LogHas(apo_log, tag + "> QueryInterface this="),
          "instrumentation: QueryInterface entry line");

    if (rt != nullptr) rt->Release();
    if (config != nullptr) config->Release();
    if (apo != nullptr) apo->Release();
    FreeLibrary(module);
    CoUninitialize();

    if (g_failures != 0) {
        std::printf("chain host: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("chain host: all checks passed\n");
    return 0;
}
