// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
#include <cstddef>
#include <cstdint>

namespace os {

using f32 = float;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using usize = std::size_t;

// One processed block. 128 frames @48 kHz = 2.67 ms, the APO's natural period.
inline constexpr usize kBlockFrames = 128;

// Everything the real-time path touches is allocated in prepare().
inline constexpr usize kMaxTaps = 4096;
inline constexpr usize kMaxChannels = 8;

}  // namespace os
