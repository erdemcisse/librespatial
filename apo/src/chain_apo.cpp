// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// M1 implementation against the audioenginebaseapo.h contracts shipped in the Windows SDK
// (10.0.26100.0). M1 delivers the shape of the real processor and a bit-exact bypass path;
// the HRIR loading below is the single place that still needs the .oshr runtime.
//
// M1.5 adds the chain: the effect the installer displaced is created through the same
// AudioEngine registration while the engine's init block is valid, initialised with that same
// block, locked with the engine's connection descriptors and run after this APO's own stage.
// Everything here is written so a missing or failing child costs the previous effect, never
// the stream.

#include "chain_apo.h"

#include <algorithm>
#include <chrono>
#include <cstring>

#include <mmreg.h>

#include "apo_format.h"
#include "apo_log.h"

namespace librespatial {
namespace {

constexpr UINT32 kMaxChannels = 8;
constexpr UINT32 kFramesPerBlock = 128;
constexpr HNSTIME kLimiterLatency = 13333;  // 64 frames @ 48 kHz in 100 ns units
constexpr auto kConfigPollInterval = std::chrono::milliseconds(500);
constexpr std::size_t kMaxConfigBytes = 64 * 1024;

std::wstring GuidText(REFIID riid) {
    wchar_t text[64] = {};
    StringFromGUID2(riid, text, static_cast<int>(sizeof(text) / sizeof(text[0])));
    return text;
}

// Names the interfaces the engine actually asks for, so the log of a live run says which one
// the chain stops at instead of a bare GUID.
const wchar_t* InterfaceName(REFIID riid) {
    if (riid == __uuidof(IUnknown)) return L"IUnknown";
    if (riid == __uuidof(IAudioProcessingObject)) return L"IAudioProcessingObject";
    if (riid == __uuidof(IAudioProcessingObjectConfiguration)) {
        return L"IAudioProcessingObjectConfiguration";
    }
    if (riid == __uuidof(IAudioProcessingObjectRT)) return L"IAudioProcessingObjectRT";
    if (riid == __uuidof(IAudioSystemEffects2)) return L"IAudioSystemEffects2";
    if (riid == __uuidof(IAudioSystemEffects)) return L"IAudioSystemEffects";
    return nullptr;
}

bool FloatFormatOf(IAudioMediaType* type, const WAVEFORMATEX** wfx) {
    if (type == nullptr || wfx == nullptr) return false;
    const WAVEFORMATEX* format = type->GetAudioFormat();
    if (format == nullptr) return false;
    *wfx = format;
    return IsFloat32Pcm(format);
}

bool RateSupported(UINT32 rate) {
    return rate == 44100 || rate == 48000 || rate == 96000 || rate == 192000;
}

std::wstring ConfigPath() {
    // Same lookup as the log: audiodg may not inherit %ProgramData%, and an empty path here
    // silently disables the tray's bypass switch. The contract path is
    // %ProgramData%\LibreSpatial\config\config.json (docs/PLATFORM.md §5.1).
    const std::wstring root = detail::ProgramDataRoot();
    if (root.empty()) return {};
    return root + L"\\config\\config.json";
}

// Reads the single boolean the tray toggles. A full JSON parser would be more code than the
// one key this needs, and a malformed file simply keeps the previous state.
bool ParseBypassFlag(const std::string& text, bool* value) {
    // The parser lives in the pure text layer so the unit table can cover it without a device.
    return ParseBypassFlagText(text, value);
}

// Opens the config with full sharing so the tray can replace it while this process reads it
// (docs/PLATFORM.md §5.1). std::ifstream does not request delete sharing, which is why the
// contract asks for CreateFileW here.
bool ReadConfigText(const std::wstring& path, std::string* text) {
    const HANDLE file =
        CreateFileW(path.c_str(), GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    text->clear();
    char buffer[1024];
    DWORD read = 0;
    bool ok = true;
    while (text->size() < kMaxConfigBytes && ReadFile(file, buffer, sizeof(buffer), &read, nullptr)) {
        if (read == 0) break;
        text->append(buffer, read);
    }
    if (GetLastError() != ERROR_SUCCESS && text->empty()) ok = false;
    CloseHandle(file);
    return ok;
}

}  // namespace

ChainApo::ChainApo() : config_path_(ConfigPath()) {
    detail::LogLine(L"ChainApo constructed config=%s",
                    config_path_.empty() ? L"(unresolved)" : config_path_.c_str());
}

ChainApo::~ChainApo() noexcept {
    StopWatcher();
    ReleaseChildObject();
    detail::LogLine(L"ChainApo destroyed");
}

STDMETHODIMP_(ULONG) ChainApo::AddRef() {
    const ULONG now = static_cast<ULONG>(++refs_);
    detail::LogLine(L"AddRef refs=%lu", now);
    return now;
}

STDMETHODIMP_(ULONG) ChainApo::Release() {
    const long now = --refs_;
    detail::LogLine(L"Release refs=%ld", now);
    if (now == 0) delete this;
    return static_cast<ULONG>(now);
}

STDMETHODIMP ChainApo::QueryInterface(REFIID riid, void** ppv) {
    if (ppv == nullptr) {
        detail::LogLine(L"QueryInterface %s -> E_POINTER", GuidText(riid).c_str());
        return E_POINTER;
    }
    *ppv = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioProcessingObject)) {
        *ppv = static_cast<IAudioProcessingObject*>(this);
    } else if (riid == __uuidof(IAudioProcessingObjectConfiguration)) {
        *ppv = static_cast<IAudioProcessingObjectConfiguration*>(this);
    } else if (riid == __uuidof(IAudioProcessingObjectRT)) {
        *ppv = static_cast<IAudioProcessingObjectRT*>(this);
    } else if (riid == __uuidof(IAudioSystemEffects2)) {
        *ppv = static_cast<IAudioSystemEffects2*>(this);
    } else if (riid == __uuidof(IAudioSystemEffects)) {
        *ppv = static_cast<IAudioSystemEffects*>(this);
    } else {
        detail::LogLine(L"QueryInterface %s -> E_NOINTERFACE", GuidText(riid).c_str());
        return E_NOINTERFACE;
    }
    AddRef();
    const wchar_t* name = InterfaceName(riid);
    detail::LogLine(L"QueryInterface %s -> ok", name != nullptr ? name : GuidText(riid).c_str());
    return S_OK;
}

