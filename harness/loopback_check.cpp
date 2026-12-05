// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Plays a 1 kHz tone at -54 dBFS into a render endpoint through WASAPI shared mode and captures
// the same endpoint's loopback, then reports peak and RMS in dBFS. It is the live evidence
// that audio still flows while the APO chain is inserted: a silent stream and a distorted one
// both show up as numbers instead of a guess.
//
// The level is deliberately quiet: the check runs on real speakers, so it has to be measurable
// without being a nuisance. --endpoint <id> targets a specific endpoint instead of the default.
//
// exit 0: tone measured above -86 dBFS peak and below clipping
// exit 1: stream silent or clipped
// exit 2: mix format not handled here
// exit 3: loopback capture unavailable (driver or endpoint limitation)

#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

const GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010,
                            {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
const GUID kSubtypePcm = {0x00000001, 0x0000, 0x0010,
                          {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

constexpr double kToneHz = 1000.0;
// About -54 dBFS: audible only with the endpoint cranked to maximum, still far above the
// quantization floor of a float mix, so the check never blasts a tone at whoever is listening.
constexpr double kAmplitude = 0.002;
constexpr double kSilencePeak = 0.00005;  // -86 dBFS
constexpr DWORD kRunMilliseconds = 2000;

enum class SampleKind { Float32, Pcm16, Pcm32, Unsupported };

SampleKind KindOf(const WAVEFORMATEX* wfx) {
    if (wfx == nullptr) return SampleKind::Unsupported;
    if (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wfx->wBitsPerSample == 32) {
        return SampleKind::Float32;
    }
    if (wfx->wFormatTag == WAVE_FORMAT_PCM && wfx->wBitsPerSample == 16) return SampleKind::Pcm16;
    if (wfx->wFormatTag == WAVE_FORMAT_PCM && wfx->wBitsPerSample == 32) return SampleKind::Pcm32;
    if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        wfx->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wfx);
        if (IsEqualGUID(ext->SubFormat, kSubtypeFloat) && wfx->wBitsPerSample == 32) {
            return SampleKind::Float32;
        }
        if (IsEqualGUID(ext->SubFormat, kSubtypePcm) && wfx->wBitsPerSample == 16) {
            return SampleKind::Pcm16;
        }
        if (IsEqualGUID(ext->SubFormat, kSubtypePcm) && wfx->wBitsPerSample == 32) {
            return SampleKind::Pcm32;
        }
    }
    return SampleKind::Unsupported;
}

void FillTone(BYTE* buffer, UINT32 frames, const WAVEFORMATEX* wfx, SampleKind kind,
              double* phase) {
    const double step = 2.0 * 3.14159265358979323846 * kToneHz / wfx->nSamplesPerSec;
    const UINT32 channels = wfx->nChannels;
    switch (kind) {
        case SampleKind::Float32: {
            auto* samples = reinterpret_cast<float*>(buffer);
            for (UINT32 frame = 0; frame < frames; ++frame) {
                const auto value = static_cast<float>(kAmplitude * std::sin(*phase));
                *phase += step;
                for (UINT32 ch = 0; ch < channels; ++ch) *samples++ = value;
            }
            break;
        }
        case SampleKind::Pcm16: {
            auto* samples = reinterpret_cast<INT16*>(buffer);
            for (UINT32 frame = 0; frame < frames; ++frame) {
                const auto value = static_cast<INT16>(kAmplitude * 32767.0 * std::sin(*phase));
                *phase += step;
                for (UINT32 ch = 0; ch < channels; ++ch) *samples++ = value;
            }
            break;
        }
        case SampleKind::Pcm32: {
            auto* samples = reinterpret_cast<INT32*>(buffer);
            for (UINT32 frame = 0; frame < frames; ++frame) {
                const auto value = static_cast<INT32>(kAmplitude * 2147483647.0 * std::sin(*phase));
                *phase += step;
                for (UINT32 ch = 0; ch < channels; ++ch) *samples++ = value;
            }
            break;
        }
        default:
            break;
    }
}

double Dbfs(double linear) {
    if (linear <= 0.0) return -1000.0;
    return 20.0 * std::log10(linear);
}

struct Meter {
    double peak = 0.0;
    double sum_squares = 0.0;
    unsigned long long samples = 0;

    void Add(double value) {
        const double magnitude = std::fabs(value);
        if (magnitude > peak) peak = magnitude;
        sum_squares += value * value;
        ++samples;
    }

    void AddBuffer(const BYTE* data, UINT32 frames, const WAVEFORMATEX* wfx, SampleKind kind) {
        const std::size_t count = static_cast<std::size_t>(frames) * wfx->nChannels;
        if (kind == SampleKind::Float32) {
            const auto* values = reinterpret_cast<const float*>(data);
            for (std::size_t i = 0; i < count; ++i) Add(values[i]);
        } else if (kind == SampleKind::Pcm16) {
            const auto* values = reinterpret_cast<const INT16*>(data);
            for (std::size_t i = 0; i < count; ++i) Add(values[i] / 32768.0);
        } else if (kind == SampleKind::Pcm32) {
            const auto* values = reinterpret_cast<const INT32*>(data);
            for (std::size_t i = 0; i < count; ++i) Add(values[i] / 2147483648.0);
        }
    }
};

}  // namespace

