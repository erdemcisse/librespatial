// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
#include "os/oshr.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace os {
namespace {

constexpr usize kHeaderBytes = 4 + 2 + 2 + 2 + 2 + 4 + 4 + 4 + 4;

u32 fnv1a(const void* data, usize bytes, u32 seed = 2166136261u) {
    const u8* p = static_cast<const u8*>(data);
    u32 h = seed;
    for (usize i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

// little-endian fixed-width IO (x86/ARM64 Windows are little-endian; explicit for clarity)
template <typename T>
void put(std::vector<u8>& buf, T v) {
    u8 tmp[sizeof(T)];
    std::memcpy(tmp, &v, sizeof(T));
    buf.insert(buf.end(), tmp, tmp + sizeof(T));
}

template <typename T>
bool get(const std::vector<u8>& buf, usize& off, T* out) {
    if (off + sizeof(T) > buf.size()) return false;
    std::memcpy(out, buf.data() + off, sizeof(T));
    off += sizeof(T);
    return true;
}

// Paths are UTF-8 in this library's API on every platform. The Windows C runtime reads a
// narrow path in the ANSI code page, so a directory with characters outside that page only
// opens when the path is widened first; this is the one place that decision lives.
#if defined(_WIN32)
std::wstring widen_utf8(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(),
                                          static_cast<int>(text.size()), nullptr, 0);
    if (chars <= 0) return std::wstring();
    std::wstring wide(static_cast<std::size_t>(chars), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.c_str(), static_cast<int>(text.size()),
                        wide.data(), chars);
    return wide;
}
#endif

std::FILE* open_utf8(const std::string& path, const char* mode) {
#if defined(_WIN32)
    const std::wstring wide_path = widen_utf8(path);
    const std::wstring wide_mode = widen_utf8(mode);
    if (wide_path.empty() || wide_mode.empty()) return nullptr;
    return _wfopen(wide_path.c_str(), wide_mode.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

bool read_file(const std::string& path, std::vector<u8>* out) {
    std::FILE* f = open_utf8(path, "rb");
    if (f == nullptr) return false;
    std::fseek(f, 0, SEEK_END);
    const long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len < 0) {
        std::fclose(f);
        return false;
    }
    out->resize(static_cast<usize>(len));
    const usize got = out->empty() ? 0 : std::fread(out->data(), 1, out->size(), f);
    std::fclose(f);
    return got == out->size();
}

}  // namespace

usize find_onset(const f32* hrirs, usize channels, usize ir_len, f32 threshold) {
    if (hrirs == nullptr || channels == 0 || ir_len == 0) return 0;
    f32 peak = 0.0f;
    for (usize c = 0; c < channels; ++c) {
        for (usize n = 0; n < ir_len; ++n) peak = std::max(peak, std::fabs(hrirs[c * ir_len + n]));
    }
    if (peak <= 0.0f) return 0;
    const f32 limit = peak * std::clamp(threshold, 0.0f, 1.0f);
    for (usize n = 0; n < ir_len; ++n) {
        for (usize c = 0; c < channels; ++c) {
            if (std::fabs(hrirs[c * ir_len + n]) >= limit) return n;
        }
    }
    return 0;
}

bool align_onset(std::vector<f32>* hrirs, usize channels, usize ir_len, usize lag) {
    if (hrirs == nullptr || channels == 0) return false;
    if (hrirs->size() < channels * ir_len) return false;
    if (lag == 0) return true;
    if (lag >= ir_len) return false;
    for (usize c = 0; c < channels; ++c) {
        f32* p = hrirs->data() + c * ir_len;
        std::memmove(p, p + lag, (ir_len - lag) * sizeof(f32));
        std::fill(p + (ir_len - lag), p + ir_len, 0.0f);
    }
    return true;
}

bool write_oshr(const std::string& path, const OshrSet& set, std::string* error) {
    auto fail = [&](const char* msg) {
        if (error != nullptr) *error = msg;
        return false;
    };
    if (set.channels != 2) return fail("oshr: only 2-channel HRIR sets are supported");
    if (set.ir_len == 0 || set.ir_len > kMaxTaps) return fail("oshr: ir_len out of range");
    if (set.sample_rate == 0) return fail("oshr: sample_rate unset");
    if (set.metadata_json.size() > (1u << 20)) return fail("oshr: metadata too large");

    std::vector<u8> payload;
    payload.reserve(set.positions.size() * (2 * sizeof(f32) + set.channels * set.ir_len * sizeof(f32)));
    for (const auto& pos : set.positions) {
        if (pos.hrirs.size() != set.channels * set.ir_len) return fail("oshr: position size mismatch");
        put(payload, pos.azimuth_deg);
        put(payload, pos.elevation_deg);
        const usize bytes = pos.hrirs.size() * sizeof(f32);
        const u8* raw = reinterpret_cast<const u8*>(pos.hrirs.data());
        payload.insert(payload.end(), raw, raw + bytes);
    }

    u32 checksum = fnv1a(payload.data(), payload.size());
    checksum = fnv1a(set.metadata_json.data(), set.metadata_json.size(), checksum);

    std::vector<u8> file;
    file.insert(file.end(), kOshrMagic, kOshrMagic + 4);
    put(file, kOshrVersion);
    put(file, static_cast<u16>(set.channels));
    put(file, static_cast<u16>(set.ir_len));
    put(file, static_cast<u16>(0));
    put(file, set.sample_rate);
    put(file, static_cast<u32>(set.positions.size()));
    put(file, static_cast<u32>(set.metadata_json.size()));
    put(file, checksum);
    file.insert(file.end(), payload.begin(), payload.end());
    file.insert(file.end(), set.metadata_json.begin(), set.metadata_json.end());

    std::FILE* f = open_utf8(path, "wb");
    if (f == nullptr) return fail("oshr: cannot open for writing");
    const usize written = std::fwrite(file.data(), 1, file.size(), f);
    std::fclose(f);
    if (written != file.size()) return fail("oshr: short write");
    if (error != nullptr) error->clear();
    return true;
}

bool read_oshr(const std::string& path, OshrSet* out, std::string* error) {
    auto fail = [&](const char* msg) {
        if (error != nullptr) *error = msg;
        return false;
    };
    if (out == nullptr) return fail("oshr: null output");

    std::vector<u8> file;
    if (!read_file(path, &file)) return fail("oshr: cannot read file");
    if (file.size() < kHeaderBytes) return fail("oshr: truncated header");

    usize off = 0;
    char magic[4] = {};
    std::memcpy(magic, file.data(), 4);
    off += 4;
    if (std::memcmp(magic, kOshrMagic, 4) != 0) return fail("oshr: bad magic");

    u16 version = 0, channels = 0, ir_len = 0, reserved = 0;
    u32 rate = 0, positions = 0, meta_len = 0, checksum = 0;
    if (!get(file, off, &version) || !get(file, off, &channels) || !get(file, off, &ir_len) ||
        !get(file, off, &reserved) || !get(file, off, &rate) || !get(file, off, &positions) ||
        !get(file, off, &meta_len) || !get(file, off, &checksum)) {
        return fail("oshr: truncated header");
    }
    if (version != kOshrVersion) return fail("oshr: unsupported version");
    if (channels != 2) return fail("oshr: unsupported channel count");
    if (ir_len == 0 || ir_len > kMaxTaps) return fail("oshr: ir_len out of range");
    if (rate == 0) return fail("oshr: zero sample rate");

    const usize per_position = 2 * sizeof(f32) + static_cast<usize>(channels) * ir_len * sizeof(f32);
    const usize payload_bytes = static_cast<usize>(positions) * per_position;
    if (off + payload_bytes + meta_len != file.size()) return fail("oshr: size mismatch");

    u32 check = fnv1a(file.data() + off, payload_bytes);
    check = fnv1a(file.data() + off + payload_bytes, meta_len, check);
    if (check != checksum) return fail("oshr: checksum mismatch");

    out->sample_rate = rate;
    out->channels = channels;
    out->ir_len = ir_len;
    out->metadata_json.assign(reinterpret_cast<const char*>(file.data() + off + payload_bytes), meta_len);
    out->positions.clear();
    out->positions.reserve(positions);
    for (u32 i = 0; i < positions; ++i) {
        OshrPosition pos;
        if (!get(file, off, &pos.azimuth_deg) || !get(file, off, &pos.elevation_deg)) {
            return fail("oshr: truncated position");
        }
        pos.hrirs.resize(static_cast<usize>(channels) * ir_len);
        const usize bytes = pos.hrirs.size() * sizeof(f32);
        std::memcpy(pos.hrirs.data(), file.data() + off, bytes);
        off += bytes;
        out->positions.push_back(std::move(pos));
    }
    if (error != nullptr) error->clear();
    return true;
}

}  // namespace os
