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
#include <string>

#include <mmreg.h>

#include "apo_format.h"
#include "apo_log.h"
#include "os/oshr.h"
#include "os/procedural.h"

namespace librespatial {
namespace {

constexpr UINT32 kMaxChannels = 8;
constexpr UINT32 kFramesPerBlock = 128;
constexpr auto kConfigPollInterval = std::chrono::milliseconds(500);
constexpr std::size_t kMaxConfigBytes = 64 * 1024;

// The channel mask a float format carries. Plain IEEE float has none; the extensible header
// does, and for 7.1 the mask is what tells the chain which speakers exist.
std::uint32_t ChannelMaskOf(const WAVEFORMATEX* wfx) {
    if (wfx == nullptr) return 0;
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wfx->cbSize >= 22) {
        return reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx)->dwChannelMask;
    }
    return 0;
}

// read_oshr takes UTF-8; the ProgramData root is wide.
std::string NarrowPath(const std::wstring& path) {
    if (path.empty()) return std::string();
    const int size = WideCharToMultiByte(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return std::string();
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
}

// The set the APO looks for before it falls back to the built-in one:
// %ProgramData%\LibreSpatial\hrtf\procedural-<rate>.oshr (docs/ARCHITECTURE.md section 4).
std::wstring HrtfPathFor(std::uint32_t rate) {
    const std::wstring root = detail::ProgramDataRoot();
    if (root.empty()) return std::wstring();
    return root + L"\\hrtf\\procedural-" + std::to_wstring(rate) + L".oshr";
}

// Frames at a sample rate in the engine's 100 ns units, rounded to nearest. The stage's delay
// is a frame count, so the time it reports has to follow the negotiated rate.
HNSTIME FramesToHns(std::size_t frames, std::uint32_t rate) {
    if (rate == 0) return 0;
    const unsigned long long ticks = static_cast<unsigned long long>(frames) * 10'000'000ull;
    return static_cast<HNSTIME>((ticks + rate / 2) / rate);
}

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
        session_->chain.reset();
        session_->reblocker.reset();
        session_->stage_running = false;
    }
    if (child_.apo != nullptr) child_.apo->Reset();
    return S_OK;
}

STDMETHODIMP ChainApo::GetLatency(HNSTIME* time) {
    if (time == nullptr) return E_POINTER;
    // Our own contribution is the re-blocking adapter's one block (128 frames) plus the
    // limiter's look-ahead (64): 192 frames, 4.0 ms at 48 kHz (owner decision D10). A stage
    // that fell back to identity, and a bypassed stage, contribute nothing. The child's
    // latency is added on top, but only while it is actually locked: before that the previous
    // effect is not part of the running chain.
    HNSTIME total = child_locked_ ? child_latency_.load(std::memory_order_relaxed) : 0;
    if (!bypass_requested_.load(std::memory_order_relaxed)) {
        total += stage_latency_.load(std::memory_order_relaxed);
    }
    *time = total;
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

    // Filled inside the try, logged after the swap so a failure is explained once, from this
    // non-RT path only.
    std::string stage_error;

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

        // WP13: prepare the M2 chain for the negotiated format. A refusal is not an error the
        // engine sees: the ladder falls back to the identity stage, the stream keeps flowing and
        // the reason is written once below (rungs 1 and 3 of docs/ARCHITECTURE.md section 3).
        next->sample_rate = in_wfx->nSamplesPerSec;
        next->channel_mask = ChannelMaskOf(in_wfx);
        next->capacity_frames = static_cast<std::uint32_t>(next->child_in_buffer.size() /
                                                           next->channels_in);
        next->stage_active = PrepareStage(*next, &stage_error);
        next->bypass = !next->stage_active;
    } catch (...) {
        // Allocation failure: refuse the format instead of half-configuring a session.
        return E_OUTOFMEMORY;
    }

    // Chain the displaced effect. A failure here costs the previous effect, never the stream.
    ReleaseChildChain();
    if (!LockChild(input_count, inputs, output_count, outputs)) {
        detail::LogLine(L"child chain inactive: streaming with local stage only");
    }

    if (!stage_error.empty()) {
        detail::LogLine(L"stage inactive: %hs", stage_error.c_str());
    } else {
        detail::LogLine(L"stage active: %u ch %u Hz mask 0x%x capacity %u set %hs",
                        next->channels_in, next->sample_rate, next->channel_mask,
                        next->capacity_frames, next->hrir_set.c_str());
    }

    // Read the session before the swap: on the first lock `next` ends up holding the previous
    // (null) session, so `next->anything` afterwards is a null dereference.
    const HNSTIME stage_latency =
        next->stage_active
            ? FramesToHns(next->reblocker.added_latency_frames() + next->chain.latency_frames(),
                          next->sample_rate)
            : 0;
    session_.swap(next);
    stage_latency_.store(stage_latency, std::memory_order_relaxed);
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
    // Back to the nominal value the registration advertises, as before the first lock.
    stage_latency_.store(kStageLatency, std::memory_order_relaxed);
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

    // Local stage first, the previous effect after it: bypassing our processing keeps the user's
    // own effect intact instead of silently removing it. The stage takes any block size now -
    // the re-blocker turns the engine's period into the chain's 128 frames - so the old
    // block-size condition is gone; the capacity sized at lock time is the only bound.
    if (s->stage_active) {
        const bool bypassed = bypass_requested_.load(std::memory_order_relaxed);
        if (bypassed || frames > s->capacity_frames) {
            if (s->stage_running) {
                // Leaving the stream: drop what the chain and the adapter were holding, so a
                // later resume starts from silence instead of replaying a stale block (R4).
                s->stage_running = false;
                s->chain.reset();
                s->reblocker.reset();
            }
        } else {
            s->stage_running = true;
            ApplyLocalStage(*s, dst, frames);
        }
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
    // Interleaved in, the chain's 128-frame planar blocks in the middle, interleaved out, one
    // block of fixed delay. Nothing here allocates, locks, logs or throws.
    session.reblocker.process(buffer, frames, &ChainApo::RunStageBlock, &session);
}

