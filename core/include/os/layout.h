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

}  // namespace os
