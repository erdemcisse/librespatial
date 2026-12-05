// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors

#include "apo_log.h"

#include <windows.h>

#include <knownfolders.h>
#include <shlobj.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace librespatial {
namespace detail {
namespace {

constexpr DWORD kMaxLogBytes = 256 * 1024;
constexpr size_t kMaxAttempts = 4 * MAX_PATH;

SRWLOCK g_lock = SRWLOCK_INIT;
INIT_ONCE g_path_once = INIT_ONCE_STATIC_INIT;
wchar_t g_path[MAX_PATH] = {};
wchar_t g_rotated[MAX_PATH] = {};
wchar_t g_fallback[MAX_PATH] = {};
// Every directory the resolver tried, with its verdict: the fallback line quotes this so a
// missing log is a diagnosis instead of a mystery.
wchar_t g_attempts[kMaxAttempts] = {};

// Opens the log for append; false when the process may not write there. This is the only
// place that decides a candidate directory is usable, so the probe and the real write agree.
bool ProbeWritable(const std::wstring& dir, const std::wstring& name, std::wstring* file) {
    if (dir.empty() || file == nullptr) return false;
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring candidate = dir + L"\\" + name;
    const HANDLE handle = CreateFileW(candidate.c_str(), FILE_APPEND_DATA,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    CloseHandle(handle);
    *file = candidate;
    return true;
}

// Writes one already formatted line. Returns false when the file cannot be opened or the
// write did not land in full: a log call that reports success while dropping the line makes
// every later diagnosis worthless.
bool AppendUtf8(const wchar_t* path, const wchar_t* line, int length, DWORD* error) {
    if (path == nullptr || path[0] == L'\0') {
        if (error != nullptr) *error = ERROR_PATH_NOT_FOUND;
        return false;
    }
    const HANDLE file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (error != nullptr) *error = GetLastError();
        return false;
    }
    // UTF-8 on disk: the log is read by grep and Select-String during live checks, and a
    // UTF-16 file reads as NUL-separated noise to both.
    char utf8[3600] = {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, line, length, utf8, sizeof(utf8), nullptr,
                                          nullptr);
    DWORD written = 0;
    bool ok = false;
    if (bytes > 0 &&
        WriteFile(file, utf8, static_cast<DWORD>(bytes), &written, nullptr) != FALSE &&
        written == static_cast<DWORD>(bytes)) {
        ok = true;
    } else if (error != nullptr) {
        *error = bytes > 0 ? GetLastError() : ERROR_NO_UNICODE_TRANSLATION;
    }
    CloseHandle(file);
    return ok;
}

void AppendAttempt(std::wstring* attempts, const std::wstring& dir, const wchar_t* verdict) {
    if (attempts->empty() == false) *attempts += L"; ";
    *attempts += dir;
    *attempts += L"=";
    *attempts += verdict;
}

BOOL CALLBACK ResolvePath(PINIT_ONCE, PVOID, PVOID*) {
#ifdef LIBRESPATIAL_TEST_HOOKS
    // Test build only: the self-tests log here so their lines never land in the live log that the
    // on-machine checks grep for "child lock ok". A shipped binary ignores the variable and
    // resolves the live path below (review R46).
    wchar_t override_dir[MAX_PATH] = {};
    const DWORD o = GetEnvironmentVariableW(L"LIBRESPATIAL_LOG_DIR", override_dir, MAX_PATH);
    if (o > 0 && o < MAX_PATH - 16) {
        const std::wstring dir(override_dir);
        CreateDirectoryW(dir.c_str(), nullptr);
        wcsncpy_s(g_path, (dir + L"\\apo.log").c_str(), _TRUNCATE);
        wcsncpy_s(g_rotated, (dir + L"\\apo.1.log").c_str(), _TRUNCATE);
        return TRUE;
    }
#endif

    // The fallback is resolved first: it has to exist even when every primary candidate is
    // refused, because it is the only place that can tell the reader why.
    wchar_t temp[MAX_PATH] = {};
    const DWORD t = GetTempPathW(MAX_PATH, temp);
    if (t > 0 && t < MAX_PATH - 24) {
        wcsncpy_s(g_fallback, (std::wstring(temp) + L"librespatial-apo.log").c_str(), _TRUNCATE);
    }

    std::wstring candidates[3];
    const std::wstring root = ProgramDataRoot();
    if (!root.empty()) {
        CreateDirectoryW(root.c_str(), nullptr);
        candidates[0] = root + L"\\logs";
    }
    wchar_t windows_dir[MAX_PATH] = {};
    const UINT w = GetWindowsDirectoryW(windows_dir, MAX_PATH);
    if (w > 0 && w < MAX_PATH) candidates[1] = std::wstring(windows_dir) + L"\\Temp";
    if (t > 0 && t < MAX_PATH) {
        std::wstring dir(temp);
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        candidates[2] = dir;
    }

    std::wstring attempts;
    std::wstring chosen_dir;
    std::wstring chosen_file;
    for (const std::wstring& dir : candidates) {
        if (dir.empty()) continue;
        std::wstring file;
        const bool ok = ProbeWritable(dir, L"apo.log", &file);
        AppendAttempt(&attempts, dir, ok ? L"ok" : L"denied");
        if (ok && chosen_file.empty()) {
            chosen_dir = dir;
            chosen_file = file;
        }
    }
    if (chosen_file.empty() && attempts.empty()) attempts = L"(no candidate directory)";

    if (!chosen_file.empty()) {
        wcsncpy_s(g_path, chosen_file.c_str(), _TRUNCATE);
        wcsncpy_s(g_rotated, (chosen_dir + L"\\apo.1.log").c_str(), _TRUNCATE);
    }
    wcsncpy_s(g_attempts, attempts.c_str(), _TRUNCATE);
    return TRUE;
}

}  // namespace

std::wstring ProgramDataRoot() {
    wchar_t program_data[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"ProgramData", program_data, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::wstring(program_data) + L"\\LibreSpatial";

    PWSTR known = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DEFAULT, nullptr, &known)) &&
        known != nullptr) {
        out = std::wstring(known) + L"\\LibreSpatial";
    }
    CoTaskMemFree(known);
    return out;
}

