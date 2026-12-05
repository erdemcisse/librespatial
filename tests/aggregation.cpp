// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// The aggregation contract, as the audio engine uses it. audiodg does not create an APO as a
// standalone object: it passes an outer IUnknown (the engine's own APO wrapper) and expects COM
// aggregation. The live log of 2026-12-04 shows "CreateInstance outer=set", so this object was
// aggregated every time it crashed the engine.
//
// What COM aggregation requires of the inner object, all four asserted below:
//   * CreateInstance(outer, riid != IID_IUnknown) -> CLASS_E_NOAGGREGATION;
//   * the pointer handed back for IID_IUnknown is a SEPARATE, non-delegating IUnknown;
//   * every other interface's AddRef/Release goes to the outer, never to the inner;
//   * QueryInterface(IID_IUnknown) through any of our interfaces returns the outer.
// A single shared IUnknown breaks the last three: the engine releases the outer once per interface
// it holds, the outer frees itself while the APO is still in the graph, and the next call into the
// APO reads freed memory - an access violation inside audiodg, with nothing in our log after the
// last call we did answer.
//
// usage: os_aggregation <osapo.dll> <MockChildApo.dll> <child-clsid>

#include <windows.h>

#include <audioenginebaseapo.h>
#include <objbase.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fake_media_type.h"

