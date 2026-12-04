// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
#include "os/types.h"

namespace os {

// Speaker layouts we can recognise from an APO buffer's channel count.
// The engine never changes the channel count of the stream it processes:
// binaural output is written into 0/1 and the remaining channels are zeroed,
// because the APO only ever receives the framework's own downmix afterwards.
enum class Layout : u32 {
    Unknown = 0,
    Mono = 1,
    Stereo = 2,
    Quad = 4,
    FiveOne = 6,
    SevenOne = 8,
};

constexpr Layout layout_from_channels(u32 n) {
    switch (n) {
        case 1: return Layout::Mono;
        case 2: return Layout::Stereo;
        case 4: return Layout::Quad;
        case 6: return Layout::FiveOne;
        case 8: return Layout::SevenOne;
        default: return Layout::Unknown;
    }
}

constexpr const char* layout_name(Layout l) {
    switch (l) {
        case Layout::Mono: return "mono";
        case Layout::Stereo: return "stereo";
        case Layout::Quad: return "quad";
        case Layout::FiveOne: return "5.1";
        case Layout::SevenOne: return "7.1";
        default: return "unknown";
    }
}

// True when the stream is one we know how to render binaurally.
constexpr bool is_renderable(Layout l) {
    return l == Layout::Mono || l == Layout::Stereo || l == Layout::Quad ||
           l == Layout::FiveOne || l == Layout::SevenOne;
}

// WAVE speaker-position bits, the mask an APO buffer carries. These are the
// documented ksmedia.h positions; a stream's channel order is the ascending bit
// order of its mask, which is what the upmixer and the renderer rely on.
inline constexpr u32 kSpeakerFrontLeft = 0x1;
inline constexpr u32 kSpeakerFrontRight = 0x2;
inline constexpr u32 kSpeakerFrontCenter = 0x4;
inline constexpr u32 kSpeakerLowFrequency = 0x8;
inline constexpr u32 kSpeakerBackLeft = 0x10;
inline constexpr u32 kSpeakerBackRight = 0x20;
inline constexpr u32 kSpeakerBackCenter = 0x100;
inline constexpr u32 kSpeakerSideLeft = 0x200;
inline constexpr u32 kSpeakerSideRight = 0x400;

inline constexpr u32 kMaskMono = kSpeakerFrontCenter;
inline constexpr u32 kMaskStereo = kSpeakerFrontLeft | kSpeakerFrontRight;
inline constexpr u32 kMaskQuad =
    kSpeakerFrontLeft | kSpeakerFrontRight | kSpeakerBackLeft | kSpeakerBackRight;
inline constexpr u32 kMask5_1 = kMaskQuad | kSpeakerFrontCenter | kSpeakerLowFrequency;
inline constexpr u32 kMask5_1Side = kSpeakerFrontLeft | kSpeakerFrontRight | kSpeakerFrontCenter |
                                    kSpeakerLowFrequency | kSpeakerSideLeft | kSpeakerSideRight;
inline constexpr u32 kMask7_1 = kMask5_1 | kSpeakerSideLeft | kSpeakerSideRight;

// The engine's virtual speaker bed: 7.1, ordered by the ascending bit order of the
// mask above. The upmixer writes it, the binaural renderer reads it, and the stream's
// own channel count never changes.
inline constexpr usize kVirtualChannels = 8;

constexpr u32 popcount(u32 v) {
    u32 n = 0;
    while (v) {
        v &= v - 1;
        ++n;
    }
    return n;
}

// What the mask says, or Unknown when the mask is not one of the shapes above.
// 5.1-back and 5.1-side are both FiveOne: the channel order differs, which the
// chain resolves from the mask before it maps channels, never from the count.
constexpr Layout layout_from_mask(u32 mask) {
    switch (mask) {
        case kMask7_1: return Layout::SevenOne;
        case kMask5_1:
        case kMask5_1Side: return Layout::FiveOne;
        case kMaskQuad: return Layout::Quad;
        case kMaskStereo: return Layout::Stereo;
        case kSpeakerFrontLeft:
        case kMaskMono:
        case kSpeakerBackCenter: return Layout::Mono;
        default: return Layout::Unknown;
    }
}

// Result of reading a buffer's channel mask against its channel count.
// reason is a fixed string, never allocated: "mask", "count-fallback",
// "mask-mismatch", "mask-unrecognised" or "unknown".
struct LayoutInfo {
    Layout layout = Layout::Unknown;
    bool mask_used = false;
    bool mask_matches_count = false;
    const char* reason = "unknown";
};

// The mask is trusted only when it is one of the known shapes and its popcount
// equals the channel count. Anything else falls back to the count and reports why,
// so a caller can tell a real 5.1 buffer from a 6-channel buffer of unknown order.
constexpr LayoutInfo detect_layout(u32 channel_mask, u32 channels) {
    LayoutInfo info;
    const Layout counted = layout_from_channels(channels);
    if (channel_mask == 0) {
        info.layout = counted;
        info.reason = counted == Layout::Unknown ? "unknown" : "count-fallback";
        return info;
    }
    const bool fits = popcount(channel_mask) == channels;
    const Layout masked = layout_from_mask(channel_mask);
    if (fits && masked != Layout::Unknown) {
        info.layout = masked;
        info.mask_used = true;
        info.mask_matches_count = true;
        info.reason = "mask";
        return info;
    }
    info.layout = counted;
    info.mask_matches_count = fits;
    if (counted == Layout::Unknown) {
        info.reason = "unknown";
    } else {
        info.reason = fits ? "mask-unrecognised" : "mask-mismatch";
    }
    return info;
}

}  // namespace os