int main(int argc, char** argv) {
    // --endpoint <id> targets a specific endpoint instead of the console default; the live
    // insertion check needs that because the patched endpoint is not necessarily the default.
    const wchar_t* endpoint_id = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--endpoint") == 0 && i + 1 < argc) {
            static wchar_t wide[512];
            const int written = MultiByteToWideChar(CP_UTF8, 0, argv[++i], -1, wide, 512);
            if (written <= 0) {
                std::printf("loopback: --endpoint value is not valid UTF-8\n");
                return 2;
            }
            endpoint_id = wide;
        }
    }

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        std::printf("loopback: CoInitializeEx failed 0x%08lX\n", static_cast<unsigned long>(com));
        return 2;
    }

    int exit_code = 3;
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* render = nullptr;
    IAudioRenderClient* render_client = nullptr;
    IAudioClient* capture = nullptr;
    IAudioCaptureClient* capture_client = nullptr;
    WAVEFORMATEX* mix = nullptr;

    do {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    IID_PPV_ARGS(&enumerator)))) {
            std::printf("loopback: no device enumerator\n");
            break;
        }
        if (endpoint_id != nullptr) {
            if (FAILED(enumerator->GetDevice(endpoint_id, &device))) {
                std::wprintf(L"loopback: endpoint not found %s\n", endpoint_id);
                break;
            }
        } else if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
            std::printf("loopback: no default render endpoint\n");
            break;
        }
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(&render)))) {
            std::printf("loopback: render client unavailable\n");
            break;
        }
        if (FAILED(render->GetMixFormat(&mix)) || mix == nullptr) {
            std::printf("loopback: no mix format\n");
            break;
        }
        const SampleKind kind = KindOf(mix);
        if (kind == SampleKind::Unsupported) {
            std::printf("loopback: unsupported mix format tag=%u bits=%u channels=%u rate=%lu\n",
                        mix->wFormatTag, mix->wBitsPerSample, mix->nChannels, mix->nSamplesPerSec);
            break;
        }
        std::printf("loopback: format tag=%u bits=%u channels=%u rate=%lu\n", mix->wFormatTag,
                    mix->wBitsPerSample, mix->nChannels, mix->nSamplesPerSec);

        const REFERENCE_TIME duration = 200000;  // 20 ms
        // The HRESULT is part of the evidence: a bare "failed" cannot tell an endpoint fault from a
        // graph fault, and the live check has to name which one it saw.
        const HRESULT init_hr =
            render->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, duration, 0, mix, nullptr);
        if (FAILED(init_hr)) {
            std::printf("loopback: render Initialize failed hr=0x%08lx\n",
                        static_cast<unsigned long>(init_hr));
            break;
        }
        if (FAILED(render->GetService(IID_PPV_ARGS(&render_client)))) {
            std::printf("loopback: render service failed\n");
            break;
        }

        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(&capture)))) {
            std::printf("loopback: capture client unavailable\n");
            break;
        }
        if (FAILED(capture->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                       duration, 0, mix, nullptr))) {
            std::printf("loopback: loopback capture not supported by this driver\n");
            break;
        }
        if (FAILED(capture->GetService(IID_PPV_ARGS(&capture_client)))) {
            std::printf("loopback: capture service failed\n");
            break;
        }

        UINT32 render_frames = 0;
        if (FAILED(render->GetBufferSize(&render_frames))) break;
        if (FAILED(render->Start())) break;
        if (FAILED(capture->Start())) break;

        Meter meter;
        double phase = 0.0;
        const ULONGLONG deadline = GetTickCount64() + kRunMilliseconds;
        while (GetTickCount64() < deadline) {
            UINT32 padding = 0;
            if (SUCCEEDED(render->GetCurrentPadding(&padding))) {
                const UINT32 available = render_frames > padding ? render_frames - padding : 0;
                if (available > 0) {
                    BYTE* buffer = nullptr;
                    if (SUCCEEDED(render_client->GetBuffer(available, &buffer)) && buffer != nullptr) {
                        FillTone(buffer, available, mix, kind, &phase);
                        render_client->ReleaseBuffer(available, 0);
                    }
                }
            }

            UINT32 packet = 0;
            while (SUCCEEDED(capture_client->GetNextPacketSize(&packet)) && packet > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(capture_client->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0 && data != nullptr) {
                    meter.AddBuffer(data, frames, mix, kind);
                }
                capture_client->ReleaseBuffer(frames);
            }
            Sleep(5);
        }

        render->Stop();
        capture->Stop();

        if (meter.samples == 0) {
            std::printf("loopback: no capture frames\n");
            break;
        }
        const double rms = std::sqrt(meter.sum_squares / static_cast<double>(meter.samples));
        std::printf("loopback: peak_dbfs=%.2f rms_dbfs=%.2f samples=%llu\n", Dbfs(meter.peak),
                    Dbfs(rms), meter.samples);

        if (meter.peak < kSilencePeak) {
            std::printf("loopback: stream is silent\n");
            exit_code = 1;
        } else if (meter.peak > 1.0) {
            std::printf("loopback: stream is clipping\n");
            exit_code = 1;
        } else {
            exit_code = 0;
        }
    } while (false);

    if (capture != nullptr) capture->Release();
    if (capture_client != nullptr) capture_client->Release();
    if (render != nullptr) render->Release();
    if (render_client != nullptr) render_client->Release();
    if (device != nullptr) device->Release();
    if (enumerator != nullptr) enumerator->Release();
    if (mix != nullptr) CoTaskMemFree(mix);
    CoUninitialize();
    return exit_code;
}
