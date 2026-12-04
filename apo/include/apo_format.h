// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// The one predicate the APO uses to decide whether a media type carries 32-bit float PCM.
// It lives in its own header so tests/chain_unit.cpp can cover every branch without an audio
// device: the engine's endpoint mix format is WAVE_FORMAT_EXTENSIBLE (audit A30), and both the
// plain and the extensible spelling have to be accepted.

#pragma once

#include <windows.h>

#include <mmreg.h>

namespace librespatial {

namespace detail {

// The float subformat, written out instead of taken from the SDK symbol: that symbol is an
// imported GUID that would drag a link dependency into every test that includes this header,
// and its value is fixed by the format specification.
inline const GUID& FloatSubFormat() {
    static const GUID kFloat = {0x00000003, 0x0000, 0x0010,
                                {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
    return kFloat;
}

}  // namespace detail

inline bool IsFloat32Pcm(const WAVEFORMATEX* format) {
    if (format == nullptr) return false;
    if (format->wBitsPerSample != 32) return false;

    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;

    if (format->wFormatTag != WAVE_FORMAT_EXTENSIBLE) return false;
    // WAVEFORMATEXTENSIBLE carries the real tag in SubFormat and its own cbSize (22). A block
    // that claims EXTENSIBLE without room for the extension is treated as unsupported rather
    // than read past its end.
    if (format->cbSize < 22) return false;
    const auto* extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
    if (!(extended->SubFormat == detail::FloatSubFormat())) return false;
    return extended->Samples.wValidBitsPerSample == 0 ||
           extended->Samples.wValidBitsPerSample == 32;
}

}  // namespace librespatial