STDMETHODIMP ChainApo::GetEffectsList(LPGUID* effects, UINT* count, HANDLE event) {
    (void)event;
    if (effects != nullptr) *effects = nullptr;
    if (count != nullptr) *count = 0;
    return S_OK;
}

STDMETHODIMP ChainApo::Reset() {
    if (session_) {
        session_->convolver.reset();
        session_->eq.reset();
    }
    if (child_.apo != nullptr) child_.apo->Reset();
    return S_OK;
}

STDMETHODIMP ChainApo::GetLatency(HNSTIME* time) {
    if (time == nullptr) return E_POINTER;
    // Our own contribution is the limiter look-ahead only: overlap-save convolution inside the
    // block adds no latency, and harness/null_harness.cpp verifies that claim (latency index
    // 165 with ON_LATENCY_INDEX 0). The child's latency is added on top, but only while it is
    // actually locked: before that the previous effect is not part of the running chain.
    *time = kLimiterLatency + (child_locked_ ? child_latency_.load(std::memory_order_relaxed) : 0);
    return S_OK;
}

STDMETHODIMP ChainApo::GetRegistrationProperties(APO_REG_PROPERTIES** props) {
    if (props == nullptr) return E_POINTER;
    auto* p = static_cast<APO_REG_PROPERTIES*>(CoTaskMemAlloc(sizeof(APO_REG_PROPERTIES)));
    if (p == nullptr) return E_OUTOFMEMORY;
    std::memset(p, 0, sizeof(*p));
    p->clsid = __uuidof(ChainApo);
    // No APO_FLAG_INPLACE: APOProcess handles distinct input and output buffers itself
    // (memmove before the stage), and advertising in-place without that guarantee made the
    // registration contradict the code (audit A15/A16).
    p->Flags = static_cast<APO_FLAG>(APO_FLAG_DEFAULT);
    wcscpy_s(p->szFriendlyName, L"LibreSpatial spatial and correction APO");
    wcscpy_s(p->szCopyrightInfo, L"Apache-2.0, LibreSpatial contributors");
    p->u32MajorVersion = 0;
    p->u32MinorVersion = 1;
    p->u32MinInputConnections = 1;
    p->u32MaxInputConnections = 1;
    p->u32MinOutputConnections = 1;
    p->u32MaxOutputConnections = 1;
    p->u32MaxInstances = 0xFFFFFFFF;
    p->u32NumAPOInterfaces = 1;
    p->iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
    *props = p;
    return S_OK;
}

