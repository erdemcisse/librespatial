// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Cover for the APOProcess paths the chain host does not reach: a call before the engine locks
// the APO, and a call while no child effect could be created. Both used to return without
// writing out->u32ValidFrameCount (review A24), which tells audiodg the buffer holds zero frames.
//
// usage: os_chain_edge <osapo.dll> <MockChildApo.dll> <child-clsid> <marker-file> <mode>
//        mode: edge

#include <windows.h>

#include <audioenginebaseapo.h>
#include <objbase.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "fake_media_type.h"

namespace {

using test_support::FakeMediaType;

constexpr CLSID kProductClsid = {
    0x7f3c1a52, 0x9b21, 0x4a11, {0x8e, 0x5e, 0x2c, 0x44, 0x91, 0x1d, 0x6a, 0xe0}};
constexpr UINT32 kBufferValid = 0;
constexpr UINT32 kBufferSilent = 1;
constexpr UINT32 kFrames = 64;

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

using SetBypassFn = int(__cdecl*)(void*, int);

struct Host {
    HMODULE module = nullptr;
    IClassFactory* factory = nullptr;
    IAudioProcessingObject* apo = nullptr;
    IAudioProcessingObjectConfiguration* config = nullptr;
    IAudioProcessingObjectRT* rt = nullptr;
    SetBypassFn set_bypass = nullptr;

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
        // Test build only: the tray's bypass switch, reachable without a config file. The shipped
        // DLL never exports it.
        set_bypass = reinterpret_cast<SetBypassFn>(GetProcAddress(module, "OsTestSetBypass"));
        if (set_bypass == nullptr) {
            std::printf("FAIL the test DLL exports OsTestSetBypass\n");
            return false;
        }
        return true;
    }

    bool SetBypass(bool on) {
        if (set_bypass == nullptr) return false;
        set_bypass(apo, on ? 1 : 0);
        return true;
    }

