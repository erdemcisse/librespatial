// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Chained audio processing object. Loaded by audiodg.exe through FxProperties.
//
// Rules this file exists to satisfy (see docs/ARCHITECTURE.md §3):
//   * allocation and file IO happen only in Initialize and LockForProcess (plus the config watcher)
//   * APOProcess is real-time safe and never throws, and never logs
//   * the displaced effect is created in Initialize, while the engine's init block is alive,
//     and still runs after our own stage
//   * any failure degrades to bit-exact pass-through, never to silence
//
// The interfaces are implemented directly instead of through CBaseAudioProcessingObject:
// the SDK base class drags in ATL, and an APO is allowed to implement the interfaces itself.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <audioenginebaseapo.h>

#include "child_chain.h"
#include "os/biquad.h"
#include "os/chain.h"
#include "os/convolution.h"
#include "reblock.h"

namespace librespatial {

// APO_BUFFER_FLAGS from the APO contracts: 0 = valid data, 1 = silent buffer.
inline constexpr UINT32 kBufferValid = 0;
inline constexpr UINT32 kBufferSilent = 1;

// The child's buffers are allocated at lock time, never in APOProcess. The engine can send a
// larger block than the lock descriptor promised (os_chain_host proves it with 480 frames after a
// 128-frame lock), so the buffers are sized for a generous maximum instead of that promise:
// 2048 frames is a 10 ms period at 96 kHz with margin, and 8 channels at 96 kHz stay under 128 KiB.
inline constexpr std::uint32_t kChildBufferFrames = 2048;

// What our own stage adds once the M2 chain is engaged: one re-blocking block (128 frames)
// plus the limiter's look-ahead (64). 192 frames at 48 kHz is 4.0 ms, which is 40000 in the
// engine's 100 ns units (owner decision D10). A bypassed stage adds nothing.
inline constexpr HNSTIME kStageLatency = 40000;

enum class Slot : std::uint32_t { Lfx = 0, Gfx = 1, Sfx = 2, Mfx = 3, Efx = 4 };

// Everything the RT thread touches, sized once in LockForProcess.
struct Rtsession {
    os::ConvolverMatrix convolver;
    os::BiquadCascade eq;
    std::vector<os::f32> planar_in[8];
    std::vector<os::f32> planar_out[8];
    os::f32* in_ptr[8] = {};
    os::f32* out_ptr[8] = {};
    // The child never sees the engine's buffer (review A15). A child that does not work in place
    // gets separate input and output blocks; an in-place child uses the input block for both.
    std::vector<os::f32> child_in_buffer;
    std::vector<os::f32> child_out_buffer;
    std::uint32_t channels_in = 0;
    std::uint32_t channels_out = 0;
    std::uint32_t frames_per_block = 0;
    // WP13: the M2 chain and the re-blocker that turns the engine's period into its
    // 128-frame block. Sized in LockForProcess (the only place that may allocate), used in
    // APOProcess, never re-sized there.
    os::ProcessingChain chain;
    Reblocker reblocker;
    std::uint32_t sample_rate = 0;
    std::uint32_t channel_mask = 0;
    std::uint32_t capacity_frames = 0;  // the largest engine block this session was sized for
    bool stage_active = false;          // the failure ladder's verdict for this lock
    bool stage_running = false;         // the chain was run on the previous block
    std::string hrir_set;               // lock-time only: "file" or "built-in (<why>)", logged
    bool spatial_enabled = false;
    bool eq_enabled = false;
    bool bypass = true;
};

// The uuid attribute is what makes __uuidof(ChainApo) legal in GetRegistrationProperties and
// keeps one CLSID definition for the DLL, the installer script and the docs.
class __declspec(uuid("7f3c1a52-9b21-4a11-8e5e-2c44911d6ae0")) ChainApo final
    : public IAudioProcessingObject,
      public IAudioProcessingObjectConfiguration,
      public IAudioProcessingObjectRT,
      public IAudioSystemEffects2 {
public:
    ChainApo();
    ~ChainApo() noexcept;

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IAudioProcessingObject
    STDMETHODIMP Reset() override;
    STDMETHODIMP GetLatency(HNSTIME* time) override;
    STDMETHODIMP GetRegistrationProperties(APO_REG_PROPERTIES** props) override;
    STDMETHODIMP Initialize(UINT32 data_size, BYTE* data) override;
    STDMETHODIMP IsInputFormatSupported(IAudioMediaType* opposite, IAudioMediaType* requested,
                                        IAudioMediaType** supported) override;
    STDMETHODIMP IsOutputFormatSupported(IAudioMediaType* opposite, IAudioMediaType* requested,
                                         IAudioMediaType** supported) override;
    STDMETHODIMP GetInputChannelCount(UINT32* count) override;

    // IAudioProcessingObjectConfiguration
    STDMETHODIMP LockForProcess(UINT32 input_count, APO_CONNECTION_DESCRIPTOR** inputs,
                                UINT32 output_count, APO_CONNECTION_DESCRIPTOR** outputs) override;
    STDMETHODIMP UnlockForProcess() override;

    // IAudioProcessingObjectRT
    void STDMETHODCALLTYPE APOProcess(UINT32 input_count, APO_CONNECTION_PROPERTY** inputs,
                                      UINT32 output_count, APO_CONNECTION_PROPERTY** outputs) override;
    UINT32 STDMETHODCALLTYPE CalcInputFrames(UINT32 output_frame_count) override;
    UINT32 STDMETHODCALLTYPE CalcOutputFrames(UINT32 input_frame_count) override;

    // IAudioSystemEffects2: the marker the engine may request from an endpoint-slot APO is
    // IAudioSystemEffects (an empty interface); its 8.1 extension adds the effect list the
    // Windows 11 effects UI reads. This APO ships no effect packages, so the list is empty.
    STDMETHODIMP GetEffectsList(LPGUID* effects, UINT* count, HANDLE event) override;

    // How many ChainApo objects this module still holds. DllCanUnloadNow answers from it, so a
    // released APO cannot be kept alive by the factory object alone.
    static long LiveInstances();

    // Aggregation, both halves of the COM contract. audiodg passes an outer IUnknown and expects
    // this object to be a proper inner: while `outer_` is set, every AddRef/Release on the
    // interfaces below goes to the outer, and QueryInterface(IUnknown) hands the outer back.
    // The nested class is the separate, non-delegating IUnknown the outer holds: it never
    // forwards, it counts this instance alone, and it is the only pointer CreateInstance may
    // return when riid is IID_IUnknown. One shared count breaks this: the outer frees itself
    // while the engine still holds interfaces of ours, and the next call reads freed memory.
    class NonDelegatingUnknown final : public IUnknown {
    public:
        explicit NonDelegatingUnknown(ChainApo* owner) noexcept : owner_(owner) {}
        STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
        STDMETHODIMP_(ULONG) AddRef() override;
        STDMETHODIMP_(ULONG) Release() override;

    private:
        ChainApo* owner_;
    };

    // The two calls DllGetClassObject's CreateInstance makes on a fresh object.
    void SetOuter(IUnknown* outer) noexcept { outer_ = outer; }
    IUnknown* NonDelegating() noexcept { return &non_delegating_; }

#ifdef LIBRESPATIAL_TEST_HOOKS
    // Test DLL only (osapo_test). The shipped DLL is built without the macro, so no
    // environment variable and no export can reach the RT path in a real install (R46).
    void TestSetBypass(bool bypass) noexcept {
        bypass_requested_.store(bypass, std::memory_order_relaxed);
    }
#endif

private:
    // The count the trace lines print: this object's own, plus which object it belongs to. When
    // aggregated the interface count lives on the outer, so the lines say so instead of printing
    // a number that no longer means anything.
    long Refs() const;

    void FailOver() noexcept;

    // Child (displaced effect) lifecycle. Initialize creates and initialises it; LockForProcess
    // locks it with the engine's descriptors; UnlockForProcess unlocks it but keeps the object,
    // because a stream may be locked again; the destructor releases it for good.
    bool LockChild(UINT32 input_count, APO_CONNECTION_DESCRIPTOR** inputs, UINT32 output_count,
                   APO_CONNECTION_DESCRIPTOR** outputs);
    void ReleaseChildChain() noexcept;
    void ReleaseChildObject() noexcept;

    // The local processing stage: the M2 chain behind the fixed-latency re-blocker, or the
    // identity stage when the ladder fell back. The tray bypass toggle is the only thing that
    // gates it.
    static void ApplyLocalStage(Rtsession& session, float* buffer, UINT32 frames) noexcept;
    // One 128-frame block of the chain, as the re-blocker calls it.
    static void RunStageBlock(void* context, const float* const* in, float* const* out) noexcept;
    // LockForProcess only: loads the set (or the built-in one) and prepares chain +
    // re-blocker for the negotiated format. On false, why names the cause for the one line
    // that is logged; the caller keeps the identity stage.
    bool PrepareStage(Rtsession& session, std::string* why);

    // Config watcher: gives the tray a bypass toggle without touching the RT path.
    void StartWatcher();
    void StopWatcher();
    void PollConfig();

    std::unique_ptr<Rtsession> session_;  // owned by the RT path once locked
    ChildPaths child_paths_;              // resolved in Initialize
    ChildApo child_;                      // the displaced effect, created in Initialize
    IAudioProcessingObjectRT* child_rt_ = nullptr;
    bool child_locked_ = false;
    bool child_inplace_ = false;  // from the child's registration properties, read in LockChild
    std::vector<BYTE> init_block_;        // the caller's init block, replayed to the child
    std::atomic<HNSTIME> child_latency_{0};
    // What our stage adds while it is engaged and not bypassed; kStageLatency before the first
    // lock (the nominal value the registration advertises), 0 after a fallback or a bypass.
    std::atomic<HNSTIME> stage_latency_{kStageLatency};
    std::atomic<bool> bypass_requested_{false};
    std::atomic<unsigned long> process_blocks_{0};
    // Frames conversions, counted for the same reason as the blocks: the RT thread never logs,
    // and UnlockForProcess reports both so a live check sees the whole call pattern.
    std::atomic<unsigned long> calc_in_calls_{0};
    std::atomic<unsigned long> calc_out_calls_{0};
    std::wstring config_path_;
    unsigned long long config_stamp_ = 0;
    std::atomic<bool> watcher_stop_{false};
    std::thread watcher_;
    // refs_ counts this instance alone: its own references while standalone, and the outer's
    // control reference on the non-delegating IUnknown while aggregated. It is never touched by
    // an interface AddRef/Release once outer_ is set - those go to the outer.
    std::atomic<long> refs_{1};
    IUnknown* outer_ = nullptr;  // the engine's object, borrowed: it owns its own reference
    NonDelegatingUnknown non_delegating_{this};
    bool locked_ = false;
};

}  // namespace librespatial