STDMETHODIMP ChainApo::Initialize(UINT32 data_size, BYTE* data) {
    // First line on purpose: when audiodg rejects a chain the only trace left is whether the
    // object was ever initialised, and a silent failure here looks identical to a DLL never loaded.
    detail::LogLine(L"Initialize size=%u data=%s", data_size, data != nullptr ? L"yes" : L"no");

    init_block_.clear();
    if (data != nullptr && data_size > 0) {
        try {
            init_block_.assign(data, data + data_size);
        } catch (...) {
            init_block_.clear();
        }
    }

    // The child is created and initialised here, not at LockForProcess: this is the only moment
    // the engine's init block and its property stores are guaranteed to be alive (audit A12).
    // A failure logs once and leaves this APO in local-stage-only mode.
    ReleaseChildObject();
    child_paths_ = ChildPaths{};
    if (!ResolveChildPaths(data, data_size, &child_paths_)) {
        detail::LogLine(L"child resolve none: streaming with local stage only");
        return S_OK;
    }
    detail::LogLine(L"child resolve ok clsid=%s via=%s endpoint=%s dll=%s",
                    child_paths_.clsid.c_str(), child_paths_.via.c_str(),
                    child_paths_.endpoint_guid.c_str(), child_paths_.dll_path.c_str());
    if (init_block_.empty()) {
        // Without the engine's init block the child cannot be initialised the way the engine
        // would have initialised it, so chaining would be guesswork. Skip it.
        detail::LogLine(L"child skip: no init block captured");
        return S_OK;
    }
    if (!CreateChildApo(child_paths_, static_cast<UINT32>(init_block_.size()), init_block_.data(),
                        &child_)) {
        detail::LogLine(L"child create failed: streaming with local stage only");
        return S_OK;
    }
    detail::LogLine(L"child ready clsid=%s latency=%lld", child_paths_.clsid.c_str(),
                    static_cast<long long>(child_.latency));
    return S_OK;
}

STDMETHODIMP ChainApo::IsInputFormatSupported(IAudioMediaType* opposite, IAudioMediaType* requested,
                                              IAudioMediaType** supported) {
    // A null closest-match out-parameter is the documented answer for "the requested format is
    // supported as-is", so it is always written, never left stale (audit A27/A28).
    if (supported != nullptr) *supported = nullptr;
    const WAVEFORMATEX* wfx = nullptr;
    if (!FloatFormatOf(requested, &wfx)) return APOERR_FORMAT_NOT_SUPPORTED;
    if (wfx->nChannels == 0 || wfx->nChannels > kMaxChannels) return APOERR_FORMAT_NOT_SUPPORTED;
    if (!RateSupported(wfx->nSamplesPerSec)) return APOERR_FORMAT_NOT_SUPPORTED;
    if (opposite != nullptr) {
        const WAVEFORMATEX* other = nullptr;
        if (!FloatFormatOf(opposite, &other)) return APOERR_FORMAT_NOT_SUPPORTED;
        // The rendered stage writes into the negotiated layout and the child receives the same
        // buffers, so a channel-count change has to be refused during negotiation, not only
        // after LockForProcess: saying yes here and no there is what dropped the stream.
        if (other->nChannels != wfx->nChannels) return APOERR_FORMAT_NOT_SUPPORTED;
    }
    return S_OK;
}

