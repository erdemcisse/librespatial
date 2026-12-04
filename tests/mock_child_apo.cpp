// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Stand-in for a displaced effect: same COM shape, deterministically observable behaviour
// (halve every sample, claim a 12345 unit latency, append to a marker file when locked).
// tests/chain_host.cpp proves the wrapper really creates, initialises, locks and runs it.

#include <windows.h>

#include <audioenginebaseapo.h>
#include <objbase.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

namespace {

constexpr CLSID kMockClsid = {
    0xc1d0f0a0, 0x1111, 0x4b2b, {0x9a, 0x10, 0x00, 0x00, 0xaa, 0xbb, 0xcc, 0xdd}};

constexpr float kGain = 0.5f;
constexpr HNSTIME kMockLatency = 12345;

void AppendMarker(const char* line) {
    wchar_t path[512] = {};
    const DWORD n = GetEnvironmentVariableW(L"LIBRESPATIAL_MOCK_MARKER", path, 512);
    if (n == 0 || n >= 512) return;
    const HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>(std::strlen(line)), &written, nullptr);
    CloseHandle(file);
}

// A child that cannot work in place has to be handed a buffer of its own (review A15). Setting
// LIBRESPATIAL_MOCK_INPLACE=0 makes this mock refuse the in-place flag; the chain test then checks
// the buffers stay distinct and the result still reaches the output.
bool InplaceAllowed() {
    wchar_t value[8] = {};
    const DWORD n = GetEnvironmentVariableW(L"LIBRESPATIAL_MOCK_INPLACE", value, 8);
    return !(n == 1 && value[0] == L'0');
}

