// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#pragma once
#include <string>
#include <vector>

#include "os/types.h"

namespace os {

// .oshr — our own HRTF container (v1, little-endian, self-describing).
//
//   magic     char[4]  "OSHR"
//   version   u16      1
//   channels  u16      2
//   ir_len    u16      taps per HRIR (<= kMaxTaps)
//   reserved  u16      0
//   rate      u32      sample rate the IRs were resampled to
//   positions u32
//   meta_len  u32      UTF-8 JSON: set name, author, licence, attribution, conversion chain
//   checksum  u32      FNV-1a over payload and metadata
//   payload   f32[positions][channels][ir_len], position block preceded by
//             f32 azimuth_deg, f32 elevation_deg   (azimuth: + is right, 0 is front)
//
// The APO never parses SOFA or a vendor format. It reads this file, verifies the
// checksum, and on any problem bypasses instead of failing to load (see docs/ARCHITECTURE.md).
inline constexpr u16 kOshrVersion = 1;
inline constexpr char kOshrMagic[4] = {'O', 'S', 'H', 'R'};

struct OshrPosition {
    f32 azimuth_deg = 0.0f;
    f32 elevation_deg = 0.0f;
    std::vector<f32> hrirs;  // [channels * ir_len]
};

struct OshrSet {
    u32 sample_rate = 0;
    u32 channels = 2;
    u32 ir_len = 0;
    std::string metadata_json;
    std::vector<OshrPosition> positions;

    usize frames() const { return positions.size(); }
};

// Why a set file could not be read. The APO log names the reason, so a live trace says whether
// the file was absent, unreadable or damaged instead of one generic "cannot read file".
enum class OshrReadStatus {
    Ok,
    NotFound,
    AccessDenied,
    IoError,     // anything else the filesystem reported (sharing violation, device error)
    ShortRead,   // fewer bytes arrived than the file size promised
    BadHeader,   // too short for a header, wrong magic, unknown version
    BadPayload,  // fields out of range, size or checksum mismatch
};

struct OshrReadError {
    OshrReadStatus status = OshrReadStatus::Ok;
    unsigned long win32 = 0;   // the Win32 error behind NotFound/AccessDenied/IoError, else 0
    usize bytes_read = 0;      // ShortRead only
    usize bytes_expected = 0;  // ShortRead only
};

// The one wording of a failed read, so the message the log shows and the message a caller gets
// cannot drift apart.
std::string OshrReadMessage(const OshrReadError& detail);

// `path` is UTF-8 on every platform. On Windows the implementation widens it to UTF-16 and
// opens the file with the wide runtime call, so a directory outside the ANSI code page works.
bool write_oshr(const std::string& path, const OshrSet& set, std::string* error);
bool read_oshr(const std::string& path, OshrSet* out, std::string* error);
// `detail` (optional) receives the status and, where one applies, the Win32 error code.
bool read_oshr(const std::string& path, OshrSet* out, std::string* error, OshrReadError* detail);

// Index of the first arrival: the first sample reaching `threshold` of the peak
// magnitude, searched over all channels of one HRIR pair. KEMAR's raw files carry ~30
// samples of measurement delay before the onset; leaving it in would spend the whole
// latency budget on silence.
usize find_onset(const f32* hrirs, usize channels, usize ir_len, f32 threshold = 0.05f);

// Removes `lag` samples of leading delay from every channel and zero-fills the tail; the
// level is not renormalised (energy before the onset is dropped). Returns false when the
// IR would be emptied.
bool align_onset(std::vector<f32>* hrirs, usize channels, usize ir_len, usize lag);

}  // namespace os