STDMETHODIMP ChainApo::IsOutputFormatSupported(IAudioMediaType* opposite, IAudioMediaType* requested,
                                               IAudioMediaType** supported) {
    // Output format always equals the input format.
    return IsInputFormatSupported(opposite, requested, supported);
}

STDMETHODIMP ChainApo::GetInputChannelCount(UINT32* count) {
    if (count == nullptr) return E_POINTER;
    *count = session_ ? session_->channels_in : 0;
    return S_OK;
}

bool ChainApo::LockChild(UINT32 input_count, APO_CONNECTION_DESCRIPTOR** inputs,
                         UINT32 output_count, APO_CONNECTION_DESCRIPTOR** outputs) {
    if (child_.apo == nullptr || child_.config == nullptr) return false;

    // What the child says about in-place work decides how APOProcess hands it buffers (review
    // A15). Treat a failed query as "cannot work in place": separate buffers are always safe.
    child_inplace_ = false;
    APO_REG_PROPERTIES* props = nullptr;
    if (SUCCEEDED(child_.apo->GetRegistrationProperties(&props)) && props != nullptr) {
        child_inplace_ = (props->Flags & APO_FLAG_INPLACE) != 0;
        CoTaskMemFree(props);
    }

    // Ask the displaced effect whether it accepts these exact media types before locking it.
    // Locking with formats it would have refused fails after our session is committed, and the
    // engine then loses the previous effect as well as ours (audit A14).
    IAudioMediaType* closest = nullptr;
    const HRESULT accepts_input =
        child_.apo->IsInputFormatSupported(nullptr, inputs[0]->pFormat, &closest);
    if (closest != nullptr) {
        closest->Release();
        closest = nullptr;
    }
    const HRESULT accepts_output =
        child_.apo->IsOutputFormatSupported(nullptr, outputs[0]->pFormat, &closest);
    if (closest != nullptr) {
        closest->Release();
        closest = nullptr;
    }
    if (FAILED(accepts_input) || FAILED(accepts_output)) {
        detail::LogLine(L"child format refused clsid=%s in=0x%08lX out=0x%08lX",
                        child_paths_.clsid.c_str(), static_cast<unsigned long>(accepts_input),
                        static_cast<unsigned long>(accepts_output));
        return false;
    }

    const HRESULT locked = child_.config->LockForProcess(input_count, inputs, output_count, outputs);
    if (FAILED(locked)) {
        detail::LogLine(L"child lock fail clsid=%s hr=0x%08lX", child_paths_.clsid.c_str(),
                        static_cast<unsigned long>(locked));
        return false;
    }

    IAudioProcessingObjectRT* rt = nullptr;
    if (FAILED(child_.apo->QueryInterface(__uuidof(IAudioProcessingObjectRT),
                                          reinterpret_cast<void**>(&rt))) ||
        rt == nullptr) {
        detail::LogLine(L"child has no RT interface clsid=%s", child_paths_.clsid.c_str());
        child_.config->UnlockForProcess();
        return false;
    }

    child_rt_ = rt;
    child_locked_ = true;
    child_latency_.store(child_.latency, std::memory_order_relaxed);
    detail::LogLine(L"child lock ok clsid=%s latency=%lld", child_paths_.clsid.c_str(),
                    static_cast<long long>(child_.latency));
    return true;
}

