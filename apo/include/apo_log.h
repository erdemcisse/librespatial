// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 the LibreSpatial contributors
//
// Minimal line logger for the APO. audiodg gives the APO no console and no event log
// channel, so the only place a link failure can be explained is a file. Nothing here is
// called from APOProcess: logging happens in Initialize, LockForProcess and the bypass
// watcher only, so the RT path never allocates or touches the disk.
#pragma once

#include <string>

namespace librespatial {
namespace detail {

// %ProgramData%\LibreSpatial without a trailing separator, or empty when it cannot be found.
// The environment variable comes first (tests and normal processes), then the Known Folder API,
// because a process the audio service starts is not guaranteed to inherit the variable.
std::wstring ProgramDataRoot();

// Appends one line to %ProgramData%\LibreSpatial\logs\apo.log, rotating at 256 KiB. When that
// file cannot be opened, the line goes to librespatial-apo.log in the process's temp directory,
// prefixed with the Win32 error of the failed open, so a dead log is itself explained. The audio
// path never depends on either write succeeding.
void LogLine(const wchar_t* format, ...);

// One entry line and one exit line per method call, in that order, in the file LogLine writes.
// audiodg leaves no traceback for a third-party APO, so after a crash the last ">" line on disk
// is the call that never returned, and a matching "<" line proves the call did return. The exit
// line carries the value the method returns (the HRESULT, or the count for AddRef/Release) and
// the object's live count; a method with no counter leaves refs at -1, which prints as -1 rather
// than a stale number from an earlier call.
//
// The destructor never dereferences the object it names: Release may have deleted that object a
// moment earlier, so the address is carried by value and only printed.
class ScopedTrace {
public:
    ScopedTrace(const wchar_t* method, const void* object);
    ~ScopedTrace();
    ScopedTrace(const ScopedTrace&) = delete;
    ScopedTrace& operator=(const ScopedTrace&) = delete;

    void SetHr(long hr) const;
    void SetRefs(long refs) const;

private:
    const wchar_t* method_;
    const void* object_;
    mutable long hr_ = 0;
    mutable long refs_ = -1;
};

}  // namespace detail
}  // namespace librespatial