void LogLine(const wchar_t* format, ...) {
    if (format == nullptr) return;

    wchar_t message[1024] = {};
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(message, _TRUNCATE, format, args);
    va_end(args);

    if (!InitOnceExecuteOnce(&g_path_once, ResolvePath, nullptr, nullptr)) return;

    const unsigned long pid = static_cast<unsigned long>(GetCurrentProcessId());
    AcquireSRWLockExclusive(&g_lock);
    DWORD error = ERROR_PATH_NOT_FOUND;  // reported when nothing could be opened at all
    bool written = false;
    if (g_path[0] != L'\0') {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (GetFileAttributesExW(g_path, GetFileExInfoStandard, &info)) {
            const ULONGLONG size =
                (static_cast<ULONGLONG>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
            if (size > kMaxLogBytes) MoveFileExW(g_path, g_rotated, MOVEFILE_REPLACE_EXISTING);
        }
        wchar_t line[1200] = {};
        const int n = _snwprintf_s(line, _TRUNCATE, L"[%lu] %s\r\n", pid, message);
        if (n > 0) written = AppendUtf8(g_path, line, n, &error);
    }
    if (!written && g_fallback[0] != L'\0') {
        // The primary log is unusable in this process: say why, name what was tried, and
        // keep the line itself so no message is lost to a permissions problem.
        wchar_t line[2400] = {};
        const int n = _snwprintf_s(line, _TRUNCATE, L"[%lu] primary=%s err=%lu tried=%s | %s\r\n",
                                   pid, g_path[0] != L'\0' ? g_path : L"(unresolved)", error,
                                   g_attempts[0] != L'\0' ? g_attempts : L"(none)", message);
        if (n > 0) AppendUtf8(g_fallback, line, n, nullptr);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

ScopedTrace::ScopedTrace(const wchar_t* method, const void* object)
    : method_(method), object_(object) {
    LogLine(L"> %s this=%p tid=%lu", method_, object_,
            static_cast<unsigned long>(GetCurrentThreadId()));
}

ScopedTrace::~ScopedTrace() {
    LogLine(L"< %s hr=0x%08lX refs=%ld", method_, static_cast<unsigned long>(hr_), refs_);
}

void ScopedTrace::SetHr(long hr) const { hr_ = hr; }

void ScopedTrace::SetRefs(long refs) const { refs_ = refs; }

}  // namespace detail
}  // namespace librespatial