void ChainApo::ReleaseChildChain() noexcept {
    if (child_locked_ && child_.config != nullptr) child_.config->UnlockForProcess();
    child_locked_ = false;
    child_latency_.store(0, std::memory_order_relaxed);
    if (child_rt_ != nullptr) {
        child_rt_->Release();
        child_rt_ = nullptr;
    }
}

void ChainApo::ReleaseChildObject() noexcept {
    ReleaseChildChain();
    ReleaseChildApo(&child_);
}

STDMETHODIMP ChainApo::LockForProcess(UINT32 input_count, APO_CONNECTION_DESCRIPTOR** inputs,
                                      UINT32 output_count, APO_CONNECTION_DESCRIPTOR** outputs) {
    detail::LogLine(L"LockForProcess in=%u out=%u", input_count, output_count);
    if (input_count != 1 || output_count != 1 || inputs == nullptr || outputs == nullptr) {
        return APOERR_INVALID_CONNECTION_FORMAT;
    }
    const WAVEFORMATEX* in_wfx = nullptr;
    const WAVEFORMATEX* out_wfx = nullptr;
    if (!FloatFormatOf(inputs[0]->pFormat, &in_wfx) || !FloatFormatOf(outputs[0]->pFormat, &out_wfx)) {
        detail::LogLine(L"LockForProcess refused: media type is not 32-bit float PCM");
        return APOERR_FORMAT_NOT_SUPPORTED;
    }
    if (in_wfx->nChannels != out_wfx->nChannels || in_wfx->nSamplesPerSec != out_wfx->nSamplesPerSec) {
        detail::LogLine(L"LockForProcess refused: channel or rate change %u/%u -> %u/%u",
                        in_wfx->nChannels, in_wfx->nSamplesPerSec, out_wfx->nChannels,
                        out_wfx->nSamplesPerSec);
        return APOERR_FORMAT_NOT_SUPPORTED;
    }
    if (in_wfx->nChannels == 0 || in_wfx->nChannels > kMaxChannels) return APOERR_FORMAT_NOT_SUPPORTED;

    // Only place allowed to allocate. The new session is built first and swapped in at the
    // end, so a failure leaves the previous (bypassed) session intact.
    auto next = std::make_unique<Rtsession>();
    next->channels_in = in_wfx->nChannels;
    next->channels_out = out_wfx->nChannels;
    next->frames_per_block = kFramesPerBlock;
    next->spatial_enabled = false;
    next->eq_enabled = false;
    next->bypass = true;

    try {
        for (UINT32 ch = 0; ch < next->channels_out; ++ch) {
            next->planar_in[ch].assign(kFramesPerBlock, 0.0f);
            next->planar_out[ch].assign(kFramesPerBlock, 0.0f);
            next->in_ptr[ch] = next->planar_in[ch].data();
            next->out_ptr[ch] = next->planar_out[ch].data();
        }
        // The child never sees the engine's buffer: a child that does not work in place would
        // read and write the same block (review A15). Both buffers are sized up front so
        // APOProcess never allocates, and the lock descriptor is not treated as a bound: the
        // engine can send a larger period than it promised at lock time.
        UINT32 lock_frames = inputs[0]->u32MaxFrameCount;
        if (outputs[0]->u32MaxFrameCount > lock_frames) {
            lock_frames = outputs[0]->u32MaxFrameCount;
        }
        std::size_t child_frames = lock_frames;
        if (child_frames < kFramesPerBlock) child_frames = kFramesPerBlock;
        if (child_frames < kChildBufferFrames) child_frames = kChildBufferFrames;
        next->child_in_buffer.assign(child_frames * next->channels_in, 0.0f);
        next->child_out_buffer.assign(child_frames * next->channels_in, 0.0f);

        // M1 keeps the processor bypassed until the .oshr runtime lands in M2. prepare() is
        // called with a zero IR to prove the sizing path works on this machine's formats.
        const std::uint32_t in_ch = next->channels_in;
        const std::uint32_t out_ch = (in_ch >= 2) ? 2u : 1u;
        if (!next->convolver.prepare(out_ch, out_ch, 1, nullptr, kFramesPerBlock)) {
            next->bypass = true;
        }
    } catch (...) {
        // Allocation failure: refuse the format instead of half-configuring a session.
        return E_OUTOFMEMORY;
    }

    // Chain the displaced effect. A failure here costs the previous effect, never the stream.
    ReleaseChildChain();
    if (!LockChild(input_count, inputs, output_count, outputs)) {
        detail::LogLine(L"child chain inactive: streaming with local stage only");
    }

    session_.swap(next);
    locked_ = true;
    StartWatcher();
    return S_OK;
}

