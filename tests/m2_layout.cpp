// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
// WP12 step a: layout detection from the channel mask and the channel count.
// Every expected value below is written out literally: the mask bits are the
// documented WAVE positions, and the channel counts are the SPEC section 4 row.
#include "m2_check.h"

#include "os/layout.h"

using namespace os;

namespace {

constexpr u32 kSevenOne = 0x63F;   // FL FR FC LFE BL BR SL SR
constexpr u32 kFiveOne = 0x3F;     // FL FR FC LFE BL BR
constexpr u32 kFiveOneSide = 0x60F;  // FL FR FC LFE SL SR
constexpr u32 kQuad = 0x33;        // FL FR BL BR
constexpr u32 kStereo = 0x3;       // FL FR
constexpr u32 kMono = 0x4;         // FC

void expect(const char* name, LayoutInfo info, Layout want, bool want_mask_used,
            const char* want_reason) {
    m2test::check(info.layout == want, name, static_cast<double>(static_cast<u32>(info.layout)),
                  static_cast<double>(static_cast<u32>(want)));
    m2test::check(info.mask_used == want_mask_used, name, info.mask_used ? 1.0 : 0.0,
                  want_mask_used ? 1.0 : 0.0);
    m2test::check_text(info.reason, want_reason, name);
}

}  // namespace

int main() {
    // The mask constants are the documented positions; a typo here would make every
    // real stream fall back to the channel count.
    m2test::check(kSpeakerFrontLeft == 0x1, "speaker bit FL", kSpeakerFrontLeft, 0x1);
    m2test::check(kSpeakerFrontRight == 0x2, "speaker bit FR", kSpeakerFrontRight, 0x2);
    m2test::check(kSpeakerFrontCenter == 0x4, "speaker bit FC", kSpeakerFrontCenter, 0x4);
    m2test::check(kSpeakerLowFrequency == 0x8, "speaker bit LFE", kSpeakerLowFrequency, 0x8);
    m2test::check(kSpeakerBackLeft == 0x10, "speaker bit BL", kSpeakerBackLeft, 0x10);
    m2test::check(kSpeakerBackRight == 0x20, "speaker bit BR", kSpeakerBackRight, 0x20);
    m2test::check(kSpeakerSideLeft == 0x200, "speaker bit SL", kSpeakerSideLeft, 0x200);
    m2test::check(kSpeakerSideRight == 0x400, "speaker bit SR", kSpeakerSideRight, 0x400);

    m2test::check(popcount(kSevenOne) == 8, "popcount 7.1 mask", popcount(kSevenOne), 8);
    m2test::check(popcount(kFiveOne) == 6, "popcount 5.1 mask", popcount(kFiveOne), 6);
    m2test::check(popcount(kFiveOneSide) == 6, "popcount 5.1 side mask", popcount(kFiveOneSide), 6);

    m2test::check(layout_from_mask(kSevenOne) == Layout::SevenOne, "mask 0x63F -> 7.1",
                  static_cast<u32>(layout_from_mask(kSevenOne)), 8);
    m2test::check(layout_from_mask(kFiveOneSide) == Layout::FiveOne, "mask 0x60F -> 5.1",
                  static_cast<u32>(layout_from_mask(kFiveOneSide)), 6);
    m2test::check(layout_from_mask(0x5) == Layout::Unknown, "mask 0x5 -> unknown",
                  static_cast<u32>(layout_from_mask(0x5)), 0);

    // Recognised mask that agrees with the channel count: the mask wins.
    expect("7.1 mask, 8 channels", detect_layout(kSevenOne, 8), Layout::SevenOne, true, "mask");
    expect("5.1 mask, 6 channels", detect_layout(kFiveOne, 6), Layout::FiveOne, true, "mask");
    expect("5.1 side mask, 6 channels", detect_layout(kFiveOneSide, 6), Layout::FiveOne, true,
           "mask");
    expect("quad mask, 4 channels", detect_layout(kQuad, 4), Layout::Quad, true, "mask");
    expect("stereo mask, 2 channels", detect_layout(kStereo, 2), Layout::Stereo, true, "mask");
    expect("mono mask, 1 channel", detect_layout(kMono, 1), Layout::Mono, true, "mask");

    // No mask at all: fall back to the channel count and say so.
    expect("no mask, 8 channels", detect_layout(0, 8), Layout::SevenOne, false, "count-fallback");
    expect("no mask, 2 channels", detect_layout(0, 2), Layout::Stereo, false, "count-fallback");

    // Mask contradicts the count: the count wins, and the mismatch is visible.
    const LayoutInfo mismatch = detect_layout(kFiveOne, 8);
    m2test::check(mismatch.layout == Layout::SevenOne, "mask 5.1 with 8 channels -> 7.1",
                  static_cast<u32>(mismatch.layout), 8);
    m2test::check(mismatch.mask_matches_count == false, "mask 5.1 with 8 channels: mismatch flag",
                  mismatch.mask_matches_count ? 1.0 : 0.0, 0.0);
    m2test::check_text(mismatch.reason, "mask-mismatch", "mask 5.1 with 8 channels");
    m2test::check_true(!mismatch.mask_used, "mask 5.1 with 8 channels: mask not used",
                       "mask_used must stay false when the popcount disagrees");

    // A count no layout covers, with and without a mask.
    expect("3 channels", detect_layout(0, 3), Layout::Unknown, false, "unknown");
    expect("5 channels", detect_layout(0, 5), Layout::Unknown, false, "unknown");
    m2test::check_text(layout_name(detect_layout(kSevenOne, 8).layout), "7.1",
                       "layout_name(7.1)");

    return m2test::finish("m2_layout");
}
