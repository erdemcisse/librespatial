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

// Reads the whole file and says why it could not. The APO log carries the reason into the live
// trace, so a file that was never installed must not read like one that is damaged or refused
// (docs/ARCHITECTURE.md section 7).
OshrReadStatus load_set_file(const std::string& path, std::vector<u8>* out, OshrReadError* detail) {
    *detail = OshrReadError{};
#if defined(_WIN32)
    const std::wstring wide_path = widen_utf8(path);
    if (wide_path.empty()) {
        detail->status = OshrReadStatus::NotFound;
        return detail->status;
    }
    HANDLE handle = CreateFileW(wide_path.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const unsigned long code = GetLastError();
        detail->win32 = code;
        detail->status = (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
                             ? OshrReadStatus::NotFound
                             : (code == ERROR_ACCESS_DENIED ? OshrReadStatus::AccessDenied
                                                            : OshrReadStatus::IoError);
        return detail->status;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size) || size.QuadPart < 0 ||
        size.QuadPart > static_cast<LONGLONG>(0x7FFFFFFF)) {
        detail->win32 = GetLastError();
        if (detail->win32 == 0) detail->win32 = ERROR_FILE_TOO_LARGE;
        CloseHandle(handle);
        detail->status = OshrReadStatus::IoError;
        return detail->status;
    }
    out->assign(static_cast<usize>(size.QuadPart), 0);
    DWORD got = 0;
    const BOOL read_ok =
        out->empty() ? TRUE : ReadFile(handle, out->data(), static_cast<DWORD>(out->size()), &got, nullptr);
    const unsigned long read_code = read_ok ? 0ul : GetLastError();
    CloseHandle(handle);
    if (!read_ok) {
        detail->win32 = read_code == 0 ? ERROR_READ_FAULT : read_code;
        detail->status = OshrReadStatus::IoError;
        return detail->status;
    }
#else
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        const int code = errno;
        detail->win32 = static_cast<unsigned long>(code);
        detail->status = (code == ENOENT || code == ENOTDIR)
                             ? OshrReadStatus::NotFound
                             : (code == EACCES || code == EPERM ? OshrReadStatus::AccessDenied
                                                                : OshrReadStatus::IoError);
        return detail->status;
    }
    std::fseek(f, 0, SEEK_END);
    const long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len < 0) {
        detail->win32 = static_cast<unsigned long>(errno);
        std::fclose(f);
        detail->status = OshrReadStatus::IoError;
        return detail->status;
    }
    out->assign(static_cast<usize>(len), 0);
    const usize got = out->empty() ? 0 : std::fread(out->data(), 1, out->size(), f);
    std::fclose(f);
#endif
    if (static_cast<usize>(got) != out->size()) {
        detail->bytes_read = static_cast<usize>(got);
        detail->bytes_expected = out->size();
        detail->status = OshrReadStatus::ShortRead;
        return detail->status;
    }
    detail->status = OshrReadStatus::Ok;
    return detail->status;
}

}  // namespace

std::string OshrReadMessage(const OshrReadError& detail) {
    switch (detail.status) {
        case OshrReadStatus::Ok:
            return std::string();
        case OshrReadStatus::NotFound:
            return "oshr: set file not found";
        case OshrReadStatus::AccessDenied:
            return "oshr: set file access denied (win32 " + std::to_string(detail.win32) + ")";
        case OshrReadStatus::IoError:
            return "oshr: set file unreadable (win32 " + std::to_string(detail.win32) + ")";
        case OshrReadStatus::ShortRead:
            return "oshr: short read (" + std::to_string(detail.bytes_read) + " of " +
                   std::to_string(detail.bytes_expected) + " bytes)";
        case OshrReadStatus::BadHeader:
            return "oshr: bad header";
        case OshrReadStatus::BadPayload:
            return "oshr: bad payload";
    }
    return "oshr: set file unreadable";
}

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

bool read_oshr(const std::string& path, OshrSet* out, std::string* error, OshrReadError* detail) {
    OshrReadError local;
    if (detail == nullptr) detail = &local;
    *detail = OshrReadError{};
    auto fail = [&](OshrReadStatus status, const char* msg) {
        detail->status = status;
        if (error != nullptr) *error = msg;
        return false;
    };
    if (out == nullptr) return fail(OshrReadStatus::IoError, "oshr: null output");

    std::vector<u8> file;
    const OshrReadStatus loaded = load_set_file(path, &file, detail);
    if (loaded != OshrReadStatus::Ok) {
        if (error != nullptr) *error = OshrReadMessage(*detail);
        return false;
    }
    if (file.size() < kHeaderBytes) return fail(OshrReadStatus::BadHeader, "oshr: truncated header");

    usize off = 0;
    char magic[4] = {};
    std::memcpy(magic, file.data(), 4);
    off += 4;
    if (std::memcmp(magic, kOshrMagic, 4) != 0) return fail(OshrReadStatus::BadHeader, "oshr: bad magic");

    u16 version = 0, channels = 0, ir_len = 0, reserved = 0;
    u32 rate = 0, positions = 0, meta_len = 0, checksum = 0;
    if (!get(file, off, &version) || !get(file, off, &channels) || !get(file, off, &ir_len) ||
        !get(file, off, &reserved) || !get(file, off, &rate) || !get(file, off, &positions) ||
        !get(file, off, &meta_len) || !get(file, off, &checksum)) {
        return fail(OshrReadStatus::BadHeader, "oshr: truncated header");
    }
    if (version != kOshrVersion) return fail(OshrReadStatus::BadHeader, "oshr: unsupported version");
    if (channels != 2) return fail(OshrReadStatus::BadPayload, "oshr: unsupported channel count");
    if (ir_len == 0 || ir_len > kMaxTaps) return fail(OshrReadStatus::BadPayload, "oshr: ir_len out of range");
    if (rate == 0) return fail(OshrReadStatus::BadPayload, "oshr: zero sample rate");

    const usize per_position = 2 * sizeof(f32) + static_cast<usize>(channels) * ir_len * sizeof(f32);
    const usize payload_bytes = static_cast<usize>(positions) * per_position;
    if (off + payload_bytes + meta_len != file.size()) return fail(OshrReadStatus::BadPayload, "oshr: size mismatch");

    u32 check = fnv1a(file.data() + off, payload_bytes);
    check = fnv1a(file.data() + off + payload_bytes, meta_len, check);
    if (check != checksum) return fail(OshrReadStatus::BadPayload, "oshr: checksum mismatch");

    out->sample_rate = rate;
    out->channels = channels;
    out->ir_len = ir_len;
    out->metadata_json.assign(reinterpret_cast<const char*>(file.data() + off + payload_bytes), meta_len);
    out->positions.clear();
    out->positions.reserve(positions);
    for (u32 i = 0; i < positions; ++i) {
        OshrPosition pos;
        if (!get(file, off, &pos.azimuth_deg) || !get(file, off, &pos.elevation_deg)) {
            return fail(OshrReadStatus::BadPayload, "oshr: truncated position");
        }
        pos.hrirs.resize(static_cast<usize>(channels) * ir_len);
        const usize bytes = pos.hrirs.size() * sizeof(f32);
        std::memcpy(pos.hrirs.data(), file.data() + off, bytes);
        off += bytes;
        out->positions.push_back(std::move(pos));
    }
    if (error != nullptr) error->clear();
    detail->status = OshrReadStatus::Ok;
    return true;
}

bool read_oshr(const std::string& path, OshrSet* out, std::string* error) {
    return read_oshr(path, out, error, nullptr);
}

}  // namespace os