STDMETHODIMP ChainApo::UnlockForProcess() {
    detail::LogLine(L"UnlockForProcess blocks=%lu",
                    process_blocks_.load(std::memory_order_relaxed));
    locked_ = false;
    StopWatcher();
    ReleaseChildChain();
    session_.reset();
    return S_OK;
}

void STDMETHODCALLTYPE ChainApo::APOProcess(UINT32 input_count, APO_CONNECTION_PROPERTY** inputs,
                                            UINT32 output_count, APO_CONNECTION_PROPERTY** outputs) {
    if (input_count != 1 || output_count != 1 || inputs == nullptr || outputs == nullptr) return;
    APO_CONNECTION_PROPERTY* in = inputs[0];
    APO_CONNECTION_PROPERTY* out = outputs[0];
    if (in == nullptr || out == nullptr || in->pBuffer == 0 || out->pBuffer == 0) return;

    const UINT32 frames = in->u32ValidFrameCount;
    const auto* src = reinterpret_cast<const float*>(in->pBuffer);
    auto* dst = reinterpret_cast<float*>(out->pBuffer);

    Rtsession* s = session_.get();
    if (s == nullptr) {
        // No engine session yet: the samples are undefined and the buffer says so. The frame
        // count still has to describe the buffer, or audiodg reads the pass as producing nothing
        // (review A24).
        out->u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(kBufferSilent);
        out->u32ValidFrameCount = frames;
        return;
    }

    // Counted, not logged: the RT thread never touches the log file. UnlockForProcess reports
    // the count so a live check can tell "the chain ran" from "the chain was only locked".
    process_blocks_.fetch_add(1, std::memory_order_relaxed);

    const std::size_t samples = static_cast<std::size_t>(frames) * s->channels_in;

    // The child runs on the output buffer, so move the input there first when audiodg handed
    // us distinct buffers.
    if (dst != src) std::memmove(dst, src, samples * sizeof(float));

    // Local stage first, the previous effect after it: bypassing our processing keeps the user's own
    // effect intact instead of silently removing it. A block larger than the local stage was
    // sized for passes through it bit-exact, but the child still runs: the engine's normal
    // 10 ms period is larger than kFramesPerBlock, so skipping the child there would drop the
    // displaced effect on every real block.
    if (frames <= s->frames_per_block && !bypass_requested_.load(std::memory_order_relaxed)) {
        ApplyLocalStage(*s, dst, frames);
    }

    if (child_rt_ != nullptr && child_locked_ && samples <= s->child_in_buffer.size() &&
        samples <= s->child_out_buffer.size()) {
        // Our own stage stays ahead of the child. M2 replaces the identity stage with
        // layout detect -> upmix -> HRIR matrix -> EQ -> limiter; the child still runs after it
        // so the previous effect keeps working exactly as the engine would have run it.
        //
        // The child gets a buffer of its own, never the engine's: a child that does not work in
        // place would read and write the same block (review A15). A child that does work in
        // place gets one block for both sides, as the engine would have given it.
        std::memcpy(s->child_in_buffer.data(), dst, samples * sizeof(float));
        float* const child_result =
            child_inplace_ ? s->child_in_buffer.data() : s->child_out_buffer.data();
        APO_CONNECTION_PROPERTY child_in{};
        child_in.pBuffer = reinterpret_cast<UINT_PTR>(s->child_in_buffer.data());
        child_in.u32ValidFrameCount = frames;
        // The child is handed the input buffer, so it is told what that buffer holds. Reading
        // out->u32BufferFlags here reported the previous block's silence as this block's content
        // (review A17).
        child_in.u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(in->u32BufferFlags);
        child_in.u32Signature = in->u32Signature;
        APO_CONNECTION_PROPERTY child_out = child_in;
        child_out.pBuffer = reinterpret_cast<UINT_PTR>(child_result);
        APO_CONNECTION_PROPERTY* child_inputs[1] = {&child_in};
        APO_CONNECTION_PROPERTY* child_outputs[1] = {&child_out};
        child_rt_->APOProcess(1, child_inputs, 1, child_outputs);
        std::memcpy(dst, child_result, samples * sizeof(float));
        out->u32BufferFlags = child_out.u32BufferFlags;
        out->u32ValidFrameCount = child_out.u32ValidFrameCount;
        return;
    }

    // No child to run: the local stage already wrote the buffer, so the output keeps the input's
    // flag and frame count (review A24; the count used to be left untouched here too).
    out->u32BufferFlags = static_cast<APO_BUFFER_FLAGS>(in->u32BufferFlags);
    out->u32ValidFrameCount = frames;
}

