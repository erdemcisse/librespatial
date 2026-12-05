// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Media types a test host hands to LockForProcess. The real endpoint reports
// WAVE_FORMAT_EXTENSIBLE with the IEEE-float subformat (audit A30), so the default here is
// extensible; SetSubFormat switches it to a PCM subformat for the refusal checks.
#pragma once

#include <windows.h>

#include <audioenginebaseapo.h>

#include <atomic>
#include <cstring>

namespace test_support {

inline constexpr GUID kSubtypeIeeeFloat = {0x00000003, 0x0000, 0x0010,
                                           {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
inline constexpr GUID kSubtypePcm = {0x00000001, 0x0000, 0x0010,
                                     {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

class FakeMediaType final : public IAudioMediaType {
public:
    FakeMediaType(WORD channels, DWORD rate, bool extensible = true) {
        ext_.Format.wFormatTag = extensible ? WAVE_FORMAT_EXTENSIBLE : WAVE_FORMAT_IEEE_FLOAT;
        ext_.Format.nChannels = channels;
        ext_.Format.nSamplesPerSec = rate;
        ext_.Format.wBitsPerSample = 32;
        ext_.Format.nBlockAlign = static_cast<WORD>(channels * 4);
        ext_.Format.nAvgBytesPerSec = rate * ext_.Format.nBlockAlign;
        ext_.Format.cbSize = extensible ? 22 : 0;
        ext_.Samples.wValidBitsPerSample = 32;
        ext_.Samples.wReserved = 0;
        ext_.dwChannelMask = channels >= 2 ? 3u : 4u;
        ext_.SubFormat = kSubtypeIeeeFloat;
    }

    void SetSubFormat(const GUID& subformat) { ext_.SubFormat = subformat; }
    void SetChannelMask(DWORD mask) { ext_.dwChannelMask = mask; }
    // The reference count as the APO sees it. A format-support call must add exactly one reference
    // when it accepts a format and none when it refuses one, and that is only observable here.
    long Refs() const { return refs_.load(); }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (ppv == nullptr) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioMediaType)) {
            *ppv = static_cast<IAudioMediaType*>(this);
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
    STDMETHODIMP IsCompressedFormat(BOOL* compressed) override {
        if (compressed == nullptr) return E_POINTER;
        *compressed = FALSE;
        return S_OK;
    }
    STDMETHODIMP IsEqual(IAudioMediaType* other, DWORD* flags) override {
        if (other == nullptr || flags == nullptr) return E_POINTER;
        const WAVEFORMATEX* wfx = other->GetAudioFormat();
        *flags = (wfx != nullptr && wfx->nChannels == ext_.Format.nChannels &&
                  wfx->nSamplesPerSec == ext_.Format.nSamplesPerSec)
                     ? 1u
                     : 0u;
        return S_OK;
    }
    const WAVEFORMATEX* STDMETHODCALLTYPE GetAudioFormat() override { return &ext_.Format; }
    STDMETHODIMP GetUncompressedAudioFormat(UNCOMPRESSEDAUDIOFORMAT* format) override {
        if (format == nullptr) return E_POINTER;
        std::memset(format, 0, sizeof(*format));
        format->guidFormatType = kSubtypeIeeeFloat;
        format->dwSamplesPerFrame = ext_.Format.nChannels;
        format->dwBytesPerSampleContainer = 4;
        format->dwValidBitsPerSample = 32;
        format->fFramesPerSecond = static_cast<FLOAT>(ext_.Format.nSamplesPerSec);
        return S_OK;
    }

private:
    std::atomic<long> refs_{1};
    WAVEFORMATEXTENSIBLE ext_{};
};

}  // namespace test_support
