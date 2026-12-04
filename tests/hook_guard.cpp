// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Review R46: the shipped APO must ignore LIBRESPATIAL_CHILD_CLSID, LIBRESPATIAL_CHILD_DLL and
// LIBRESPATIAL_LOG_DIR. The test build keeps them (CMake defines LIBRESPATIAL_TEST_HOOKS there),
// and this guard runs the same sequence against both DLLs: the test build has to honour the
// variables, the shipped build has to ignore them. Checking only the shipped build would leave
// the possibility that the environment never took effect in the first place.
//
// usage: os_hook_guard <shipped.dll> <test.dll> <MockChildApo.dll> <mock-clsid> <workdir>

#include <windows.h>

#include <audioenginebaseapo.h>
#include <objbase.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "fake_media_type.h"

namespace {

using test_support::FakeMediaType;

constexpr CLSID kProductClsid = {
    0x7f3c1a52, 0x9b21, 0x4a11, {0x8e, 0x5e, 0x2c, 0x44, 0x91, 0x1d, 0x6a, 0xe0}};
constexpr UINT32 kFrames = 64;
// The audio headers in this WDK name the two flags differently from the transport types; these
// are the values the public documentation gives and the ones chain_edge.cpp already uses.
constexpr UINT32 kBufferValid = 0;
constexpr UINT32 kBufferSilent = 1;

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

bool Exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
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

struct Instance {
    HMODULE module = nullptr;
    IClassFactory* factory = nullptr;
    IAudioProcessingObject* apo = nullptr;
    IAudioProcessingObjectConfiguration* config = nullptr;
    IAudioProcessingObjectRT* rt = nullptr;

    ~Instance() {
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

    bool Lock(FakeMediaType& in_type, FakeMediaType& out_type) {
        APO_CONNECTION_DESCRIPTOR in_desc{};
        in_desc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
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

// Runs one initialise/lock/process/unlock cycle and returns the frame count the APO reported.
bool RunCycle(Instance& apo, UINT32* out_frames) {
    if (!apo.Initialize()) return false;
    FakeMediaType in_type(2, 48000, true);
    FakeMediaType out_type(2, 48000, true);
    if (!apo.Lock(in_type, out_type)) return false;

    float src[512];
    float dst[512];
    for (UINT32 i = 0; i < 512; ++i) {
        src[i] = 0.25f;
        dst[i] = -1.0f;
    }
    APO_CONNECTION_PROPERTY in_prop{};
    in_prop.pBuffer = reinterpret_cast<UINT_PTR>(src);
    in_prop.u32ValidFrameCount = kFrames;
    in_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(kBufferValid);
    in_prop.u32Signature = 0x1234;
    APO_CONNECTION_PROPERTY out_prop = in_prop;
    out_prop.pBuffer = reinterpret_cast<UINT_PTR>(dst);
    out_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(kBufferSilent);
    out_prop.u32ValidFrameCount = 0;
    APO_CONNECTION_PROPERTY* inputs[1] = {&in_prop};
    APO_CONNECTION_PROPERTY* outputs[1] = {&out_prop};
    apo.rt->APOProcess(1, inputs, 1, outputs);
    if (out_frames != nullptr) *out_frames = out_prop.u32ValidFrameCount;
    apo.config->UnlockForProcess();
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 6) {
        std::printf("usage: os_hook_guard <shipped.dll> <test.dll> <mock.dll> <clsid> <workdir>\n");
        return 2;
    }
    const std::wstring shipped_path = Widen(argv[1]);
    const std::wstring test_path = Widen(argv[2]);
    const std::wstring mock_path = Widen(argv[3]);
    const std::wstring mock_clsid = Widen(argv[4]);
    const std::wstring workdir = Widen(argv[5]);
    const std::wstring programdata = workdir + L"\\programdata";
    const std::wstring hooked_logs = workdir + L"\\hooked-logs";
    const std::wstring marker = workdir + L"\\marker.txt";
    const std::wstring hooked_log = hooked_logs + L"\\apo.log";
    const std::wstring rotated_log = hooked_logs + L"\\apo.1.log";

    CreateDirectoryW(workdir.c_str(), nullptr);
    CreateDirectoryW(programdata.c_str(), nullptr);
    DeleteFileW(marker.c_str());
    DeleteFileW(hooked_log.c_str());
    DeleteFileW(rotated_log.c_str());

    SetEnvironmentVariableW(L"ProgramData", programdata.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_LOG_DIR", hooked_logs.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID", mock_clsid.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", mock_path.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_MOCK_MARKER", marker.c_str());

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        std::printf("FAIL CoInitializeEx 0x%08lX\n", static_cast<unsigned long>(com));
        return 1;
    }

    bool ok = true;
    {
        Instance test_apo;
        ok = test_apo.Open(test_path) && test_apo.Initialize();
        if (ok) {
            Check(MarkerCount(marker, "initialize") >= 1,
                  "test build honours LIBRESPATIAL_CHILD_CLSID/_CHILD_DLL");
            Check(Exists(hooked_log), "test build honours LIBRESPATIAL_LOG_DIR");
        }
    }
    g_failures += ok ? 0 : 1;

    DeleteFileW(marker.c_str());
    DeleteFileW(hooked_log.c_str());
    DeleteFileW(rotated_log.c_str());

    {
        Instance shipped_apo;
        UINT32 frames = 0;
        ok = shipped_apo.Open(shipped_path) && RunCycle(shipped_apo, &frames);
        if (ok) {
            Check(!Exists(marker), "shipped build ignores LIBRESPATIAL_CHILD_CLSID/_CHILD_DLL");
            Check(!Exists(hooked_log), "shipped build ignores LIBRESPATIAL_LOG_DIR");
            Check(frames == kFrames, "shipped build still processes audio");
        }
    }
    g_failures += ok ? 0 : 1;

    CoUninitialize();
    if (g_failures != 0) {
        std::printf("hook guard: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("hook guard: all checks passed\n");
    return 0;
}