namespace {

using test_support::FakeMediaType;

constexpr CLSID kProductClsid = {
    0x7f3c1a52, 0x9b21, 0x4a11, {0x8e, 0x5e, 0x2c, 0x44, 0x91, 0x1d, 0x6a, 0xe0}};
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

std::string ReadApoLog() {
    wchar_t directory[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"LIBRESPATIAL_LOG_DIR", directory, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    const std::wstring path = std::wstring(directory) + L"\\apo.log";
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return {};
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

int CountSince(const std::string& log, std::size_t from, const std::string& needle) {
    int count = 0;
    std::size_t at = log.find(needle, from);
    while (at != std::string::npos) {
        ++count;
        at = log.find(needle, at + needle.size());
    }
    return count;
}

// The outer object the engine supplies. It counts only its own references, so any AddRef the APO
// sends to the wrong object shows up here as a missing increment.
class FakeOuter final : public IUnknown {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) return E_POINTER;
        if (riid == __uuidof(IUnknown)) {
            *ppv = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        // The engine's outer forwards the APO interfaces to the inner object; that is how the
        // engine reaches IAudioProcessingObject once the APO is aggregated.
        if (inner_ != nullptr) return inner_->QueryInterface(riid, ppv);
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const long now = --refs_;
        if (now == 0) destroyed_.store(true);
        return static_cast<ULONG>(now);
    }

    long Refs() const { return refs_.load(); }
    bool Destroyed() const { return destroyed_.load(); }
    void SetInner(IUnknown* inner) { inner_ = inner; }

private:
    std::atomic<long> refs_{1};
    std::atomic<bool> destroyed_{false};
    IUnknown* inner_ = nullptr;
};

// LiveInstances() lives inside the DLL; DllCanUnloadNow logs it, so the log is where it is read.
bool LiveInstancesZero(HMODULE module) {
    using CanUnloadFn = HRESULT(WINAPI*)();
    auto can_unload = reinterpret_cast<CanUnloadFn>(GetProcAddress(module, "DllCanUnloadNow"));
    if (can_unload == nullptr) return false;
    const std::size_t before = ReadApoLog().size();
    can_unload();
    return CountSince(ReadApoLog(), before, "DllCanUnloadNow live=0\r\n") == 1;
}

// The outer the way a real aggregator is built: it owns the inner's non-delegating IUnknown and
// releases it in its own teardown, when its last reference goes. That teardown runs inside the
// inner's delegated Release, so the inner object is deleted before that Release returns.
std::atomic<int> g_owning_outers_destroyed{0};

class OwningOuter final : public IUnknown {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) return E_POINTER;
        if (riid == __uuidof(IUnknown)) {
            *ppv = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        if (inner_ != nullptr) return inner_->QueryInterface(riid, ppv);
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const long now = --refs_;
        if (now == 0) {
            IUnknown* const inner = inner_;
            inner_ = nullptr;
            if (inner != nullptr) inner->Release();
            ++g_owning_outers_destroyed;
            delete this;
        }
        return static_cast<ULONG>(now);
    }
    void SetInner(IUnknown* inner) { inner_ = inner; }

private:
    ~OwningOuter() = default;
    std::atomic<long> refs_{1};
    IUnknown* inner_ = nullptr;
};
}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 4) {
        std::printf("usage: os_aggregation <osapo.dll> <mock.dll> <clsid>\n");
        return 2;
    }
    const std::wstring apo_path = Widen(argv[1]);
    const std::wstring mock_path = Widen(argv[2]);
    const std::wstring child_clsid = Widen(argv[3]);
    SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_CLSID", child_clsid.c_str());
    SetEnvironmentVariableW(L"LIBRESPATIAL_CHILD_DLL", mock_path.c_str());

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
    if (get_class_object == nullptr) return 1;

    IClassFactory* factory = nullptr;
    Check(SUCCEEDED(get_class_object(kProductClsid, IID_IClassFactory,
                                     reinterpret_cast<void**>(&factory))) &&
              factory != nullptr,
          "factory created for the product CLSID");
    if (factory == nullptr) return 1;

    const std::size_t log_start = ReadApoLog().size();

    // 1. Aggregated with any riid other than IUnknown is not a legal request.
    {
        FakeOuter outer;
        IAudioProcessingObject* wrong = nullptr;
        const HRESULT hr =
            factory->CreateInstance(&outer, __uuidof(IAudioProcessingObject),
                                    reinterpret_cast<void**>(&wrong));
        Check(hr == CLASS_E_NOAGGREGATION && wrong == nullptr,
              "aggregation with IAudioProcessingObject returns CLASS_E_NOAGGREGATION");
        if (wrong != nullptr) wrong->Release();
    }

    // 2. The rules of the aggregation idiom, checked through a live object. The engine reaches the
    // APO through its own outer, and every reference it takes that way must land on the outer.
    {
        FakeOuter outer;  // holds one reference of its own, the way the engine's wrapper does
        const long base = outer.Refs();
        IUnknown* control = nullptr;
        const HRESULT hr = factory->CreateInstance(&outer, __uuidof(IUnknown),
                                                   reinterpret_cast<void**>(&control));
        Check(SUCCEEDED(hr) && control != nullptr, "aggregated create returns the inner unknown");
        Check(control != static_cast<IUnknown*>(&outer),
              "the returned unknown is not the outer object itself");
        if (control != nullptr) {
            outer.SetInner(control);

            IAudioProcessingObject* apo = nullptr;
            Check(SUCCEEDED(outer.QueryInterface(__uuidof(IAudioProcessingObject),
                                                  reinterpret_cast<void**>(&apo))) &&
                      apo != nullptr,
                  "the outer reaches the APO interface");
            Check(outer.Refs() == base + 1,
                  "an interface obtained through the inner object adds a reference to the OUTER");

            if (apo != nullptr) {
                // Identity: through any of our interfaces, IUnknown is the outer.
                IUnknown* identity = nullptr;
                Check(SUCCEEDED(apo->QueryInterface(__uuidof(IUnknown),
                                                    reinterpret_cast<void**>(&identity))) &&
                          identity == static_cast<IUnknown*>(&outer),
                      "QueryInterface(IUnknown) through the APO hands back the outer, not the inner");
                if (identity != nullptr) identity->Release();
                Check(outer.Refs() == base + 1,
                      "releasing that identity releases the OUTER, not the inner");
            }

            IAudioProcessingObjectConfiguration* config = nullptr;
            Check(SUCCEEDED(control->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration),
                                                    reinterpret_cast<void**>(&config))) &&
                      config != nullptr,
                  "QueryInterface(configuration) through the inner unknown");
            Check(outer.Refs() == base + 2,
                  "QueryInterface(configuration) adds a reference to the OUTER");
            if (config != nullptr) {
                config->Release();
                Check(outer.Refs() == base + 1,
                      "releasing the configuration interface releases the OUTER");
            }
            if (apo != nullptr) {
                apo->Release();
                Check(outer.Refs() == base,
                      "releasing an interface releases the OUTER, not the inner");
            }

            // The control reference is the outer's own handle on us: dropping it destroys this
            // instance once and leaves the outer's count untouched.
            const std::size_t before_release = ReadApoLog().size();
            control->Release();
            control = nullptr;
            Check(outer.Refs() == base, "releasing the inner unknown does not touch the OUTER's count");
            const std::string after_release = ReadApoLog();
            Check(CountSince(after_release, before_release, "ChainApo destroyed") == 1,
                  "dropping the control reference destroys the instance exactly once");
        }
    }

    // 3. Engine order, aggregated. Every call the engine makes between Initialize and
    // LockForProcess is in the list, because the live crash sits between those two.
    {
        FakeOuter outer;
        IUnknown* control = nullptr;
        Check(SUCCEEDED(factory->CreateInstance(&outer, __uuidof(IUnknown),
                                                reinterpret_cast<void**>(&control))) &&
                  control != nullptr,
              "aggregated create for the engine order replay");
        if (control != nullptr) {
            outer.SetInner(control);
            IAudioProcessingObject* apo = nullptr;
            IAudioProcessingObjectConfiguration* config = nullptr;
            IAudioProcessingObjectRT* rt = nullptr;
            IAudioSystemEffects* effects = nullptr;
            IAudioSystemEffects2* effects2 = nullptr;
            if (SUCCEEDED(outer.QueryInterface(__uuidof(IAudioProcessingObject),
                                               reinterpret_cast<void**>(&apo))) &&
                SUCCEEDED(outer.QueryInterface(__uuidof(IAudioProcessingObjectConfiguration),
                                               reinterpret_cast<void**>(&config))) &&
                SUCCEEDED(outer.QueryInterface(__uuidof(IAudioProcessingObjectRT),
                                               reinterpret_cast<void**>(&rt))) &&
                SUCCEEDED(outer.QueryInterface(__uuidof(IAudioSystemEffects),
                                               reinterpret_cast<void**>(&effects))) &&
                SUCCEEDED(outer.QueryInterface(__uuidof(IAudioSystemEffects2),
                                               reinterpret_cast<void**>(&effects2)))) {
                Check(true, "aggregated QueryInterface for all five interfaces");
            } else {
                Check(false, "aggregated QueryInterface for all five interfaces");
            }

            if (apo != nullptr) {
                // An 88-byte APOInitSystemEffects2, the block size the live log reported.
                alignas(APOInitSystemEffects2) BYTE block[sizeof(APOInitSystemEffects2)] = {};
                auto* init = reinterpret_cast<APOInitSystemEffects2*>(block);
                Check(sizeof(block) == 88, "APOInitSystemEffects2 is the 88-byte block audiodg sent");
                init->APOInit.cbSize = static_cast<UINT32>(sizeof(block));
                init->APOInit.clsid = kProductClsid;
                init->InitializeForDiscoveryOnly = FALSE;
                HRESULT hr = apo->Initialize(static_cast<UINT32>(sizeof(block)), block);
                Check(hr == S_OK, "aggregated Initialize S_OK");

                const std::string log_after_init = ReadApoLog();
                Check(log_after_init.find("child ready") != std::string::npos,
                      "a normal activation resolves and creates the child");

                FakeMediaType input(2, 48000);
                const long refs_before = input.Refs();
                IAudioMediaType* supported = nullptr;
                hr = apo->IsInputFormatSupported(nullptr, &input, &supported);
                Check(hr == S_OK && supported == &input,
                      "aggregated IsInputFormatSupported accepts the requested format");
                Check(input.Refs() == refs_before + 1,
                      "the accepted media type gains exactly one reference");
                if (supported != nullptr) supported->Release();
                Check(input.Refs() == refs_before,
                      "releasing the accepted media type returns the count to where it was");

                FakeMediaType pcm(2, 48000);
                pcm.SetSubFormat(test_support::kSubtypePcm);
                const long pcm_before = pcm.Refs();
                IAudioMediaType* refused = reinterpret_cast<IAudioMediaType*>(0x1);
                hr = apo->IsInputFormatSupported(nullptr, &pcm, &refused);
                Check(hr == APOERR_FORMAT_NOT_SUPPORTED && refused == nullptr,
                      "a refused format hands back a null pointer");
                Check(pcm.Refs() == pcm_before, "a refused format is not referenced");

                FakeMediaType output(2, 48000);
                const long out_before = output.Refs();
                IAudioMediaType* out_supported = nullptr;
                hr = apo->IsOutputFormatSupported(nullptr, &output, &out_supported);
                Check(hr == S_OK && out_supported == &output,
                      "IsOutputFormatSupported accepts the requested format");
                Check(output.Refs() == out_before + 1,
                      "the accepted output media type gains exactly one reference");
                if (out_supported != nullptr) out_supported->Release();

                HNSTIME latency = 0;
                Check(SUCCEEDED(apo->GetLatency(&latency)), "aggregated GetLatency");
                APO_REG_PROPERTIES* props = nullptr;
                Check(SUCCEEDED(apo->GetRegistrationProperties(&props)) && props != nullptr,
                      "aggregated GetRegistrationProperties");
                if (props != nullptr) CoTaskMemFree(props);

                if (config != nullptr) {
                    // The engine always passes real descriptors; a null pair would be refused for
                    // reasons that have nothing to do with aggregation.
                    FakeMediaType in_type(2, 48000);
                    FakeMediaType out_type(2, 48000);
                    APO_CONNECTION_DESCRIPTOR in_desc{};
                    in_desc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
                    in_desc.pBuffer = 0;
                    in_desc.u32MaxFrameCount = 128;
                    in_desc.pFormat = &in_type;
                    APO_CONNECTION_DESCRIPTOR out_desc = in_desc;
                    out_desc.pFormat = &out_type;
                    APO_CONNECTION_DESCRIPTOR* inputs[1] = {&in_desc};
                    APO_CONNECTION_DESCRIPTOR* outputs[1] = {&out_desc};
                    hr = config->LockForProcess(1, inputs, 1, outputs);
                    Check(SUCCEEDED(hr), "aggregated LockForProcess");

                    if (rt != nullptr) {
                        std::vector<float> src(2 * 128, 0.125f);
                        std::vector<float> dst(2 * 128, 0.0f);
                        APO_CONNECTION_PROPERTY in_prop{};
                        in_prop.pBuffer = reinterpret_cast<UINT_PTR>(src.data());
                        in_prop.u32ValidFrameCount = 128;
                        in_prop.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(0);
                        in_prop.u32Signature = 0x1234;
                        APO_CONNECTION_PROPERTY out_prop = in_prop;
                        out_prop.pBuffer = reinterpret_cast<UINT_PTR>(dst.data());
                        APO_CONNECTION_PROPERTY* process_inputs[1] = {&in_prop};
                        APO_CONNECTION_PROPERTY* process_outputs[1] = {&out_prop};
                        rt->APOProcess(1, process_inputs, 1, process_outputs);
                        Check(out_prop.u32ValidFrameCount == 128,
                              "aggregated APOProcess hands the block back");
                    } else {
                        Check(false, "aggregated IAudioProcessingObjectRT through the outer");
                    }

                    hr = config->UnlockForProcess();
                    Check(SUCCEEDED(hr), "aggregated UnlockForProcess");
                }
            } else {
                Check(false, "aggregated IAudioProcessingObject through the outer");
            }

            if (effects2 != nullptr) {
                LPGUID list = nullptr;
                UINT count = 0;
                Check(SUCCEEDED(effects2->GetEffectsList(&list, &count, nullptr)) && count == 0,
                      "aggregated GetEffectsList");
            }
            if (effects2 != nullptr) effects2->Release();
            if (effects != nullptr) effects->Release();
            if (rt != nullptr) rt->Release();
            if (config != nullptr) config->Release();
            if (apo != nullptr) apo->Release();
            control->Release();
        }
    }

    // 4. A discovery pass must not build the child chain: InitializeForDiscoveryOnly exists so the
    // engine can enumerate an APO without paying for its graph.
    {
        FakeOuter outer;
        IUnknown* control = nullptr;
        Check(SUCCEEDED(factory->CreateInstance(&outer, __uuidof(IUnknown),
                                                reinterpret_cast<void**>(&control))) &&
                  control != nullptr,
              "aggregated create for the discovery pass");
        if (control != nullptr) {
            outer.SetInner(control);
            IAudioProcessingObject* apo = nullptr;
            if (SUCCEEDED(control->QueryInterface(__uuidof(IAudioProcessingObject),
                                                  reinterpret_cast<void**>(&apo))) &&
                apo != nullptr) {
                const std::string before = ReadApoLog();
                alignas(APOInitSystemEffects2) BYTE block[sizeof(APOInitSystemEffects2)] = {};
                auto* init = reinterpret_cast<APOInitSystemEffects2*>(block);
                init->APOInit.cbSize = static_cast<UINT32>(sizeof(block));
                init->APOInit.clsid = kProductClsid;
                init->InitializeForDiscoveryOnly = TRUE;
                Check(apo->Initialize(static_cast<UINT32>(sizeof(block)), block) == S_OK,
                      "discovery Initialize S_OK");
                const std::string after = ReadApoLog();
                Check(CountSince(after, before.size(), "discovery_only=yes") == 1,
                      "the discovery flag reaches the log");
                Check(CountSince(after, before.size(), "child ready") == 0,
                      "a discovery pass does not create the child");
                apo->Release();
            }
            control->Release();
        }
    }

    // 5. Unaggregated creation still works, and the object dies when its last reference goes.
    {
        IAudioProcessingObject* apo = nullptr;
        Check(SUCCEEDED(factory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject),
                                                reinterpret_cast<void**>(&apo))) &&
                  apo != nullptr,
              "unaggregated CreateInstance still works");
        if (apo != nullptr) apo->Release();
    }

    // 6. Teardown the way audiodg does it: the engine holds only an interface pointer obtained
    // through the inner, the outer's own reference is already gone, and releasing that pointer is
    // the outer's last release. The outer's teardown then deletes the inner INSIDE the inner's
    // delegated Release; nothing in that Release may read a member afterwards.
    {
        auto* outer = new OwningOuter();
        IUnknown* control = nullptr;
        Check(SUCCEEDED(factory->CreateInstance(outer, __uuidof(IUnknown),
                                                reinterpret_cast<void**>(&control))) &&
                  control != nullptr,
              "aggregated create for the owning outer");
        if (control != nullptr) {
            outer->SetInner(control);
            IAudioProcessingObject* apo = nullptr;
            Check(SUCCEEDED(control->QueryInterface(__uuidof(IAudioProcessingObject),
                                                    reinterpret_cast<void**>(&apo))) &&
                      apo != nullptr,
                  "IAudioProcessingObject through the inner unknown (owning outer)");
            outer->Release();  // the outer's own initial reference; apo keeps it alive
            if (apo != nullptr) {
                const std::size_t before = ReadApoLog().size();
                apo->Release();  // last reference: the outer and the inner both die in here
                const std::string after = ReadApoLog();
                Check(CountSince(after, before, "ChainApo destroyed") == 1,
                      "the last interface release destroys the inner exactly once");
                Check(CountSince(after, before, "Release delegated to outer=") == 1,
                      "the delegated Release still logs after the outer let go");
            }
        } else {
            outer->Release();
        }
        Check(g_owning_outers_destroyed.load() == 1, "the owning outer destroyed itself once");
        Check(LiveInstancesZero(module), "no ChainApo instance left alive");
    }
    factory->Release();

    const std::string log = ReadApoLog();
    Check(CountSince(log, log_start, "ChainApo destroyed") == 5,
          "one destroyed line per created object, no double destruction");

    std::printf("aggregation: %d check(s) failed\n", g_failures);
    CoUninitialize();
    return g_failures == 0 ? 0 : 1;
}