class MockChildApo final : public IAudioProcessingObject,
                           public IAudioProcessingObjectConfiguration,
                           public IAudioProcessingObjectRT {
public:
    MockChildApo() = default;

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioProcessingObject)) {
            *ppv = static_cast<IAudioProcessingObject*>(this);
        } else if (riid == __uuidof(IAudioProcessingObjectConfiguration)) {
            *ppv = static_cast<IAudioProcessingObjectConfiguration*>(this);
        } else if (riid == __uuidof(IAudioProcessingObjectRT)) {
            *ppv = static_cast<IAudioProcessingObjectRT*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const long now = --refs_;
        if (now == 0) delete this;
        return static_cast<ULONG>(now);
    }

    STDMETHODIMP Reset() override { return S_OK; }
    STDMETHODIMP GetLatency(HNSTIME* time) override {
        if (time == nullptr) return E_POINTER;
        *time = kMockLatency;
        return S_OK;
    }
    STDMETHODIMP GetRegistrationProperties(APO_REG_PROPERTIES** props) override {
        if (props == nullptr) return E_POINTER;
        auto* p = static_cast<APO_REG_PROPERTIES*>(CoTaskMemAlloc(sizeof(APO_REG_PROPERTIES)));
        if (p == nullptr) return E_OUTOFMEMORY;
        std::memset(p, 0, sizeof(*p));
        p->clsid = kMockClsid;
        p->Flags = InplaceAllowed()
                        ? static_cast<APO_FLAG>(APO_FLAG_DEFAULT | APO_FLAG_INPLACE)
                        : static_cast<APO_FLAG>(APO_FLAG_DEFAULT);
        wcscpy_s(p->szFriendlyName, L"LibreSpatial mock child APO");
        p->u32MinInputConnections = 1;
        p->u32MaxInputConnections = 1;
        p->u32MinOutputConnections = 1;
        p->u32MaxOutputConnections = 1;
        return S_OK;
    }
    STDMETHODIMP Initialize(UINT32 data_size, BYTE* data) override {
        (void)data_size;
        (void)data;
        if (initialized_) return APOERR_ALREADY_INITIALIZED;
        initialized_ = true;
        AppendMarker("initialize\n");
        return S_OK;
    }
    STDMETHODIMP IsInputFormatSupported(IAudioMediaType* opposite, IAudioMediaType* requested,
                                        IAudioMediaType** supported) override {
        (void)opposite;
        (void)requested;
        if (supported != nullptr) *supported = nullptr;
        return S_OK;
    }
    STDMETHODIMP IsOutputFormatSupported(IAudioMediaType* opposite, IAudioMediaType* requested,
                                         IAudioMediaType** supported) override {
        return IsInputFormatSupported(opposite, requested, supported);
    }
    STDMETHODIMP GetInputChannelCount(UINT32* count) override {
        if (count == nullptr) return E_POINTER;
        *count = channels_;
        return S_OK;
    }

    STDMETHODIMP LockForProcess(UINT32 input_count, APO_CONNECTION_DESCRIPTOR** inputs,
                                UINT32 output_count, APO_CONNECTION_DESCRIPTOR** outputs) override {
        if (input_count != 1 || output_count != 1 || inputs == nullptr || outputs == nullptr) {
            return APOERR_INVALID_CONNECTION_FORMAT;
        }
        const WAVEFORMATEX* wfx = inputs[0]->pFormat != nullptr ? inputs[0]->pFormat->GetAudioFormat()
                                                                : nullptr;
        if (wfx == nullptr) return APOERR_FORMAT_NOT_SUPPORTED;
        channels_ = wfx->nChannels;
        locked_ = true;
        AppendMarker("lock\n");
        return S_OK;
    }
    STDMETHODIMP UnlockForProcess() override {
        locked_ = false;
        return S_OK;
    }

    void STDMETHODCALLTYPE APOProcess(UINT32 input_count, APO_CONNECTION_PROPERTY** inputs,
                                      UINT32 output_count, APO_CONNECTION_PROPERTY** outputs) override {
        if (input_count != 1 || output_count != 1 || inputs == nullptr || outputs == nullptr) return;
        APO_CONNECTION_PROPERTY* in = inputs[0];
        APO_CONNECTION_PROPERTY* out = outputs[0];
        if (in == nullptr || out == nullptr || in->pBuffer == 0 || out->pBuffer == 0) return;
        const UINT32 frames = in->u32ValidFrameCount;
        auto* src = reinterpret_cast<const float*>(in->pBuffer);
        auto* dst = reinterpret_cast<float*>(out->pBuffer);
        const std::size_t samples = static_cast<std::size_t>(frames) * channels_;
        for (std::size_t i = 0; i < samples; ++i) dst[i] = src[i] * kGain;
        out->u32ValidFrameCount = frames;
        out->u32BufferFlags = in->u32BufferFlags;
        char alias[64];
        std::snprintf(alias, sizeof(alias), "call aliased=%u\n",
                      in->pBuffer == out->pBuffer ? 1u : 0u);
        AppendMarker(alias);
        // Every call, not only the first: the chain tests assert what the host told the child
        // (review A17), and a first-call-only marker cannot show a later block.
        char call[64];
        std::snprintf(call, sizeof(call), "call in-flags=%u\n",
                      static_cast<unsigned>(in->u32BufferFlags));
        AppendMarker(call);
        if (calls_++ == 0) AppendMarker("process\n");
    }
    UINT32 STDMETHODCALLTYPE CalcInputFrames(UINT32 frames) override { return frames; }
    UINT32 STDMETHODCALLTYPE CalcOutputFrames(UINT32 frames) override { return frames; }

private:
    std::atomic<long> refs_{1};
    UINT32 channels_ = 2;
    bool initialized_ = false;
    bool locked_ = false;
    unsigned calls_ = 0;
};

class MockFactory final : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++refs_); }
    STDMETHODIMP_(ULONG) Release() override {
        const long now = --refs_;
        if (now == 0) delete this;
        return static_cast<ULONG>(now);
    }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (ppv == nullptr) return E_POINTER;
        *ppv = nullptr;
        if (outer != nullptr) return CLASS_E_NOAGGREGATION;
        auto* apo = new (std::nothrow) MockChildApo();
        if (apo == nullptr) return E_OUTOFMEMORY;
        const HRESULT hr = apo->QueryInterface(riid, ppv);
        apo->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL) override { return S_OK; }

private:
    std::atomic<long> refs_{1};
};

}  // namespace

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid,
                                                                void** ppv) {
    if (ppv == nullptr) return E_POINTER;
    *ppv = nullptr;
    if (clsid != kMockClsid) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) MockFactory();
    if (factory == nullptr) return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

extern "C" HRESULT WINAPI DllCanUnloadNow() { return S_FALSE; }

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
