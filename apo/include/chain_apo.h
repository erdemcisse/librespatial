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
#include "os/convolution.h"

namespace librespatial {

// APO_BUFFER_FLAGS from the APO contracts: 0 = valid data, 1 = silent buffer.
inline constexpr UINT32 kBufferValid = 0;
inline constexpr UINT32 kBufferSilent = 1;

// The child's buffers are allocated at lock time, never in APOProcess. The engine can send a
// larger block than the lock descriptor promised (os_chain_host proves it with 480 frames after a
// 128-frame lock), so the buffers are sized for a generous maximum instead of that promise:
// 2048 frames is a 10 ms period at 96 kHz with margin, and 8 channels at 96 kHz stay under 128 KiB.
inline constexpr std::uint32_t kChildBufferFrames = 2048;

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

private:
    void FailOver() noexcept;

    // Child (displaced effect) lifecycle. Initialize creates and initialises it; LockForProcess
    // locks it with the engine's descriptors; UnlockForProcess unlocks it but keeps the object,
    // because a stream may be locked again; the destructor releases it for good.
    bool LockChild(UINT32 input_count, APO_CONNECTION_DESCRIPTOR** inputs, UINT32 output_count,
                   APO_CONNECTION_DESCRIPTOR** outputs);
    void ReleaseChildChain() noexcept;
    void ReleaseChildObject() noexcept;

    // The local processing stage. M1 is bit-exact identity; M2 puts the spatial, EQ and
    // limiter chain here. The tray bypass toggle is the only thing that gates it.
    static void ApplyLocalStage(Rtsession& session, float* buffer, UINT32 frames) noexcept;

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
    std::atomic<bool> bypass_requested_{false};
    std::atomic<unsigned long> process_blocks_{0};
    std::wstring config_path_;
    unsigned long long config_stamp_ = 0;
    std::atomic<bool> watcher_stop_{false};
    std::thread watcher_;
    std::atomic<long> refs_{1};
    bool locked_ = false;
};

}  // namespace librespatial
