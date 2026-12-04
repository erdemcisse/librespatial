// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// COM entry points. RegisterAPO/UnregisterAPO write the AudioEngine\AudioProcessingObjects
// key audiodg reads to discover APOs; regsvr32 calls DllRegisterServer, which does that.
// Exports are listed in apo.def, so the definitions here are plain STDAPI to match the
// declarations in combaseapi.h.

#include <windows.h>
#include <audioenginebaseapo.h>

#include <atomic>
#include <new>
#include <string>

#include "apo_log.h"
#include "chain_apo.h"

namespace {

using librespatial::detail::LogLine;
using librespatial::detail::ScopedTrace;

// Written by DllMain, printed by the first exported call: DllMain itself cannot log, because
// file IO under the loader lock can deadlock the process that is still loading the DLL.
HMODULE g_module = nullptr;
std::atomic<unsigned long> g_attach_count{0};
std::atomic<unsigned long> g_detach_count{0};
std::atomic<bool> g_module_line_written{false};

void LogModuleOnce() {
    if (g_module_line_written.exchange(true, std::memory_order_relaxed)) return;
    LogLine(L"module base=%p attach=%lu detach=%lu", static_cast<void*>(g_module),
            g_attach_count.load(std::memory_order_relaxed),
            g_detach_count.load(std::memory_order_relaxed));
}

const CLSID kChainApoClsid =
    {0x7f3c1a52, 0x9b21, 0x4a11, {0x8e, 0x5e, 0x2c, 0x44, 0x91, 0x1d, 0x6a, 0xe0}};
const wchar_t kFriendlyName[] = L"LibreSpatial spatial and correction APO";
const wchar_t kCopyright[] = L"Apache-2.0, LibreSpatial contributors";
const wchar_t kEngineRoot[] = L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\";
const wchar_t kClsidRoot[] = L"SOFTWARE\\Classes\\CLSID\\";
const wchar_t kDllPathValue[] = L"DllPath";
const wchar_t kThreadingValue[] = L"ThreadingModel";
const wchar_t kBoth[] = L"Both";

std::wstring GuidText(REFCLSID clsid) {
    wchar_t text[64] = {};
    StringFromGUID2(clsid, text, static_cast<int>(sizeof(text) / sizeof(text[0])));
    return text;
}

bool WriteString(HKEY root, const std::wstring& sub_key, const wchar_t* name,
                 const wchar_t* value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, sub_key.c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY,
                        nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const DWORD bytes = static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t));
    const LSTATUS status =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value), bytes);
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

bool ThisModulePath(std::wstring* path) {
    // GetModuleFileName(nullptr, ...) reports the host process image (regsvr32.exe when
    // registration runs), not this DLL; the module handle has to come from an address inside it.
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&ThisModulePath), &module)) {
        return false;
    }
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(module, buffer, static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])));
    if (length == 0 || length >= static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0]))) {
        return false;
    }
    *path = buffer;
    return true;
}

