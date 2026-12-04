// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Activates the APO DLL out of process-of-audio-engine: LoadLibrary, DllGetClassObject,
// CreateInstance, then the registration contract audiodg depends on. This runs without
// registering the CLSID and without touching any endpoint property, so it is safe on a
// live machine and it catches the mistakes that would otherwise surface as a stream drop.

#include <windows.h>
#include <audioenginebaseapo.h>
#include <objbase.h>

#include <cstdio>
#include <cwchar>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2) {
        std::printf("usage: apo_smoke.exe <path to LibreSpatialApo.dll>\n");
        return 2;
    }

    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Check(SUCCEEDED(co), "CoInitializeEx");

    HMODULE dll = LoadLibraryA(argv[1]);
    Check(dll != nullptr, "LoadLibrary of the APO");
    if (!dll) {
        std::printf("  GetLastError=%lu\n", GetLastError());
        return 1;
    }

    using GetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
    auto get_class_object = reinterpret_cast<GetClassObjectFn>(GetProcAddress(dll, "DllGetClassObject"));
    Check(get_class_object != nullptr, "DllGetClassObject export present");
    if (!get_class_object) return 1;

    using CanUnloadFn = HRESULT(WINAPI*)();
    auto can_unload = reinterpret_cast<CanUnloadFn>(GetProcAddress(dll, "DllCanUnloadNow"));
    Check(can_unload != nullptr, "DllCanUnloadNow export present");

    // CLSID from apo/include/chain_apo.h; a wrong one must be refused, not crashed on.
    const CLSID kApo = {0x7f3c1a52, 0x9b21, 0x4a11, {0x8e, 0x5e, 0x2c, 0x44, 0x91, 0x1d, 0x6a, 0xe0}};
    const CLSID kBogus = {0x00000000, 0, 0, {0, 0, 0, 0, 0, 0, 0, 1}};

    IClassFactory* factory = nullptr;
    HRESULT hr = get_class_object(kBogus, IID_IClassFactory, reinterpret_cast<void**>(&factory));
    Check(hr == CLASS_E_CLASSNOTAVAILABLE && factory == nullptr, "unknown CLSID refused");

    hr = get_class_object(kApo, IID_IClassFactory, reinterpret_cast<void**>(&factory));
    Check(SUCCEEDED(hr) && factory != nullptr, "DllGetClassObject returns the class factory");

    IAudioProcessingObject* apo = nullptr;
    if (factory) {
        hr = factory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&apo));
        Check(SUCCEEDED(hr) && apo != nullptr, "CreateInstance(IID_IAudioProcessingObject)");
    }
    Check(apo != nullptr, "APO instance is not null");

    if (apo) {
        IAudioProcessingObjectConfiguration* config = nullptr;
        IAudioProcessingObjectRT* rt = nullptr;
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration),
                                           reinterpret_cast<void**>(&config))) && config,
              "QueryInterface(IAudioProcessingObjectConfiguration)");
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectRT),
                                           reinterpret_cast<void**>(&rt))) && rt,
              "QueryInterface(IAudioProcessingObjectRT)");

        // A system-effects host asks for these before it will treat the APO as part of a chain;
        // they are markers with no behaviour of their own (audit A1).
        IAudioSystemEffects* effects = nullptr;
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioSystemEffects),
                                           reinterpret_cast<void**>(&effects))) && effects,
              "QueryInterface(IAudioSystemEffects)");
        IAudioSystemEffects2* effects2 = nullptr;
        Check(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioSystemEffects2),
                                           reinterpret_cast<void**>(&effects2))) && effects2,
              "QueryInterface(IAudioSystemEffects2)");
        if (effects2) {
            LPGUID list = nullptr;
            UINT count = 7;
            Check(SUCCEEDED(effects2->GetEffectsList(&list, &count, nullptr)) && list == nullptr &&
                      count == 0,
                  "GetEffectsList reports no injected effects");
            effects2->Release();
        }
        if (effects) effects->Release();
        const IID kBogusIid = {0xdeadbeef, 0x1234, 0x5678, {0x9a, 0xbc, 0xde, 0xf0, 0x11, 0x22, 0x33, 0x44}};
        void* bogus_iface = nullptr;
        Check(FAILED(apo->QueryInterface(kBogusIid, &bogus_iface)) && bogus_iface == nullptr,
              "QueryInterface(unknown IID) is refused with a null out-pointer");

        APO_REG_PROPERTIES* props = nullptr;
        hr = apo->GetRegistrationProperties(&props);
        const bool props_ok = SUCCEEDED(hr) && props != nullptr;
        Check(props_ok, "GetRegistrationProperties");
        if (props_ok) {
            std::printf("  friendly name : %ls\n", props->szFriendlyName);
            std::printf("  copyright     : %ls\n", props->szCopyrightInfo);
            std::printf("  flags         : 0x%08x\n", static_cast<unsigned>(props->Flags));
            std::printf("  version       : %u.%u\n", props->u32MajorVersion, props->u32MinorVersion);
            std::printf("  connections   : in %u..%u, out %u..%u\n", props->u32MinInputConnections,
                        props->u32MaxInputConnections, props->u32MinOutputConnections,
                        props->u32MaxOutputConnections);
            std::printf("  max instances : %u\n", props->u32MaxInstances);
            std::printf("  clsid matches : %s\n", props->clsid == kApo ? "yes" : "no");
            Check(props->clsid == kApo, "registration CLSID matches the installer's CLSID");
            Check(std::wcslen(props->szFriendlyName) > 0, "friendly name is set");
            // audiodg may hand this APO distinct input and output buffers; APOProcess memmoves
            // them itself, so advertising in-place would be a promise the code does not need to keep.
            Check((static_cast<unsigned>(props->Flags) & APO_FLAG_INPLACE) == 0,
                  "APO_FLAG_INPLACE is not advertised");
            Check((static_cast<unsigned>(props->Flags) & APO_FLAG_DEFAULT) == APO_FLAG_DEFAULT,
                  "APO_FLAG_DEFAULT group is advertised");
            CoTaskMemFree(props);
        }

        HNSTIME latency = 0;
        hr = apo->GetLatency(&latency);
        std::printf("  latency       : %lld x 100ns\n", static_cast<long long>(latency));
        Check(SUCCEEDED(hr) && latency > 0 && latency <= 1'280'000, "GetLatency inside the 128 ms budget");

        UINT32 channels = 0;
        Check(SUCCEEDED(apo->GetInputChannelCount(&channels)) && channels == 0,
              "GetInputChannelCount is 0 before LockForProcess");

        Check(apo->IsInputFormatSupported(nullptr, nullptr, nullptr) == APOERR_FORMAT_NOT_SUPPORTED,
              "null format is rejected, not dereferenced");
        Check(SUCCEEDED(apo->Reset()), "Reset");

        if (rt) rt->Release();
        if (config) config->Release();
        apo->Release();
    }
    if (factory) factory->Release();

    Check(!can_unload || can_unload() == S_FALSE, "DllCanUnloadNow keeps the DLL loaded while locked");

    FreeLibrary(dll);
    CoUninitialize();
    std::printf("\n%s (%d failure(s))\n", g_failures == 0 ? "ALL PASS" : "FAILURES", g_failures);
    return g_failures == 0 ? 0 : 1;
}