void ChainApo::RunStageBlock(void* context, const float* const* in, float* const* out) noexcept {
    static_cast<Rtsession*>(context)->chain.process(in, out);
}

bool ChainApo::PrepareStage(Rtsession& session, std::string* why) {
    if (why != nullptr) why->clear();
    if (session.channels_in == 0 || session.sample_rate == 0 || session.capacity_frames == 0) {
        if (why != nullptr) *why = "no format to prepare";
        return false;
    }

    // Rung 1: a missing, unreadable or wrong-rate set is not a failure, it is the built-in
    // procedural set at the stream's rate. Nothing is resampled here: the stage is prepared for
    // the rate the engine negotiated.
    os::OshrSet set;
    std::string set_error;
    bool loaded = false;
    const std::string path = NarrowPath(HrtfPathFor(session.sample_rate));
    if (path.empty()) {
        set_error = "no ProgramData path";
    } else if (os::read_oshr(path, &set, &set_error)) {
        loaded = set.sample_rate == session.sample_rate;
        if (!loaded) set_error = "file rate " + std::to_string(set.sample_rate);
    }

    os::ChainConfig cfg;
    cfg.sample_rate = session.sample_rate;
    cfg.channels = session.channels_in;
    cfg.channel_mask = session.channel_mask;
    cfg.block = os::kBlockFrames;

    if (!loaded) {
        set = os::make_procedural_set(session.sample_rate);
        session.hrir_set = "built-in (" + (set_error.empty() ? std::string("no file") : set_error) + ")";
    } else {
        session.hrir_set = "file";
    }

    std::string chain_error;
    if (!session.chain.prepare(cfg, set, &chain_error)) {
        // The chain refuses this format - 4 and 6 channels are the counts M2 does not render.
        // The stream keeps the identity stage; the reason is the one line logged above.
        if (why != nullptr) *why = chain_error.empty() ? "chain prepare failed" : chain_error;
        return false;
    }
    if (!session.reblocker.prepare(session.channels_in, session.capacity_frames)) {
        if (why != nullptr) *why = "re-blocker could not be sized";
        session.chain.set_bypass(true);
        return false;
    }
    session.chain.set_bypass(false);
    return true;
}

void ChainApo::FailOver() noexcept {
    if (session_) session_->bypass = true;
}

}  // namespace librespatial