class Factory final : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        ScopedTrace trace(L"CreateInstance", this);
        auto done = [&](HRESULT hr) {
            trace.SetHr(static_cast<long>(hr));
            return hr;
        };
        if (ppv == nullptr) return done(E_POINTER);
        *ppv = nullptr;
        // audiodg never shows an error to a user: this line is the only record that activation
        // was attempted, and it is written before anything can fail silently.
        LogLine(L"CreateInstance outer=%p riid=%s", static_cast<void*>(outer),
                GuidText(riid).c_str());
        // The engine activates an APO the way a COM aggregator does: it passes its own IUnknown as
        // the outer object, asks for IID_IUnknown, then queries the APO interfaces on what it got
        // back. Answering CLASS_E_NOAGGREGATION there removes the APO from the graph without any
        // visible error (live run, audiodg pid: "CreateInstance refused: aggregation requested").
        // Only IID_IUnknown may be requested through an outer; that is the COM aggregation rule.
        // The object is linked to the outer (SetOuter below) and returns its non-delegating unknown.
        if (outer != nullptr && !(riid == __uuidof(IUnknown))) {
            LogLine(L"CreateInstance refused: aggregation with a non-IUnknown riid");
            return done(CLASS_E_NOAGGREGATION);
        }
        auto* apo = new (std::nothrow) librespatial::ChainApo();
        if (apo == nullptr) {
            LogLine(L"CreateInstance failed: out of memory");
            return done(E_OUTOFMEMORY);
        }
        if (outer != nullptr) {
            // COM aggregation: the outer receives the inner's NON-delegating IUnknown, and the
            // reference this fresh object was constructed with is that pointer. A QueryInterface
            // here would route through the outer and hand the outer back to itself.
            apo->SetOuter(outer);
            *ppv = apo->NonDelegating();
            LogLine(L"CreateInstance aggregated ppv=%p outer=%p live=%ld", *ppv,
                    static_cast<void*>(outer), librespatial::ChainApo::LiveInstances());
            return done(S_OK);
        }
        const HRESULT hr = apo->QueryInterface(riid, ppv);
        apo->Release();
        LogLine(L"CreateInstance riid=%s hr=0x%08lx ppv=%p live=%ld", GuidText(riid).c_str(),
                static_cast<unsigned long>(hr), *ppv,
                librespatial::ChainApo::LiveInstances());
        return done(hr);
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        ScopedTrace trace(L"LockServer", this);
        LogLine(L"LockServer lock=%s", lock ? L"yes" : L"no");
        trace.SetHr(S_OK);
        return S_OK;
    }
};

Factory g_factory;

void FillProperties(APO_REG_PROPERTIES& props) {
    std::memset(&props, 0, sizeof(props));
    props.clsid = kChainApoClsid;
    // No APO_FLAG_INPLACE: the engine is free to hand us distinct input and output buffers,
    // and APOProcess already handles both the in-place and the split case.
    props.Flags = static_cast<APO_FLAG>(APO_FLAG_DEFAULT);
    wcscpy_s(props.szFriendlyName, kFriendlyName);
    wcscpy_s(props.szCopyrightInfo, kCopyright);
    props.u32MajorVersion = 0;
    props.u32MinorVersion = 1;
    props.u32MinInputConnections = 1;
    props.u32MaxInputConnections = 1;
    props.u32MinOutputConnections = 1;
    props.u32MaxOutputConnections = 1;
    props.u32MaxInstances = 0xFFFFFFFF;
    // audiodg reads this list to know which interfaces to request from the factory. Without it
    // the object is created but never queried for IAudioProcessingObject, so nothing loads.
    props.u32NumAPOInterfaces = 1;
    props.iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
}

}  // namespace

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    LogModuleOnce();
    ScopedTrace trace(L"DllGetClassObject", nullptr);
    auto done = [&](HRESULT hr) {
        trace.SetHr(static_cast<long>(hr));
        return hr;
    };
    if (ppv == nullptr) return done(E_POINTER);
    *ppv = nullptr;
    if (rclsid != kChainApoClsid) {
        LogLine(L"DllGetClassObject refused clsid=%s riid=%s", GuidText(rclsid).c_str(),
                GuidText(riid).c_str());
        return done(CLASS_E_CLASSNOTAVAILABLE);
    }
    const HRESULT hr = g_factory.QueryInterface(riid, ppv);
    LogLine(L"DllGetClassObject riid=%s hr=0x%08lx ppv=%p", GuidText(riid).c_str(),
            static_cast<unsigned long>(hr), *ppv);
    return done(hr);
}

STDAPI DllCanUnloadNow() {
    LogModuleOnce();
    ScopedTrace trace(L"DllCanUnloadNow", nullptr);
    // S_FALSE always: the host may still hold interface pointers this module cannot see, and
    // unloading an APO in the middle of a graph is the one failure a host cannot recover from.
    // The count is logged anyway, because a non-zero live count after UnlockForProcess is what a
    // leaked APO looks like from outside.
    const long live = librespatial::ChainApo::LiveInstances();
    LogLine(L"DllCanUnloadNow live=%ld", live);
    trace.SetHr(S_FALSE);
    return S_FALSE;
}