UINT32 STDMETHODCALLTYPE ChainApo::CalcInputFrames(UINT32 output_frame_count) {
    // Frame counts are preserved: no resampling and no channel-count change in this APO.
    return output_frame_count;
}

UINT32 STDMETHODCALLTYPE ChainApo::CalcOutputFrames(UINT32 input_frame_count) {
    return input_frame_count;
}

void ChainApo::StartWatcher() {
    if (config_path_.empty() || watcher_.joinable()) return;
    watcher_stop_.store(false);
    watcher_ = std::thread([this]() {
        while (!watcher_stop_.load(std::memory_order_relaxed)) {
            PollConfig();
            std::this_thread::sleep_for(kConfigPollInterval);
        }
    });
}

void ChainApo::StopWatcher() {
    watcher_stop_.store(true);
    if (watcher_.joinable()) {
        try {
            watcher_.join();
        } catch (...) {
            // A join failure must not escape a COM release path.
        }
    }
}

void ChainApo::PollConfig() {
    if (config_path_.empty()) return;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(config_path_.c_str(), GetFileExInfoStandard, &info)) return;
    const unsigned long long stamp =
        (static_cast<unsigned long long>(info.ftLastWriteTime.dwHighDateTime) << 32) |
        info.ftLastWriteTime.dwLowDateTime;
    if (stamp == config_stamp_) return;

    // The stamp is recorded only after a successful read and parse: a file caught mid-replace
    // is retried on the next poll instead of being remembered as unreadable (audit A3's
    // sibling defect in the config path).
    std::string text;
    if (!ReadConfigText(config_path_, &text)) return;
    bool bypass = false;
    if (!ParseBypassFlag(text, &bypass)) return;
    config_stamp_ = stamp;
    if (bypass != bypass_requested_.load(std::memory_order_relaxed)) {
        bypass_requested_.store(bypass, std::memory_order_relaxed);
        detail::LogLine(L"config bypass=%s", bypass ? L"true" : L"false");
    }
}

void ChainApo::ApplyLocalStage(Rtsession& session, float* buffer, UINT32 frames) noexcept {
    // M2 lands here: deinterleave into session.planar_in, layout detection, upmix, the HRIR
    // matrix, EQ and the limiter, then interleave back into buffer. Until then the stage is
    // identity, which is why the bypass toggle is audibly neutral in M1 but already wired.
    (void)session;
    (void)buffer;
    (void)frames;
}

void ChainApo::FailOver() noexcept {
    if (session_) session_->bypass = true;
}

}  // namespace librespatial
