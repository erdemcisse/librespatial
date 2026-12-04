// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors

#include "child_chain.h"

#include <mmdeviceapi.h>
#include <objbase.h>

#include <vector>

#include "apo_log.h"

namespace librespatial {
namespace {

std::wstring ReadStringValue(HKEY root, const wchar_t* subkey, const wchar_t* value) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return {};

    DWORD type = 0;
    DWORD bytes = 0;
    std::wstring out;
    if (RegQueryValueExW(key, value, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ || type == REG_MULTI_SZ) &&
        bytes >= sizeof(wchar_t)) {
        std::vector<wchar_t> buffer(bytes / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(key, value, nullptr, &type, reinterpret_cast<LPBYTE>(buffer.data()),
                             &bytes) == ERROR_SUCCESS) {
            out.assign(buffer.data());  // the double NUL keeps REG_MULTI_SZ harmless
        }
    }
    RegCloseKey(key);
    return out;
}

std::wstring EnvironmentValue(const wchar_t* name) {
    wchar_t buffer[512] = {};
    const DWORD n = GetEnvironmentVariableW(name, buffer, 512);
    if (n == 0 || n >= 512) return {};
    return buffer;
}

std::wstring ChildDllPath(const std::wstring& clsid) {
    const std::wstring subkey =
        L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\" + clsid;
    return ReadStringValue(HKEY_LOCAL_MACHINE, subkey.c_str(), L"DllPath");
}

std::wstring OriginalApoRecord(const std::wstring& endpoint_guid) {
    return ReadStringValue(HKEY_LOCAL_MACHINE, L"SOFTWARE\\LibreSpatial\\OriginalAPO",
                           endpoint_guid.c_str());
}

// Fallback for the single-endpoint case: exactly one recorded install means there is no
// ambiguity about which displaced effect was displaced. The installer records each device as a
// VALUE named after its endpoint GUID (not as a subkey), so this counts values.
bool SingleOriginalApo(std::wstring* name) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\LibreSpatial\\OriginalAPO", 0, KEY_READ,
                      &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD values = 0;
    wchar_t buffer[256] = {};
    DWORD length = 255;
    DWORD type = 0;
    const LONG info = RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                       &values, nullptr, nullptr, nullptr, nullptr);
    bool found = false;
    if (info == ERROR_SUCCESS && values == 1 &&
        RegEnumValueW(key, 0, buffer, &length, nullptr, &type, nullptr, nullptr) == ERROR_SUCCESS &&
        length > 0 && (type == REG_SZ || type == REG_EXPAND_SZ)) {
        *name = std::wstring(buffer, length);
        found = true;
    }
    RegCloseKey(key);
    return found;
}

// pDeviceCollection's last item is the endpoint itself, per the APOInitSystemEffects2
// contract; its device id carries the GUID that names the MMDevices render key.
bool EndpointGuidFromInit(const void* init_data, UINT32 init_size, std::wstring* guid) {
    if (init_data == nullptr || init_size < sizeof(APOInitSystemEffects2)) return false;
    const auto* init = static_cast<const APOInitSystemEffects2*>(init_data);
    if (init->APOInit.cbSize < sizeof(APOInitSystemEffects2)) return false;
    if (init->pDeviceCollection == nullptr) return false;

    UINT count = 0;
    if (FAILED(init->pDeviceCollection->GetCount(&count)) || count == 0) return false;

    IMMDevice* device = nullptr;
    if (FAILED(init->pDeviceCollection->Item(count - 1, &device)) || device == nullptr) {
        return false;
    }
    LPWSTR id = nullptr;
    bool ok = false;
    if (SUCCEEDED(device->GetId(&id)) && id != nullptr) ok = EndpointIdToKey(id, guid);
    CoTaskMemFree(id);
    device->Release();
    return ok;
}

}  // namespace