static HRESULT RegisterServerImpl() {
    LogLine(L"DllRegisterServer begin");
    APO_REG_PROPERTIES props{};
    FillProperties(props);
    // RegisterAPO refuses a CLSID that is already registered; re-registering an upgraded build is
    // the normal case, so drop the previous entry first and ignore its absence.
    UnregisterAPO(props.clsid);
    const HRESULT hr = RegisterAPO(&props);
    if (FAILED(hr)) {
        LogLine(L"RegisterAPO failed hr=0x%08lx", static_cast<unsigned long>(hr));
        return hr;
    }

    // audiodg loads an APO through the DllPath value, and the CLSID registration is what makes
    // CoCreateInstance work for hosts that do not go through the AudioEngine list. RegisterAPO
    // writes neither, because an INF install is expected to do it; nothing here has an INF.
    std::wstring module;
    if (!ThisModulePath(&module)) {
        LogLine(L"DllRegisterServer: module path unresolved err=%lu", GetLastError());
        return HRESULT_FROM_WIN32(GetLastError());
    }

    const std::wstring engine = std::wstring(kEngineRoot) + GuidText(kChainApoClsid);
    if (!WriteString(HKEY_LOCAL_MACHINE, engine, kDllPathValue, module.c_str())) return E_FAIL;

    const std::wstring clsid = std::wstring(kClsidRoot) + GuidText(kChainApoClsid);
    if (!WriteString(HKEY_LOCAL_MACHINE, clsid, nullptr, kFriendlyName)) return E_FAIL;
    const std::wstring inproc = clsid + L"\\InprocServer32";
    if (!WriteString(HKEY_LOCAL_MACHINE, inproc, nullptr, module.c_str())) return E_FAIL;
    if (!WriteString(HKEY_LOCAL_MACHINE, inproc, kThreadingValue, kBoth)) return E_FAIL;
    LogLine(L"DllRegisterServer ok module=%s", module.c_str());
    return S_OK;
}

static HRESULT UnregisterServerImpl() {
    LogLine(L"DllUnregisterServer begin");
    APO_REG_PROPERTIES props{};
    FillProperties(props);
    const HRESULT hr = UnregisterAPO(props.clsid);
    const std::wstring clsid = std::wstring(kClsidRoot) + GuidText(kChainApoClsid);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsid.c_str());
    const std::wstring engine = std::wstring(kEngineRoot) + GuidText(kChainApoClsid);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, engine.c_str());
    return hr;
}

// The exported entry points only report; the work sits in the two impl functions above, so the
// trace line cannot be missed by an early return.
STDAPI DllRegisterServer() {
    ScopedTrace trace(L"DllRegisterServer", nullptr);
    const HRESULT hr = RegisterServerImpl();
    LogLine(L"DllRegisterServer hr=0x%08lX", static_cast<unsigned long>(hr));
    trace.SetHr(static_cast<long>(hr));
    return hr;
}

STDAPI DllUnregisterServer() {
    ScopedTrace trace(L"DllUnregisterServer", nullptr);
    const HRESULT hr = UnregisterServerImpl();
    LogLine(L"DllUnregisterServer hr=0x%08lX", static_cast<unsigned long>(hr));
    trace.SetHr(static_cast<long>(hr));
    return hr;
}

// Loader notification. The counters matter to a crash report: an attach without a matching
// detach is the ordinary state of a process that died, and a second attach means the host loaded
// two copies of this module. Nothing is written here, because file IO under the loader lock can
// deadlock the very process that is still loading; the first exported call prints the counters.
BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        g_attach_count.fetch_add(1, std::memory_order_relaxed);
        DisableThreadLibraryCalls(module);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_detach_count.fetch_add(1, std::memory_order_relaxed);
    }
    return TRUE;
}