    HNSTIME Latency() {
        HNSTIME ns = -1;
        if (apo == nullptr || FAILED(apo->GetLatency(&ns))) return -1;
        return ns;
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

    bool Lock(FakeMediaType& in_type, FakeMediaType& out_type) {
        APO_CONNECTION_DESCRIPTOR in_desc{};
        in_desc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
        in_desc.pBuffer = 0;
        in_desc.u32MaxFrameCount = 480;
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
};

// One APOProcess call with the output frame count and flags pre-set to values the call must
// overwrite, so a path that returns early without touching them cannot pass.
struct ProcessResult {
    UINT32 frames = 0;
    UINT32 flags = 0;
    bool samples_untouched = false;
    bool samples_copied = false;
    bool samples_halved = false;
    bool samples_zero = false;
};

ProcessResult ProcessOnce(IAudioProcessingObjectRT* rt, UINT32 frames) {
    float src[1024];
    float dst[1024];
    for (UINT32 i = 0; i < 1024; ++i) {
        src[i] = 0.25f;
        dst[i] = -1.0f;
    }

    APO_CONNECTION_PROPERTY in_prop{};
    in_prop.pBuffer = reinterpret_cast<UINT_PTR>(src);
    in_prop.u32ValidFrameCount = frames;
    in_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(kBufferValid);
    in_prop.u32Signature = 0x1234;

    APO_CONNECTION_PROPERTY out_prop = in_prop;
    out_prop.pBuffer = reinterpret_cast<UINT_PTR>(dst);
    out_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(kBufferSilent);
    out_prop.u32ValidFrameCount = 0;

    APO_CONNECTION_PROPERTY* inputs[1] = {&in_prop};
    APO_CONNECTION_PROPERTY* outputs[1] = {&out_prop};
    rt->APOProcess(1, inputs, 1, outputs);

    ProcessResult result;
    result.frames = out_prop.u32ValidFrameCount;
    result.flags = static_cast<UINT32>(out_prop.u32BufferFlags);
    const UINT32 samples = frames * 2;
    bool untouched = true;
    bool copied = true;
    for (UINT32 i = 0; i < samples; ++i) {
        if (dst[i] != -1.0f) untouched = false;
        if (dst[i] != 0.25f) copied = false;
    }
    result.samples_untouched = untouched;
    result.samples_copied = copied;
    bool halved = true;
    bool zero = true;
    for (UINT32 i = 0; i < samples; ++i) {
        if (dst[i] != 0.125f) halved = false;
        if (dst[i] != 0.0f) zero = false;
    }
    result.samples_halved = halved;
    result.samples_zero = zero;
    return result;
}

// The last value of a marker record the mock appends per call (tests/mock_child_apo.cpp).
UINT32 ReadLastRecord(const std::wstring& marker, const char* needle) {
    std::ifstream file(marker);
    if (!file.is_open()) return 0xFFFFFFFFu;
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    std::size_t at = text.rfind(needle);
    if (at == std::string::npos) return 0xFFFFFFFFu;
    at += std::strlen(needle);
    return static_cast<UINT32>(std::strtoul(text.c_str() + at, nullptr, 10));
}

bool RunEdge(const std::wstring& apo_path, bool engaged) {
    // A session-less call: the engine asked for audio before LockForProcess ever ran. The object
    // still has to report how many frames the output buffer holds; the data stays undefined and
    // the buffer is marked silent.
    {
        Host host;
        if (!host.Open(apo_path)) return false;
        const ProcessResult result = ProcessOnce(host.rt, kFrames);
        Check(result.frames == kFrames, "no session: output frame count mirrors the input");
        Check(result.flags == kBufferSilent, "no session: output buffer marked silent");
        Check(result.samples_untouched, "no session: no samples written");
    }

    // No child: the child CLSID and DLL point at nothing, so Initialize creates no displaced
    // effect and LockForProcess degrades to the local stage. The environment variables are set
    // on purpose so the resolution never falls through to a real HKLM record on this machine.
    {
        Host host;
        if (!host.Open(apo_path)) return false;
        if (!host.Initialize()) return false;
        FakeMediaType in_type(2, 48000, true);
        FakeMediaType out_type(2, 48000, true);
        if (!host.Lock(in_type, out_type)) return false;
        // The mode pins what the local stage does: bypassed keeps the historic identity checks,
        // engaged proves the stage now owns the buffer and a short block leaves as its delay.
        Check(host.SetBypass(!engaged), "no child: the test bypass switch is reachable");
        const ProcessResult result = ProcessOnce(host.rt, kFrames);
        Check(result.frames == kFrames, "no child: output frame count mirrors the input");
        Check(result.flags == kBufferValid, "no child: input flags reach the output");
        if (engaged) {
            Check(host.Latency() == 40000, "no child, engaged: the stage reports its 192 frames");
            Check(result.samples_zero,
                  "no child, engaged: a 64-frame block is shorter than the chain block and is "
                  "silent");
            Check(host.SetBypass(true), "engaged: the bypass switch toggles");
            Check(host.Latency() == 0, "engaged then bypassed: the added latency is gone");
            const ProcessResult bypassed = ProcessOnce(host.rt, kFrames);
            Check(bypassed.samples_copied, "engaged then bypassed: samples pass through unchanged");
            Check(host.SetBypass(false), "engaged: the bypass switch toggles back");
            const ProcessResult resumed = ProcessOnce(host.rt, kFrames);
            Check(resumed.samples_zero, "resumed: the first block after the toggle is silence (R4)");
        } else {
            Check(host.Latency() == 0, "no child, bypassed: no added latency is reported");
            Check(result.samples_copied, "no child: samples pass through unchanged");
        }
        host.config->UnlockForProcess();
    }
    return true;
}

bool RunFlags(const std::wstring& apo_path, const std::wstring& marker, bool engaged) {
    Host host;
    if (!host.Open(apo_path)) return false;
    if (!host.Initialize()) return false;
    FakeMediaType in_type(2, 48000, true);
    FakeMediaType out_type(2, 48000, true);
    if (!host.Lock(in_type, out_type)) return false;
    Check(host.SetBypass(!engaged), "flags: the test bypass switch is reachable");
    // The mock child is locked here, so the child's 12345 is on top of our stage when engaged.
    Check(host.Latency() == (engaged ? 40000 + 12345 : 12345),
          "flags: the reported latency matches the stage");

    // The engine can hand in a stale output flag (a stream that was silent last block), while the
    // input frames are valid. The child must be told about the input, not about that stale output
    // flag (review A17).
    const ProcessResult result = ProcessOnce(host.rt, kFrames);
    const UINT32 recorded = ReadLastRecord(marker, "call in-flags=");
    Check(recorded == kBufferValid, "child is told the input buffer is valid, not silent");
    Check(result.frames == kFrames, "flags case: output frame count mirrors the input");
    host.config->UnlockForProcess();
    return true;
}

bool RunInplace(const std::wstring& apo_path, const std::wstring& marker, bool engaged) {
    Host host;
    if (!host.Open(apo_path)) return false;
    if (!host.Initialize()) return false;
    FakeMediaType in_type(2, 48000, true);
    FakeMediaType out_type(2, 48000, true);
    if (!host.Lock(in_type, out_type)) return false;
    Check(host.SetBypass(!engaged), "in-place: the test bypass switch is reachable");

    // The mock refuses in-place operation (LIBRESPATIAL_MOCK_INPLACE=0). The chain must not hand
    // it one buffer for both sides: the child would write into the buffer it reads, and a child
    // that documents distinct buffers may produce garbage. The result still has to reach the
    // engine's output (review A15).
    const ProcessResult result = ProcessOnce(host.rt, kFrames);
    Check(result.frames == kFrames, "in-place refusal: output frame count mirrors the input");
    if (engaged) {
        // Engaged, a 64-frame block is the adapter's delay: silence in, silence out, and the
        // child still receives it on a buffer of its own.
        Check(result.samples_zero, "in-place refusal, engaged: the block is the stage's delay");
    } else {
        Check(result.samples_halved, "in-place refusal: the child's result reaches the output");
    }
    Check(ReadLastRecord(marker, "call aliased=") == 0,
          "in-place refusal: the child gets a buffer of its own");
    host.config->UnlockForProcess();
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 6) {
        std::printf(
            "usage: os_chain_edge <osapo.dll> <mock.dll> <clsid> <marker> <mode> [engaged]\n");
        return 2;
    }
    const std::wstring apo_path = Widen(argv[1]);
    const std::wstring marker_path = Widen(argv[4]);
    const std::string mode = argv[5];
    // An extra word means "run with the local stage engaged". Without it the stage is bypassed,
    // which is what the existing identity expectations describe.
    const bool engaged = argc >= 7 && std::string(argv[6]) == "engaged";
    DeleteFileW(marker_path.c_str());

    SetEnvironmentVariableW(L"LIBRESPATIAL_MOCK_MARKER", marker_path.c_str());
    if (mode == "inplace") {
        // The mock refuses in-place operation; the chain test checks it still gets a buffer of its
        // own (review A15).
        SetEnvironmentVariableW(L"LIBRESPATIAL_MOCK_INPLACE", L"0");
    }
    if (mode == "edge") {
        // Point the child hooks at nothing: a failed creation is exactly the no-child case here,
        // and setting both means the resolver never reads the registry.
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID",
                                L"{00000000-0000-0000-0000-000000000000}");
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", L"C:\\librespatial-test-no-such.dll");
    } else {
        const std::wstring child_clsid = Widen(argv[3]);
        const std::wstring mock_path = Widen(argv[2]);
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID", child_clsid.c_str());
        SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", mock_path.c_str());
    }

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        std::printf("FAIL CoInitializeEx 0x%08lX\n", static_cast<unsigned long>(com));
        return 1;
    }

    bool ok = false;
    if (mode == "edge") {
        ok = RunEdge(apo_path, engaged);
    } else if (mode == "flags") {
        ok = RunFlags(apo_path, marker_path, engaged);
    } else if (mode == "inplace") {
        ok = RunInplace(apo_path, marker_path, engaged);
    } else {
        std::printf("FAIL unknown mode %s\n", mode.c_str());
        CoUninitialize();
        return 2;
    }

    CoUninitialize();
    if (!ok) return 1;
    if (g_failures != 0) {
        std::printf("chain edge: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("chain edge: all checks passed\n");
    return 0;
}