bool ResolveChildPaths(const void* init_data, UINT32 init_size, ChildPaths* out) {
    if (out == nullptr) return false;
    *out = ChildPaths{};

    std::wstring clsid;
    std::wstring via;

#ifdef LIBRESPATIAL_TEST_HOOKS
    // Test build only (CMake defines LIBRESPATIAL_TEST_HOOKS there): the self-tests aim the chain
    // at the mock DLL. A shipped binary never reads these variables, so nothing on a user's
    // machine can redirect the child load (review R46).
    const std::wstring env_clsid = EnvironmentValue(L"LIBRESPATIAL_CHILD_CLSID");
    if (!env_clsid.empty() && NormalizeClsidText(env_clsid.c_str(), &clsid)) {
        via = L"env";
        out->dll_path = EnvironmentValue(L"LIBRESPATIAL_CHILD_DLL");
    } else
#endif
    {
        std::wstring guid;
        if (EndpointGuidFromInit(init_data, init_size, &guid)) {
            std::wstring slot;
            std::wstring record_clsid;
            std::wstring backup;
            if (SplitOriginalApoRecord(OriginalApoRecord(guid).c_str(), &slot, &record_clsid,
                                       &backup)) {
                clsid = record_clsid;
                via = L"device";
                out->endpoint_guid = guid;
            }
        }
        if (clsid.empty()) {
            std::wstring only;
            std::wstring slot;
            std::wstring record_clsid;
            std::wstring backup;
            if (SingleOriginalApo(&only) &&
                SplitOriginalApoRecord(OriginalApoRecord(only).c_str(), &slot, &record_clsid,
                                       &backup)) {
                clsid = record_clsid;
                via = L"single";
                out->endpoint_guid = only;
            }
        }
    }

    if (clsid.empty()) return false;
    if (out->dll_path.empty()) out->dll_path = ChildDllPath(clsid);
    out->clsid = clsid;
    out->via = via;
    return true;
}

bool CreateChildApo(const ChildPaths& paths, UINT32 init_size, BYTE* init_data, ChildApo* out) {
    if (out == nullptr || paths.clsid.empty()) return false;
    *out = ChildApo{};

    CLSID clsid{};
    if (FAILED(CLSIDFromString(const_cast<LPOLESTR>(paths.clsid.c_str()), &clsid))) return false;

    IAudioProcessingObject* apo = nullptr;
    HMODULE module = nullptr;

    if (!paths.dll_path.empty()) {
        module =
            LoadLibraryExW(paths.dll_path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (module != nullptr) {
            using GetClassObjectFn = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
            auto get_class_object =
                reinterpret_cast<GetClassObjectFn>(GetProcAddress(module, "DllGetClassObject"));
            IClassFactory* factory = nullptr;
            if (get_class_object != nullptr &&
                SUCCEEDED(get_class_object(clsid, IID_IClassFactory,
                                           reinterpret_cast<void**>(&factory))) &&
                factory != nullptr) {
                factory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject),
                                        reinterpret_cast<void**>(&apo));
                factory->Release();
            }
        }
        if (apo == nullptr) {
            FreeLibrary(module);
            module = nullptr;
        }
    }

    if (apo == nullptr) {
        // Last resort for APOs that are registered as ordinary COM in-process servers.
        CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER,
                         __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&apo));
    }

    if (apo == nullptr) {
        detail::LogLine(L"child create fail clsid=%s via=%s", paths.clsid.c_str(),
                        paths.via.c_str());
        return false;
    }

    const HRESULT hr = apo->Initialize(init_size, init_data);
    if (FAILED(hr)) {
        detail::LogLine(L"child initialize fail clsid=%s hr=0x%08lX", paths.clsid.c_str(),
                        static_cast<unsigned long>(hr));
        apo->Release();
        if (module != nullptr) FreeLibrary(module);
        return false;
    }

    IAudioProcessingObjectConfiguration* config = nullptr;
    if (FAILED(apo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration),
                                   reinterpret_cast<void**>(&config))) ||
        config == nullptr) {
        detail::LogLine(L"child has no configuration interface clsid=%s", paths.clsid.c_str());
        apo->Release();
        if (module != nullptr) FreeLibrary(module);
        return false;
    }

    HNSTIME latency = 0;
    apo->GetLatency(&latency);

    out->apo = apo;
    out->config = config;
    out->latency = latency;
    out->module = module;
    detail::LogLine(L"child create ok clsid=%s dll=%s latency=%lld", paths.clsid.c_str(),
                    paths.dll_path.c_str(), static_cast<long long>(latency));
    return true;
}

void ReleaseChildApo(ChildApo* child) {
    if (child == nullptr) return;
    if (child->config != nullptr) {
        child->config->Release();
        child->config = nullptr;
    }
    if (child->apo != nullptr) {
        child->apo->Release();
        child->apo = nullptr;
    }
    if (child->module != nullptr) {
        FreeLibrary(child->module);
        child->module = nullptr;
    }
    child->locked = false;
}

}  // namespace librespatial
